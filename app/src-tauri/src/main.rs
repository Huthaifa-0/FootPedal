//! FootPedal configurator backend. The pedals never need this app: it only
//! reads and changes the settings stored on the device, through the
//! configuration protocol (docs/CONFIGURATION_PROTOCOL.md) over USB.
//!
//! Every command returns plain-language errors meant to be shown and read
//! aloud as-is. A lost connection is detected and retried on the next call.

#![cfg_attr(not(debug_assertions), windows_subsystem = "windows")]

use std::sync::Mutex;

use footpedal_core::actions;
use footpedal_core::device::{self, Device, DeviceError};
use footpedal_core::protocol::{Action, Config, Pedal, SCHEMA_VERSION};
use serde::{Deserialize, Serialize};

#[derive(Default)]
struct AppState {
    device: Mutex<Option<Device>>,
}

/// One pedal as the UI sees it.
#[derive(Serialize, Deserialize, Clone)]
struct PedalView {
    enabled: bool,
    /// "none" | "key" | "mouse" | "scroll" | "unknown"
    kind: String,
    modifiers: u8,
    key: u8,
    button: u8,
    vertical: i8,
    horizontal: i8,
    /// Plain description, e.g. "key Ctrl + C".
    description: String,
}

#[derive(Serialize)]
struct ConfigView {
    pedals: Vec<PedalView>,
    saved_on_device: bool,
    save_number: u32,
}

#[derive(Serialize)]
struct Overview {
    port: String,
    firmware: String,
    protocol: u8,
    transport: String,
    usb_connected: bool,
    bluetooth: String,
    settings: String,
    battery: Option<u8>,
    pairing_seconds_left: u16,
    test_mode: bool,
}

#[derive(Serialize)]
struct KeyChoice {
    group: String,
    name: String,
    usage: u8,
}

#[derive(Serialize)]
struct Catalog {
    keys: Vec<KeyChoice>,
    modifiers: Vec<(String, u8)>,
}

fn to_view(p: &Pedal) -> PedalView {
    let mut v = PedalView {
        enabled: p.enabled,
        kind: "none".into(),
        modifiers: 0,
        key: 0,
        button: 0,
        vertical: 0,
        horizontal: 0,
        description: actions::describe(&p.action),
    };
    match p.action {
        Action::None => {}
        Action::Keyboard { modifiers, key } => {
            v.kind = "key".into();
            // A lone modifier key (e.g. Shift) is shown as that modifier ticked.
            if modifiers == 0 && (0xE0..=0xE3).contains(&key) {
                v.modifiers = 1 << (key - 0xE0);
            } else {
                v.modifiers = modifiers;
                v.key = key;
            }
        }
        Action::MouseButton(b) => {
            v.kind = "mouse".into();
            v.button = b;
        }
        Action::Scroll { vertical, horizontal } => {
            v.kind = "scroll".into();
            v.vertical = vertical;
            v.horizontal = horizontal;
        }
        Action::Unknown { .. } => v.kind = "unknown".into(),
    }
    v
}

fn from_view(v: &PedalView, number: usize) -> Result<Pedal, String> {
    let action = match v.kind.as_str() {
        "none" => Action::None,
        "key" => {
            if v.key == 0 && v.modifiers == 0 {
                return Err(format!("Pedal {number}: choose a key or at least one of Ctrl, Shift, Alt or Cmd."));
            }
            if v.key == 0 && v.modifiers.count_ones() == 1 {
                // Store a lone modifier as its own key, matching the defaults.
                Action::Keyboard { modifiers: 0, key: 0xE0 + v.modifiers.trailing_zeros() as u8 }
            } else {
                Action::Keyboard { modifiers: v.modifiers, key: v.key }
            }
        }
        "mouse" => Action::MouseButton(v.button),
        "scroll" => Action::Scroll { vertical: v.vertical, horizontal: v.horizontal },
        _ => return Err(format!("Pedal {number}: choose what the pedal should do.")),
    };
    Ok(Pedal { enabled: v.enabled, action })
}

fn plain_error(e: &anyhow::Error) -> String {
    if let Some(d) = e.downcast_ref::<DeviceError>() {
        return format!("The FootPedal did not accept this: {d}.");
    }
    format!("{e:#}")
}

/// Run `f` with a connected device, connecting first if needed. Communication
/// failures drop the connection so the next call reconnects.
fn with_device<T>(state: &AppState, f: impl FnOnce(&mut Device) -> anyhow::Result<T>) -> Result<T, String> {
    let mut guard = state.device.lock().map_err(|_| "Internal error: please restart the app.".to_string())?;
    if guard.is_none() {
        let ports = device::find_ports();
        let port = match ports.len() {
            0 => return Err("No FootPedal is connected by USB. Connect it with a USB data cable and choose Check again.".into()),
            1 => ports[0].clone(),
            _ => return Err("More than one FootPedal is connected. Connect only the one you want to set up.".into()),
        };
        *guard = Some(Device::open(&port).map_err(|e| {
            format!("The FootPedal was found but could not be opened ({e:#}). Close any other program using it and try again.")
        })?);
    }
    let dev = guard.as_mut().expect("connected above");
    match f(dev) {
        Ok(v) => Ok(v),
        Err(e) => {
            if e.downcast_ref::<DeviceError>().is_none() {
                *guard = None; // lost or unresponsive: reconnect next time
                return Err("The connection to the FootPedal was lost. Check the cable and choose Check again.".into());
            }
            Err(plain_error(&e))
        }
    }
}

