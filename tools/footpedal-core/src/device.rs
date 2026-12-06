//! Talking to a FootPedal over its USB serial port.

use std::io::{Read, Write};
use std::thread::sleep;
use std::time::{Duration, Instant};

use anyhow::{anyhow, bail, Context, Result};

use crate::protocol::{self, cmd, status, Config, Frame, PROTOCOL_VERSION, RECORD_SIZE};

pub const USB_VID: u16 = 0x2886;
pub const USB_PID: u16 = 0x8044;
const RESPONSE_TIMEOUT: Duration = Duration::from_millis(1000);
const ATTEMPTS: usize = 3;

/// A request the device answered with a non-OK status.
#[derive(Debug)]
pub struct DeviceError {
    pub status: u8,
    pub payload: Vec<u8>,
}

impl std::fmt::Display for DeviceError {
    fn fmt(&self, f: &mut std::fmt::Formatter<'_>) -> std::fmt::Result {
        write!(f, "{} (status {})", protocol::status_text(self.status), self.status)?;
        if self.status == status::INVALID_CONFIG && self.payload.len() == 3 {
            write!(
                f,
                ": record {}, rule {} on pedal {}",
                protocol::record_status_name(self.payload[0]),
                protocol::config_error_name(self.payload[1]),
                self.payload[2] + 1
            )?;
        }
        Ok(())
    }
}
impl std::error::Error for DeviceError {}

#[derive(Debug, Clone)]
pub struct DeviceInfo {
    pub protocol: u8,
    pub firmware: String,
    pub pedals: u8,
    pub record_format: u8,
    pub schema: u8,
    pub max_payload: u16,
    pub capabilities: u16,
}

#[derive(Debug, Clone)]
pub struct Status {
    pub active_transport: u8,
    pub usb_mounted: bool,
    pub ble_connected: bool,
    pub ble_secured: bool,
    pub ble_bonded: bool,
    pub from_flash: bool,
    pub slot: u8,
    pub sequence: u32,
    pub boot_slot: [u8; 2],
    pub staging: u8,
    pub pedals_pressed: u8,
    pub battery: u8,
    pub uptime_ms: u32,
    /// Seconds left in the Bluetooth pairing window (0 = closed). Firmware
    /// before m8 does not report it (always 0).
    pub pairing_seconds_left: u16,
    /// Pedals are not sending anything to the computer (firmware m8+).
    pub test_mode: bool,
}

pub struct CommitResult {
    pub save_status: u8,
    pub slot: u8,
    pub sequence: u32,
}

pub struct Device {
    port: Option<Box<dyn serialport::SerialPort>>,
    rx: Vec<u8>,
    next_id: u8,
    pub path: String,
}

/// Serial ports that belong to a FootPedal (by USB vendor/product ID).
pub fn find_ports() -> Vec<String> {
    let mut v: Vec<String> = serialport::available_ports()
        .unwrap_or_default()
        .into_iter()
        .filter(|p| matches!(&p.port_type, serialport::SerialPortType::UsbPort(u) if u.vid == USB_VID && u.pid == USB_PID))
        .map(|p| p.port_name)
        // macOS lists each port twice; the callout device (cu.*) is the one to open.
        .filter(|n| !n.starts_with("/dev/tty."))
        .collect();
    v.sort();
    v.dedup();
    v
}

impl Device {
    pub fn open(path: &str) -> Result<Device> {
        let mut dev = Device { port: None, rx: Vec::new(), next_id: 1, path: path.to_string() };
        dev.connect()?;
        Ok(dev)
    }

    fn connect(&mut self) -> Result<()> {
        let mut port = serialport::new(&self.path, 115_200)
            .timeout(Duration::from_millis(20))
            .open()
            .with_context(|| format!("could not open {} (is another program using it?)", self.path))?;
        port.write_data_terminal_ready(true).ok();
        self.port = Some(port);
        // Enter protocol mode, then discard anything sent before (e.g. a diagnostics banner).
        self.port().write_all(&[0x00])?;
        self.port().flush()?;
        sleep(Duration::from_millis(150));
        self.drain();
        Ok(())
    }

    /// Close the connection (the device discards any half-finished update),
    /// then connect again.
    pub fn reopen(&mut self) -> Result<()> {
        self.port = None;
        sleep(Duration::from_millis(200));
        self.connect()
    }

