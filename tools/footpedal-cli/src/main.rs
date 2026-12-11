//! footpedal: command-line client for the FootPedal configuration protocol.
//! The pedals never need this tool; it only reads and changes their settings.

use footpedal_core::{actions, device, protocol};

use std::time::{Duration, Instant};

use anyhow::{bail, Context, Result};

use device::{Device, DeviceError};
use protocol::{cmd, status, Action, Config, Pedal};

const USAGE: &str = "\
footpedal - configure a FootPedal over USB

USAGE:
  footpedal [--port <PATH>] <COMMAND>

COMMANDS:
  ports                       List connected FootPedals
  info                        Firmware and protocol information
  status                      Connection, storage and pedal status
  show                        Show what each pedal does
  set <PEDAL> <ACTION>        Change one pedal and save it on the device
  enable <PEDAL>              Turn a pedal on
  disable <PEDAL>             Turn a pedal off (keeps its action)
  reset --yes                 Restore the default mappings on the device
  pair                        Let a new computer pair over Bluetooth (2 minutes)
  clear-bonds --yes           Forget all paired Bluetooth computers
  conformance                 Run protocol checks against the device
                              (changes settings temporarily, then restores them)
  test-mode-check             Turn test mode on, then act like a frozen app
                              (never renew it) and time how long until the
                              pedal ends it by itself (expected: about 30 s)

PEDAL is 1, 2 or 3. ACTION is one of:
  none | key:<KEYS> | mouse:<BUTTON> | scroll:<V>[,<H>]
  e.g. key:SHIFT  key:CTRL+C  key:CMD+SHIFT+Z  key:F13  mouse:left  scroll:-3
";

fn main() {
    if let Err(e) = run() {
        eprintln!("error: {e:#}");
        std::process::exit(1);
    }
}

fn run() -> Result<()> {
    let mut args: Vec<String> = std::env::args().skip(1).collect();
    let mut port = None;
    if let Some(i) = args.iter().position(|a| a == "--port") {
        if i + 1 >= args.len() {
            bail!("--port needs a path");
        }
        port = Some(args.remove(i + 1));
        args.remove(i);
    }
    let Some(command) = args.first().cloned() else {
        print!("{USAGE}");
        return Ok(());
    };
    let rest = &args[1..];

    if command == "ports" {
        let ports = device::find_ports();
        if ports.is_empty() {
            println!("No FootPedal found. Check the USB cable (it must carry data, not only power).");
        }
        for p in ports {
            println!("{p}");
        }
        return Ok(());
    }
    if command == "help" || command == "--help" || command == "-h" {
        print!("{USAGE}");
        return Ok(());
    }

    let path = match port {
        Some(p) => p,
        None => {
            let ports = device::find_ports();
            match ports.len() {
                0 => bail!("no FootPedal found on USB (use --port to name the serial port)"),
                1 => ports[0].clone(),
                _ => bail!("several FootPedals found ({}); choose one with --port", ports.join(", ")),
            }
        }
    };
    let mut dev = Device::open(&path)?;

    match command.as_str() {
        "info" => {
            let i = dev.info()?;
            println!("Firmware:          {}", i.firmware);
            println!("Protocol version:  {}", i.protocol);
            println!("Pedals:            {}", i.pedals);
            println!("Config format:     record {}, schema {}", i.record_format, i.schema);
            println!("Max payload:       {} bytes", i.max_payload);
            let caps: Vec<&str> = [(0, "USB keyboard/mouse"), (1, "Bluetooth keyboard/mouse"), (2, "Bluetooth configuration"), (3, "battery level")]
                .iter()
                .filter(|(b, _)| i.capabilities & (1 << b) != 0)
                .map(|(_, n)| *n)
                .collect();
            println!("Capabilities:      {}", caps.join(", "));
        }
        "status" => print_status(&dev.status()?),
        "test-mode-check" => test_mode_check(&mut dev)?,
        "show" => {
            let (cfg, _) = dev.get_config()?;
            let st = dev.status()?;
            print_config(&cfg);
            println!(
                "{}",
                if st.from_flash { format!("Saved on the device (save #{}).", st.sequence) } else { "Using the built-in defaults (nothing saved yet).".into() }
            );
        }
        "set" | "enable" | "disable" => {
            let pedal = parse_pedal(rest.first())?;
            let (mut cfg, _) = dev.get_config()?;
            match command.as_str() {
                "set" => {
                    let spec = rest.get(1).context("set needs an action, e.g. key:SHIFT")?;
                    cfg.pedals[pedal] = Pedal { enabled: true, action: actions::parse_action(spec).map_err(anyhow::Error::msg)? };
                }
                "enable" => cfg.pedals[pedal].enabled = true,
                _ => cfg.pedals[pedal].enabled = false,
            }
            let r = dev.apply_config(&cfg)?;
            let (back, _) = dev.get_config()?;
            if back != cfg {
                bail!("the device reports different settings after saving; nothing was changed by this tool afterwards");
            }
            println!(
                "{} Pedal {} is now: {}",
                if r.save_status == 1 { "No change needed." } else { "Saved." },
                pedal + 1,
                describe_pedal(&cfg.pedals[pedal])
            );
            if r.save_status == 0 {
                println!("(stored in slot {}, save #{})", r.slot, r.sequence);
            }
        }
        "reset" => {
            if !rest.iter().any(|a| a == "--yes") {
                bail!("this replaces all pedal mappings with the defaults; run again with --yes to confirm");
            }
            dev.reset_config()?;
            println!("Defaults restored:");
            print_config(&dev.get_config()?.0);
        }
        "pair" => {
            let secs = dev.open_pairing_window()?;
            println!(
                "Pairing is open for {} minutes. On the new computer, open Bluetooth settings and connect to \"FootPedal\".",
                secs / 60
            );
        }
        "clear-bonds" => {
            if !rest.iter().any(|a| a == "--yes") {
                bail!("this forgets every paired Bluetooth computer (they must pair again); run again with --yes to confirm");
            }
            dev.clear_bonds()?;
            println!("Bluetooth pairings cleared. Remove \"FootPedal\" from the computer's Bluetooth settings before pairing again.");
        }
        "conformance" => conformance(&mut dev)?,
        other => bail!("unknown command '{other}' (run footpedal --help)"),
    }
    Ok(())
}