fn config_view(dev: &mut Device) -> anyhow::Result<ConfigView> {
    let (cfg, _) = dev.get_config()?;
    let st = dev.status()?;
    Ok(ConfigView { pedals: cfg.pedals.iter().map(to_view).collect(), saved_on_device: st.from_flash, save_number: st.sequence })
}

#[tauri::command]
fn overview(state: tauri::State<AppState>) -> Result<Overview, String> {
    with_device(&state, |d| {
        let info = d.info()?;
        let s = d.status()?;
        Ok(Overview {
            port: d.path.clone(),
            firmware: info.firmware,
            protocol: info.protocol,
            transport: match s.active_transport {
                1 => "USB cable".into(),
                2 => "Bluetooth".into(),
                _ => "None".into(),
            },
            usb_connected: s.usb_mounted,
            bluetooth: match (s.ble_connected, s.ble_secured) {
                (false, _) => "Not connected".into(),
                (true, false) => "Connecting".into(),
                (true, true) => if s.ble_bonded { "Connected and paired".into() } else { "Connected".into() },
            },
            settings: if s.from_flash { "Saved on the FootPedal".into() } else { "Built-in defaults".into() },
            battery: if s.battery == 0xFF { None } else { Some(s.battery) },
            pairing_seconds_left: s.pairing_seconds_left,
            test_mode: s.test_mode,
        })
    })
}

#[tauri::command]
fn get_config(state: tauri::State<AppState>) -> Result<ConfigView, String> {
    with_device(&state, config_view)
}

#[tauri::command]
fn save_config(state: tauri::State<AppState>, pedals: Vec<PedalView>) -> Result<ConfigView, String> {
    if pedals.len() != 3 {
        return Err("Internal error: expected three pedals.".into());
    }
    let mut parsed = Vec::new();
    for (i, p) in pedals.iter().enumerate() {
        parsed.push(from_view(p, i + 1)?);
    }
    let cfg = Config { schema_version: SCHEMA_VERSION, pedals: [parsed[0], parsed[1], parsed[2]] };
    with_device(&state, |d| {
        d.apply_config(&cfg)?;
        let view = config_view(d)?;
        let (back, _) = d.get_config()?;
        if back != cfg {
            anyhow::bail!("the FootPedal reports different settings after saving");
        }
        Ok(view)
    })
}

#[tauri::command]
fn pedal_state(state: tauri::State<AppState>) -> Result<Vec<bool>, String> {
    with_device(&state, |d| {
        let s = d.status()?;
        Ok((0..3).map(|i| s.pedals_pressed & (1 << i) != 0).collect())
    })
}

#[tauri::command]
fn reset_defaults(state: tauri::State<AppState>) -> Result<ConfigView, String> {
    with_device(&state, |d| {
        d.reset_config()?;
        config_view(d)
    })
}

#[tauri::command]
fn clear_bluetooth_pairings(state: tauri::State<AppState>) -> Result<(), String> {
    with_device(&state, |d| d.clear_bonds())
}

#[tauri::command]
fn open_pairing_window(state: tauri::State<AppState>) -> Result<u16, String> {
    with_device(&state, |d| d.open_pairing_window())
}

/// Turn test mode on (or renew it) or off. Returns whether it is on now.
#[tauri::command]
fn set_test_mode(state: tauri::State<AppState>, on: bool) -> Result<bool, String> {
    with_device(&state, |d| d.set_test_mode(on).map(|(now_on, _)| now_on))
}

#[tauri::command]
fn key_catalog() -> Catalog {
    Catalog {
        keys: actions::key_catalog()
            .into_iter()
            .map(|(g, n, u)| KeyChoice { group: g.to_string(), name: n, usage: u })
            .collect(),
        modifiers: actions::MODIFIER_CHOICES.iter().map(|(n, b)| (n.to_string(), *b)).collect(),
    }
}

fn main() {
    tauri::Builder::default()
        .manage(AppState::default())
        .invoke_handler(tauri::generate_handler![
            overview,
            get_config,
            save_config,
            pedal_state,
            reset_defaults,
            clear_bluetooth_pairings,
            open_pairing_window,
            set_test_mode,
            key_catalog
        ])
        .run(tauri::generate_context!())
        .expect("error while running the FootPedal configurator");
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn views_round_trip_through_actions() {
        let pedals = [
            Pedal { enabled: true, action: Action::Keyboard { modifiers: 0, key: 0xE1 } },
            Pedal { enabled: false, action: Action::Keyboard { modifiers: 0x01, key: 0x06 } },
            Pedal { enabled: true, action: Action::Scroll { vertical: -3, horizontal: 0 } },
        ];
        for (i, p) in pedals.iter().enumerate() {
            assert_eq!(from_view(&to_view(p), i + 1).unwrap(), *p);
        }
        let lone_shift = to_view(&pedals[0]);
        assert_eq!((lone_shift.modifiers, lone_shift.key), (0x02, 0));
    }

    #[test]
    fn empty_key_action_is_explained() {
        let mut v = to_view(&Pedal { enabled: true, action: Action::None });
        v.kind = "key".into();
        assert!(from_view(&v, 2).unwrap_err().contains("Pedal 2"));
    }
}