    fn port(&mut self) -> &mut Box<dyn serialport::SerialPort> {
        self.port.as_mut().expect("serial port is open")
    }

    fn drain(&mut self) {
        let mut buf = [0u8; 512];
        let end = Instant::now() + Duration::from_millis(100);
        while Instant::now() < end {
            match self.port().read(&mut buf) {
                Ok(0) | Err(_) => break,
                Ok(_) => {}
            }
        }
        self.rx.clear();
    }

    pub fn send_bytes(&mut self, bytes: &[u8]) -> Result<()> {
        self.port().write_all(bytes)?;
        self.port().flush()?;
        Ok(())
    }

    /// Next decodable frame within `timeout` (undecodable chunks are skipped).
    pub fn read_frame(&mut self, timeout: Duration) -> Result<Option<Frame>> {
        let deadline = Instant::now() + timeout;
        let mut buf = [0u8; 512];
        loop {
            if let Some(pos) = self.rx.iter().position(|&b| b == 0) {
                let chunk: Vec<u8> = self.rx.drain(..=pos).collect();
                if let Some(f) = protocol::cobs_decode(&chunk[..chunk.len() - 1]).and_then(|raw| Frame::parse(&raw)) {
                    return Ok(Some(f));
                }
                continue;
            }
            if Instant::now() >= deadline {
                return Ok(None);
            }
            match self.port().read(&mut buf) {
                Ok(n) => self.rx.extend_from_slice(&buf[..n]),
                Err(e) if e.kind() == std::io::ErrorKind::TimedOut => {}
                Err(e) => return Err(e).context("reading from the device"),
            }
        }
    }

    pub fn fresh_id(&mut self) -> u8 {
        let id = self.next_id;
        self.next_id = self.next_id.wrapping_add(1).max(1);
        id
    }

    /// Send one request (resending the identical frame on timeout, which the
    /// device answers from its retry cache) and return the matching response.
    pub fn exchange(&mut self, version: u8, id: u8, command: u8, payload: &[u8]) -> Result<Frame> {
        let req = Frame { version, request_id: id, command, status: 0, payload: payload.to_vec() };
        let mut wire = protocol::cobs_encode(&req.to_bytes());
        wire.push(0);
        for _ in 0..ATTEMPTS {
            self.send_bytes(&wire)?;
            let deadline = Instant::now() + RESPONSE_TIMEOUT;
            while let Some(left) = deadline.checked_duration_since(Instant::now()) {
                match self.read_frame(left)? {
                    Some(f) if f.request_id == id && f.command == command => return Ok(f),
                    Some(f) if f.status == status::BAD_FRAME => return Ok(f),
                    Some(_) => continue, // stale response to an earlier request
                    None => break,
                }
            }
        }
        bail!("the device did not respond on {}", self.path)
    }

    /// Request expecting OK; other statuses become a DeviceError.
    pub fn request(&mut self, command: u8, payload: &[u8]) -> Result<Vec<u8>> {
        let id = self.fresh_id();
        let f = self.exchange(PROTOCOL_VERSION, id, command, payload)?;
        if f.status != status::OK {
            return Err(DeviceError { status: f.status, payload: f.payload }.into());
        }
        Ok(f.payload)
    }

    pub fn info(&mut self) -> Result<DeviceInfo> {
        let p = self.request(cmd::GET_DEVICE_INFO, &[])?;
        if p.len() < 24 {
            bail!("device info too short");
        }
        let fw_end = p[1..17].iter().position(|&b| b == 0).unwrap_or(16);
        Ok(DeviceInfo {
            protocol: p[0],
            firmware: String::from_utf8_lossy(&p[1..1 + fw_end]).into_owned(),
            pedals: p[17],
            record_format: p[18],
            schema: p[19],
            max_payload: u16::from_le_bytes([p[20], p[21]]),
            capabilities: u16::from_le_bytes([p[22], p[23]]),
        })
    }

