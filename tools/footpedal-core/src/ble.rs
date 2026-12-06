//! The configuration channel over Bluetooth LE (feature "ble").
//!
//! The FootPedal exposes a GATT service with a request characteristic (write)
//! and a response characteristic (notify). Both need an encrypted link from a
//! computer the FootPedal trusts (paired earlier, or during its pairing
//! window); see docs/CONFIGURATION_PROTOCOL.md 1.2.
//!
//! A FootPedal in use is already connected to the computer as a keyboard and
//! no longer advertises, so it is looked up among the system's connected
//! devices first (macOS: retrieveConnectedPeripheralsWithServices), and only
//! then by scanning.

use std::sync::mpsc;
use std::time::{Duration, Instant};

use anyhow::{anyhow, bail, Context, Result};
use btleplug::api::{
    Central, Characteristic, Manager as _, Peripheral as _, RetrievePeripheralsOptions, ScanFilter, WriteType,
};
use btleplug::platform::{Adapter, Manager, Peripheral};
use futures::StreamExt;
use uuid::Uuid;

use crate::device::FrameLink;

pub const SERVICE_UUID: Uuid = Uuid::from_u128(0x29500001_f640_4b49_a5af_94a62380ec9d);
pub const REQUEST_UUID: Uuid = Uuid::from_u128(0x29500002_f640_4b49_a5af_94a62380ec9d);
pub const RESPONSE_UUID: Uuid = Uuid::from_u128(0x29500003_f640_4b49_a5af_94a62380ec9d);

pub struct BleLink {
    rt: tokio::runtime::Runtime,
    peripheral: Peripheral,
    request: Characteristic,
    rx: mpsc::Receiver<Vec<u8>>,
}

impl BleLink {
    /// Find the FootPedal over Bluetooth and open its configuration service.
    pub fn connect(timeout: Duration) -> Result<BleLink> {
        let rt = tokio::runtime::Builder::new_multi_thread()
            .worker_threads(1)
            .enable_all()
            .build()
            .context("starting the Bluetooth runtime")?;
        let (tx, rx) = mpsc::channel();
        let (peripheral, request) = rt.block_on(async move {
            let manager = Manager::new().await.context("Bluetooth is not available on this computer")?;
            let adapter = manager
                .adapters()
                .await?
                .into_iter()
                .next()
                .ok_or_else(|| anyhow!("no Bluetooth adapter found"))?;
            let peripheral = find(&adapter, timeout).await?;
            if !peripheral.is_connected().await.unwrap_or(false) {
                peripheral.connect().await.context("could not connect to the FootPedal over Bluetooth")?;
            }
            peripheral.discover_services().await.context("could not read the FootPedal's Bluetooth services")?;
            let chars = peripheral.characteristics();
            let request = chars.iter().find(|c| c.uuid == REQUEST_UUID).cloned();
            let response = chars.iter().find(|c| c.uuid == RESPONSE_UUID).cloned();
            let (request, response) = match (request, response) {
                (Some(q), Some(r)) => (q, r),
                _ => bail!(
                    "this FootPedal has no Bluetooth settings service (older firmware?), or the computer \
                     remembers an old list of its services: forget \"FootPedal\" in Bluetooth settings and pair again"
                ),
            };
            peripheral
                .subscribe(&response)
                .await
                .context("the FootPedal refused the settings connection: pair this computer with it first")?;
            let mut notes = peripheral.notifications().await?;
            tokio::spawn(async move {
                while let Some(n) = notes.next().await {
                    if n.uuid == RESPONSE_UUID && tx.send(n.value).is_err() {
                        break;
                    }
                }
            });
            Ok::<_, anyhow::Error>((peripheral, request))
        })?;
        Ok(BleLink { rt, peripheral, request, rx })
    }
}

async fn find(adapter: &Adapter, timeout: Duration) -> Result<Peripheral> {
    // 1. Already connected to this computer (the usual case: it is a paired keyboard).
    if let Ok(found) = adapter
        .retrieve_peripherals(RetrievePeripheralsOptions { identifiers: None, services: Some(vec![SERVICE_UUID]) })
        .await
    {
        if let Some(p) = found.into_iter().next() {
            return Ok(p);
        }
    }
    // 2. Advertising (the pairing window is open), or listed by the OS stack.
    adapter.start_scan(ScanFilter { services: vec![SERVICE_UUID] }).await.ok();
    let deadline = Instant::now() + timeout;
    while Instant::now() < deadline {
        for p in adapter.peripherals().await.unwrap_or_default() {
            if let Ok(Some(props)) = p.properties().await {
                let named = props.local_name.as_deref() == Some("FootPedal");
                if props.services.contains(&SERVICE_UUID) || named {
                    adapter.stop_scan().await.ok();
                    return Ok(p);
                }
            }
        }
        tokio::time::sleep(Duration::from_millis(250)).await;
    }
    adapter.stop_scan().await.ok();
    bail!("no FootPedal found over Bluetooth. Pair it in the computer's Bluetooth settings, or connect it by USB")
}

impl FrameLink for BleLink {
    fn send_frame(&mut self, raw: &[u8]) -> Result<()> {
        let (p, c) = (&self.peripheral, &self.request);
        self.rt
            .block_on(p.write(c, raw, WriteType::WithResponse))
            .context("sending to the FootPedal over Bluetooth")
    }

    fn recv_frame(&mut self, timeout: Duration) -> Result<Option<Vec<u8>>> {
        match self.rx.recv_timeout(timeout) {
            Ok(v) => Ok(Some(v)),
            Err(mpsc::RecvTimeoutError::Timeout) => Ok(None),
            Err(mpsc::RecvTimeoutError::Disconnected) => bail!("the Bluetooth connection to the FootPedal closed"),
        }
    }

    fn kind(&self) -> &'static str {
        "Bluetooth"
    }
}

impl Drop for BleLink {
    fn drop(&mut self) {
        // Unsubscribing tells the FootPedal this settings session is over; the
        // keyboard connection itself belongs to the operating system.
        let _ = self.rt.block_on(async {
            if let Some(r) = self.peripheral.characteristics().iter().find(|c| c.uuid == RESPONSE_UUID) {
                let _ = self.peripheral.unsubscribe(r).await;
            }
        });
    }
}

#[cfg(test)]
mod tests {
    /// The configurator creates BleLink's runtime on a Tauri (tokio)
    /// spawn_blocking thread; that must not panic ("cannot start a runtime
    /// from within a runtime"), including dropping it there.
    #[test]
    fn own_runtime_inside_outer_blocking_thread() {
        let outer = tokio::runtime::Builder::new_multi_thread().enable_all().build().unwrap();
        let v = outer.block_on(async {
            tokio::task::spawn_blocking(|| {
                let rt = tokio::runtime::Builder::new_multi_thread().worker_threads(1).enable_all().build().unwrap();
                let v = rt.block_on(async {
                    tokio::time::sleep(std::time::Duration::from_millis(5)).await;
                    42
                });
                drop(rt);
                v
            })
            .await
            .unwrap()
        });
        assert_eq!(v, 42);
    }
}