fn parse_pedal(arg: Option<&String>) -> Result<usize> {
    match arg.map(String::as_str) {
        Some("1") => Ok(0),
        Some("2") => Ok(1),
        Some("3") => Ok(2),
        _ => bail!("pedal must be 1, 2 or 3"),
    }
}

fn describe_pedal(p: &Pedal) -> String {
    format!("{}{}", actions::describe(&p.action), if p.enabled { "" } else { " (turned off)" })
}

fn print_config(cfg: &Config) {
    for (i, p) in cfg.pedals.iter().enumerate() {
        println!("Pedal {}: {}", i + 1, describe_pedal(p));
    }
}

/// Stand in for a configurator that froze with test mode on: turn it on once,
/// never renew it, and watch (status reads do not renew it) until the pedal
/// ends it by itself.
fn test_mode_check(dev: &mut Device) -> Result<()> {
    let (on, lease) = dev.set_test_mode(true)?;
    if !on {
        bail!("the pedal did not enter test mode");
    }
    let start = Instant::now();
    println!("Test mode on (the pedal says it ends after {lease} s without renewal). Not renewing it.");
    println!("Press pedals now if you like: they should show below but send nothing.");
    let mut last_pressed = u8::MAX;
    loop {
        std::thread::sleep(Duration::from_millis(250));
        let s = dev.status()?;
        let t = start.elapsed().as_secs_f64();
        if s.pedals_pressed != last_pressed {
            let p: Vec<String> = (0..3).filter(|i| s.pedals_pressed & (1 << i) != 0).map(|i| format!("{}", i + 1)).collect();
            println!("{t:5.1} s  pedals pressed: {}", if p.is_empty() { "none".into() } else { p.join(", ") });
            last_pressed = s.pedals_pressed;
        }
        if !s.test_mode {
            println!("{t:5.1} s  test mode ended by itself; pedals send normally again");
            if t < lease as f64 - 1.0 || t > lease as f64 + 2.0 {
                bail!("ended after {t:.1} s, expected about {lease} s");
            }
            println!("PASS: ended after {t:.1} s (expected about {lease} s)");
            return Ok(());
        }
        if t > lease as f64 + 10.0 {
            dev.set_test_mode(false).ok();
            bail!("still in test mode after {t:.0} s; switched it off");
        }
    }
}

fn print_status(s: &device::Status) {
    let transport = match s.active_transport {
        1 => "USB",
        2 => "Bluetooth",
        _ => "none (no computer connected)",
    };
    println!("Sending input over: {transport}");
    println!("USB computer:       {}", if s.usb_mounted { "connected" } else { "not connected" });
    println!(
        "Bluetooth:          {}",
        match (s.ble_connected, s.ble_secured) {
            (false, _) => "not connected".to_string(),
            (true, false) => "connecting (not yet encrypted)".to_string(),
            (true, true) => format!("connected{}", if s.ble_bonded { ", paired" } else { "" }),
        }
    );
    println!(
        "Settings:           {}",
        if s.from_flash { format!("saved on the device (slot {}, save #{})", s.slot, s.sequence) } else { "built-in defaults".into() }
    );
    println!(
        "Storage at startup: slot 0 {}, slot 1 {}",
        protocol::record_status_name(s.boot_slot[0]),
        protocol::record_status_name(s.boot_slot[1])
    );
    let pressed: Vec<String> = (0..3).filter(|i| s.pedals_pressed & (1 << i) != 0).map(|i| format!("{}", i + 1)).collect();
    println!("Pedals pressed:     {}", if pressed.is_empty() { "none".into() } else { pressed.join(", ") });
    println!("Battery:            {}", if s.battery == 0xFF { "not reported".into() } else { format!("{}%", s.battery) });
    println!(
        "Bluetooth pairing:  {}",
        if s.pairing_seconds_left > 0 { format!("open for {} more seconds", s.pairing_seconds_left) } else { "closed (only known computers can connect)".into() }
    );
    if s.test_mode {
        println!("Test mode:          on (pedals are not sending anything to the computer)");
    }
    println!("Uptime:             {:.1} s", s.uptime_ms as f64 / 1000.0);
}