    pub fn status(&mut self) -> Result<Status> {
        let p = self.request(cmd::GET_STATUS, &[])?;
        if p.len() < 20 {
            bail!("status too short");
        }
        Ok(Status {
            active_transport: p[0],
            usb_mounted: p[1] != 0,
            ble_connected: p[2] != 0,
            ble_secured: p[3] != 0,
            ble_bonded: p[4] != 0,
            from_flash: p[5] != 0,
            slot: p[6],
            sequence: u32::from_le_bytes([p[7], p[8], p[9], p[10]]),
            boot_slot: [p[11], p[12]],
            staging: p[13],
            pedals_pressed: p[14],
            battery: p[15],
            uptime_ms: u32::from_le_bytes([p[16], p[17], p[18], p[19]]),
            pairing_seconds_left: if p.len() >= 22 { u16::from_le_bytes([p[20], p[21]]) } else { 0 },
            test_mode: p.len() >= 23 && p[22] != 0,
        })
    }

    /// The active configuration and its storage sequence number (0 = defaults).
    pub fn get_config(&mut self) -> Result<(Config, u32)> {
        let mut record = Vec::with_capacity(RECORD_SIZE);
        loop {
            let off = record.len() as u16;
            let p = self.request(cmd::GET_CONFIG, &off.to_le_bytes())?;
            if p.len() < 4 || u16::from_le_bytes([p[2], p[3]]) != off {
                bail!("unexpected GET_CONFIG response");
            }
            let total = u16::from_le_bytes([p[0], p[1]]) as usize;
            record.extend_from_slice(&p[4..]);
            if record.len() >= total || p.len() == 4 {
                break;
            }
        }
        protocol::decode_record(&record).map_err(|e| anyhow!("configuration from the device is unreadable: {e}"))
    }

    /// Upload a raw record in chunks (BEGIN + WRITEs), without validating.
    pub fn upload_record(&mut self, record: &[u8], chunk: usize) -> Result<()> {
        self.request(cmd::BEGIN_CONFIG, &(record.len() as u16).to_le_bytes())?;
        for (i, part) in record.chunks(chunk.max(1)).enumerate() {
            let mut p = ((i * chunk) as u16).to_le_bytes().to_vec();
            p.extend_from_slice(part);
            self.request(cmd::WRITE_CONFIG, &p)?;
        }
        Ok(())
    }

    /// Safe update: upload, validate, commit. The device keeps its previous
    /// configuration if anything fails.
    pub fn apply_config(&mut self, cfg: &Config) -> Result<CommitResult> {
        let chunk = (self.info()?.max_payload as usize).saturating_sub(2).clamp(1, RECORD_SIZE);
        let record = protocol::encode_record(cfg, 0);
        let result = (|| {
            self.upload_record(&record, chunk)?;
            self.request(cmd::VALIDATE_CONFIG, &[])?;
            self.commit()
        })();
        if result.is_err() {
            let _ = self.request(cmd::ABORT_CONFIG, &[]);
        }
        result
    }

    pub fn commit(&mut self) -> Result<CommitResult> {
        let p = self.request(cmd::COMMIT_CONFIG, &[])?;
        Ok(CommitResult { save_status: p[0], slot: p[1], sequence: u32::from_le_bytes([p[2], p[3], p[4], p[5]]) })
    }

    pub fn reset_config(&mut self) -> Result<CommitResult> {
        let p = self.request(cmd::RESET_CONFIG, b"RESET")?;
        Ok(CommitResult { save_status: p[0], slot: p[1], sequence: u32::from_le_bytes([p[2], p[3], p[4], p[5]]) })
    }

    /// Let a new Bluetooth computer pair for the returned number of seconds.
    pub fn open_pairing_window(&mut self) -> Result<u16> {
        let p = self.request(cmd::OPEN_PAIRING_WINDOW, &[])?;
        if p.len() < 2 {
            bail!("unexpected OPEN_PAIRING_WINDOW response");
        }
        Ok(u16::from_le_bytes([p[0], p[1]]))
    }

    /// Test mode: the pedals report to this connection but send nothing to
    /// the computer. It is a lease: renew it (call again with `true`) within
    /// the returned number of seconds, or it switches itself off. It also
    /// switches off when this connection closes.
    pub fn set_test_mode(&mut self, on: bool) -> Result<(bool, u8)> {
        let p = self.request(cmd::SET_TEST_MODE, &[on as u8])?;
        if p.len() < 2 {
            bail!("unexpected SET_TEST_MODE response");
        }
        Ok((p[0] != 0, p[1]))
    }

    pub fn clear_bonds(&mut self) -> Result<()> {
        self.request(cmd::CLEAR_BONDS, b"CLEAR").map(|_| ())
    }
}