// --- Conformance checks ------------------------------------------------------

struct Checks {
    passed: usize,
    failed: usize,
}

impl Checks {
    fn check(&mut self, name: &str, ok: bool, detail: String) {
        if ok {
            self.passed += 1;
        } else {
            self.failed += 1;
        }
        println!("[{}] {name}{}", if ok { "PASS" } else { "FAIL" }, if detail.is_empty() { String::new() } else { format!("  ({detail})") });
    }
}

fn status_of(r: &Result<Vec<u8>>) -> Option<u8> {
    match r {
        Ok(_) => Some(status::OK),
        Err(e) => e.downcast_ref::<DeviceError>().map(|d| d.status),
    }
}

fn harmless(a: Action, b: Action, c: Action) -> Config {
    Config {
        schema_version: protocol::SCHEMA_VERSION,
        pedals: [Pedal { enabled: true, action: a }, Pedal { enabled: true, action: b }, Pedal { enabled: false, action: c }],
    }
}

fn conformance(dev: &mut Device) -> Result<()> {
    let (original, _) = dev.get_config()?;
    let mut c = Checks { passed: 0, failed: 0 };
    let result = conformance_steps(dev, &mut c, &original);
    // Always try to put the user's settings back.
    let restored = dev.apply_config(&original).and_then(|_| dev.get_config()).map(|(cfg, _)| cfg == original);
    c.check("original settings restored", matches!(restored, Ok(true)), String::new());
    result?;
    println!("\n{}/{} checks passed", c.passed, c.passed + c.failed);
    if c.failed > 0 {
        bail!("{} check(s) failed", c.failed);
    }
    Ok(())
}

fn conformance_steps(dev: &mut Device, c: &mut Checks, original: &Config) -> Result<()> {
    let ctrl = Action::Keyboard { modifiers: 0, key: 0xE0 };
    let shift = Action::Keyboard { modifiers: 0, key: 0xE1 };
    let alt = Action::Keyboard { modifiers: 0, key: 0xE2 };

    let info = dev.info()?;
    c.check("GET_DEVICE_INFO", info.protocol == 1 && info.pedals == 3 && !info.firmware.is_empty() && info.max_payload >= 42,
        format!("firmware {}, max payload {}", info.firmware, info.max_payload));
    let st0 = dev.status()?;
    c.check("GET_STATUS: USB host mounted, no staging", st0.usb_mounted && st0.staging == 0, String::new());

    // Error handling.
    let id = dev.fresh_id();
    let f = dev.exchange(1, id, 0x7E, &[])?;
    c.check("unknown command -> ERR_UNKNOWN_COMMAND", f.status == status::UNKNOWN_COMMAND, format!("status {}", f.status));
    let id = dev.fresh_id();
    let f = dev.exchange(9, id, cmd::GET_STATUS, &[])?;
    c.check("wrong protocol version -> ERR_BAD_VERSION", f.status == status::BAD_VERSION, format!("status {}", f.status));
    let id = dev.fresh_id();
    let mut raw = protocol::Frame { version: 1, request_id: id, command: cmd::GET_STATUS, status: 0, payload: vec![] }.to_bytes();
    raw[2] ^= 0x01;
    let mut wire = protocol::cobs_encode(&raw);
    wire.push(0);
    dev.send_bytes(&wire)?;
    let f = dev.read_frame(Duration::from_secs(1))?;
    c.check("damaged frame -> ERR_BAD_FRAME", f.as_ref().map(|f| f.status) == Some(status::BAD_FRAME), String::new());
    c.check("missing payload -> ERR_BAD_LENGTH", status_of(&dev.request(cmd::GET_CONFIG, &[])) == Some(status::BAD_LENGTH), String::new());
    c.check("commit with nothing staged -> ERR_BAD_STATE", status_of(&dev.request(cmd::COMMIT_CONFIG, &[])) == Some(status::BAD_STATE), String::new());

    // Out-of-order writes.
    let rec = protocol::encode_record(&harmless(ctrl, shift, alt), 0);
    dev.request(cmd::BEGIN_CONFIG, &40u16.to_le_bytes())?;
    let mut p = 0u16.to_le_bytes().to_vec();
    p.extend_from_slice(&rec[..10]);
    dev.request(cmd::WRITE_CONFIG, &p)?;
    let mut gap = 20u16.to_le_bytes().to_vec();
    gap.extend_from_slice(&rec[20..30]);
    c.check("write with a gap -> ERR_BAD_OFFSET", status_of(&dev.request(cmd::WRITE_CONFIG, &gap)) == Some(status::BAD_OFFSET), String::new());
    c.check("validate before all data -> ERR_BAD_STATE", status_of(&dev.request(cmd::VALIDATE_CONFIG, &[])) == Some(status::BAD_STATE), String::new());
    dev.request(cmd::ABORT_CONFIG, &[])?;

    // Invalid settings are rejected and change nothing.
    let mut bad = harmless(ctrl, shift, alt);
    bad.pedals[1].action = Action::Keyboard { modifiers: 0, key: 0x99 };
    let err = dev.apply_config(&bad).err();
    let detail = err.as_ref().and_then(|e| e.downcast_ref::<DeviceError>()).map(|d| (d.status, d.payload.clone()));
    c.check("invalid key -> ERR_INVALID_CONFIG naming UNSUPPORTED_KEY on pedal 2",
        detail == Some((status::INVALID_CONFIG, vec![0, 4, 1])), format!("{detail:?}"));
    let mut corrupt = protocol::encode_record(&harmless(ctrl, shift, alt), 0);
    corrupt[25] ^= 0x10;
    dev.upload_record(&corrupt, 40)?;
    let r = dev.request(cmd::VALIDATE_CONFIG, &[]);
    let rs = r.as_ref().err().and_then(|e| e.downcast_ref::<DeviceError>()).map(|d| d.payload.first().copied());
    c.check("record damaged in transit -> ERR_INVALID_CONFIG (BAD_CRC)", rs == Some(Some(5)), format!("{rs:?}"));
    dev.request(cmd::ABORT_CONFIG, &[])?;
    c.check("rejected updates left the settings unchanged", dev.get_config()?.0 == *original, String::new());

    // Interrupted transfer: connection closes mid-upload.
    dev.request(cmd::BEGIN_CONFIG, &40u16.to_le_bytes())?;
    dev.request(cmd::WRITE_CONFIG, &p)?;
    dev.reopen()?;
    let st = dev.status()?;
    c.check("closing the connection mid-upload discards it", st.staging == 0 && dev.get_config()?.0 == *original, format!("staging {}", st.staging));

    // A real update, in 7-byte chunks, verified by reading back.
    let before = dev.status()?.sequence;
    let cfg_a = harmless(ctrl, shift, alt);
    dev.upload_record(&protocol::encode_record(&cfg_a, 0), 7)?;
    dev.request(cmd::VALIDATE_CONFIG, &[])?;
    let r = dev.commit()?;
    let (back, seq) = dev.get_config()?;
    c.check("chunked update commits, persists and reads back", r.save_status == 0 && back == cfg_a && seq == before.wrapping_add(1) || (before == 0 && seq == 1 && back == cfg_a),
        format!("save {}, sequence {before} -> {seq}", protocol::save_status_name(r.save_status)));

    let r = dev.apply_config(&cfg_a)?;
    c.check("identical settings -> UNCHANGED, nothing written", r.save_status == 1 && dev.status()?.sequence == seq, String::new());

    // Retried commit (same request id) is not executed twice.
    let cfg_b = harmless(shift, ctrl, alt);
    dev.upload_record(&protocol::encode_record(&cfg_b, 0), 40)?;
    dev.request(cmd::VALIDATE_CONFIG, &[])?;
    let id = dev.fresh_id();
    let a = dev.exchange(1, id, cmd::COMMIT_CONFIG, &[])?;
    let b = dev.exchange(1, id, cmd::COMMIT_CONFIG, &[])?;
    let seq_b = dev.status()?.sequence;
    c.check("resent COMMIT with the same request id saves once", a.status == 0 && a == b && seq_b == seq.wrapping_add(1),
        format!("sequence {seq} -> {seq_b}"));

    c.check("RESET without confirmation -> ERR_NOT_CONFIRMED and no change",
        status_of(&dev.request(cmd::RESET_CONFIG, b"yes")) == Some(status::NOT_CONFIRMED) && dev.get_config()?.0 == cfg_b, String::new());
    c.check("CLEAR_BONDS without confirmation -> ERR_NOT_CONFIRMED",
        status_of(&dev.request(cmd::CLEAR_BONDS, &[])) == Some(status::NOT_CONFIRMED), String::new());
    Ok(())
}
