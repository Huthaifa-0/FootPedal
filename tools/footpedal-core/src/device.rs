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
    /// The power switch has Bluetooth off (firmware m9+; older firmware
    /// reports false).
    pub bluetooth_switch_off: bool,
}

pub struct CommitResult {
    pub save_status: u8,
    pub slot: u8,
    pub sequence: u32,
}

/// Moves whole protocol frames to and from a FootPedal. The USB serial port
/// wraps frames in COBS; Bluetooth sends one raw frame per write and receives
/// one per notification (docs/CONFIGURATION_PROTOCOL.md).
pub trait FrameLink: Send {
    fn send_frame(&mut self, raw: &[u8]) -> Result<()>;
    /// Next frame's raw bytes within `timeout`, or None.
    fn recv_frame(&mut self, timeout: Duration) -> Result<Option<Vec<u8>>>;
    /// Send bytes exactly as given (tests of damaged frames). Serial only.
    fn send_raw(&mut self, _bytes: &[u8]) -> Result<()> {
        bail!("not supported on this connection")
    }
    /// Close and reconnect (the device discards a half-finished update).
    fn reopen(&mut self) -> Result<()> {
        bail!("not supported on this connection")
    }
    /// "USB" or "Bluetooth".
    fn kind(&self) -> &'static str;
}

/// The USB CDC serial port, in protocol mode.
pub struct SerialLink {
    port: Option<Box<dyn serialport::SerialPort>>,
    rx: Vec<u8>,
    path: String,
}

impl SerialLink {
    pub fn open(path: &str) -> Result<SerialLink> {
        let mut link = SerialLink { port: None, rx: Vec::new(), path: path.to_string() };
        link.connect()?;
        Ok(link)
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
}

impl FrameLink for SerialLink {
    fn send_frame(&mut self, raw: &[u8]) -> Result<()> {
        let mut wire = protocol::cobs_encode(raw);
        wire.push(0);
        self.send_raw(&wire)
    }

    fn recv_frame(&mut self, timeout: Duration) -> Result<Option<Vec<u8>>> {
        let deadline = Instant::now() + timeout;
        let mut buf = [0u8; 512];
        loop {
            if let Some(pos) = self.rx.iter().position(|&b| b == 0) {
                let chunk: Vec<u8> = self.rx.drain(..=pos).collect();
                if let Some(raw) = protocol::cobs_decode(&chunk[..chunk.len() - 1]) {
                    return Ok(Some(raw));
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

    fn send_raw(&mut self, bytes: &[u8]) -> Result<()> {
        self.port().write_all(bytes)?;
        self.port().flush()?;
        Ok(())
    }

    fn reopen(&mut self) -> Result<()> {
        self.port = None;
        sleep(Duration::from_millis(200));
        self.connect()
    }

    fn kind(&self) -> &'static str {
        "USB"
    }
}

pub struct Device {
    link: Box<dyn FrameLink>,
    next_id: u8,
    /// Where the device is: a serial port path, or "Bluetooth".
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
    /// Open a FootPedal on a USB serial port.
    pub fn open(path: &str) -> Result<Device> {
        Ok(Device::with_link(Box::new(SerialLink::open(path)?), path))
    }

    /// Use any frame link (Bluetooth, or an in-memory fake in tests).
    pub fn with_link(link: Box<dyn FrameLink>, path: &str) -> Device {
        Device { link, next_id: 1, path: path.to_string() }
    }

    /// "USB" or "Bluetooth".
    pub fn link_kind(&self) -> &'static str {
        self.link.kind()
    }

    /// Close the connection (the device discards any half-finished update),
    /// then connect again.
    pub fn reopen(&mut self) -> Result<()> {
        self.link.reopen()
    }

    /// Send bytes exactly as given (serial only; used to test damaged frames).
    pub fn send_bytes(&mut self, bytes: &[u8]) -> Result<()> {
        self.link.send_raw(bytes)
    }

    /// Next decodable frame within `timeout` (undecodable ones are skipped).
    pub fn read_frame(&mut self, timeout: Duration) -> Result<Option<Frame>> {
        let deadline = Instant::now() + timeout;
        while let Some(left) = deadline.checked_duration_since(Instant::now()) {
            match self.link.recv_frame(left)? {
                Some(raw) => {
                    if let Some(f) = Frame::parse(&raw) {
                        return Ok(Some(f));
                    }
                }
                None => return Ok(None),
            }
        }
        Ok(None)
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
        let raw = req.to_bytes();
        for _ in 0..ATTEMPTS {
            self.link.send_frame(&raw)?;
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
            bluetooth_switch_off: p.len() >= 24 && p[23] != 0,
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

#[cfg(test)]
mod tests {
    use super::*;
    use crate::protocol::{encode_record, Action, Config, Pedal};
    use std::collections::VecDeque;
    use std::sync::{Arc, Mutex};

    /// A FootPedal in memory, speaking raw frames like the Bluetooth link.
    #[derive(Default)]
    struct FakeState {
        max_payload: u16,
        record: Vec<u8>,
        staged: Vec<u8>,
        validated: bool,
        saves: u32,
        test_mode: bool,
        bluetooth_switch_off: bool,
        status_len: usize,
        drop_next_response: bool,
        last: Option<(u8, u8, Vec<u8>)>,
        out: VecDeque<Vec<u8>>,
        requests: u32,
    }

    struct FakeLink(Arc<Mutex<FakeState>>);

    fn reply(req: &Frame, status: u8, payload: Vec<u8>) -> Vec<u8> {
        Frame { version: 1, request_id: req.request_id, command: req.command, status, payload }.to_bytes()
    }

    impl FrameLink for FakeLink {
        fn send_frame(&mut self, raw: &[u8]) -> Result<()> {
            let mut s = self.0.lock().unwrap();
            s.requests += 1;
            let req = Frame::parse(raw).expect("valid request");
            // Retry cache, like the firmware: same id + command -> same response.
            if let Some((id, c, resp)) = s.last.clone() {
                if id == req.request_id && c == req.command {
                    s.out.push_back(resp);
                    return Ok(());
                }
            }
            let resp = match req.command {
                cmd::GET_DEVICE_INFO => {
                    let mut p = vec![0u8; 26];
                    p[0] = 1;
                    p[1..5].copy_from_slice(b"fake");
                    p[17] = 3;
                    p[18] = 1;
                    p[19] = 1;
                    p[20..22].copy_from_slice(&s.max_payload.to_le_bytes());
                    reply(&req, 0, p)
                }
                cmd::GET_STATUS => {
                    let mut p = vec![0u8; if s.status_len == 0 { 24 } else { s.status_len }];
                    if p.len() > 22 {
                        p[22] = s.test_mode as u8;
                    }
                    if p.len() > 23 {
                        p[23] = s.bluetooth_switch_off as u8;
                    }
                    reply(&req, 0, p)
                }
                cmd::GET_CONFIG => {
                    let off = u16::from_le_bytes([req.payload[0], req.payload[1]]) as usize;
                    let n = (s.record.len() - off).min(s.max_payload as usize - 4);
                    let mut p = (s.record.len() as u16).to_le_bytes().to_vec();
                    p.extend_from_slice(&(off as u16).to_le_bytes());
                    p.extend_from_slice(&s.record[off..off + n]);
                    reply(&req, 0, p)
                }
                cmd::BEGIN_CONFIG => {
                    s.staged.clear();
                    s.validated = false;
                    reply(&req, 0, vec![])
                }
                cmd::WRITE_CONFIG => {
                    assert!(req.payload.len() <= s.max_payload as usize, "write larger than the link allows");
                    s.staged.extend_from_slice(&req.payload[2..]);
                    s.validated = false;
                    reply(&req, 0, (s.staged.len() as u16).to_le_bytes().to_vec())
                }
                cmd::VALIDATE_CONFIG => {
                    s.validated = protocol::decode_record(&s.staged).is_ok();
                    reply(&req, if s.validated { 0 } else { status::INVALID_CONFIG }, vec![])
                }
                cmd::COMMIT_CONFIG => {
                    if !s.validated {
                        reply(&req, status::BAD_STATE, vec![])
                    } else {
                        s.saves += 1;
                        s.record = s.staged.clone();
                        reply(&req, 0, vec![0, 0, 1, 0, 0, 0])
                    }
                }
                cmd::SET_TEST_MODE => {
                    s.test_mode = req.payload[0] == 1;
                    reply(&req, 0, vec![s.test_mode as u8, 30])
                }
                _ => reply(&req, status::UNKNOWN_COMMAND, vec![]),
            };
            s.last = Some((req.request_id, req.command, resp.clone()));
            if s.drop_next_response {
                s.drop_next_response = false; // lost on the air; the host must resend
            } else {
                s.out.push_back(resp);
            }
            Ok(())
        }

        fn recv_frame(&mut self, _timeout: Duration) -> Result<Option<Vec<u8>>> {
            Ok(self.0.lock().unwrap().out.pop_front())
        }

        fn kind(&self) -> &'static str {
            "Bluetooth"
        }
    }

    fn sample() -> Config {
        Config {
            schema_version: 1,
            pedals: [
                Pedal { enabled: true, action: Action::Keyboard { modifiers: 0, key: 0xE1 } },
                Pedal { enabled: true, action: Action::Keyboard { modifiers: 0x01, key: 0x06 } },
                Pedal { enabled: false, action: Action::Scroll { vertical: -3, horizontal: 0 } },
            ],
        }
    }

    fn fake(max_payload: u16) -> (Device, Arc<Mutex<FakeState>>) {
        let state = Arc::new(Mutex::new(FakeState {
            max_payload,
            record: encode_record(&sample(), 7).to_vec(),
            ..Default::default()
        }));
        (Device::with_link(Box::new(FakeLink(state.clone())), "Bluetooth"), state)
    }

    #[test]
    fn small_link_reads_config_in_chunks() {
        let (mut d, s) = fake(16); // 12 data bytes per GET_CONFIG response
        let (cfg, seq) = d.get_config().unwrap();
        assert_eq!((cfg, seq), (sample(), 7));
        assert!(s.lock().unwrap().requests >= 4);
        assert_eq!(d.link_kind(), "Bluetooth");
    }

    #[test]
    fn update_respects_link_payload_and_commits_once() {
        let (mut d, s) = fake(16); // writes must be split into 14-byte chunks
        let mut new_cfg = sample();
        new_cfg.pedals[0].action = Action::MouseButton(0x02);
        let r = d.apply_config(&new_cfg).unwrap();
        assert_eq!(r.save_status, 0);
        assert_eq!(d.get_config().unwrap().0, new_cfg);
        assert_eq!(s.lock().unwrap().saves, 1);
    }

    #[test]
    fn lost_response_is_resent_and_not_executed_twice() {
        let (mut d, s) = fake(56);
        let mut new_cfg = sample();
        new_cfg.pedals[1].enabled = false;
        // Stage and validate, then lose the COMMIT response once.
        d.upload_record(&encode_record(&new_cfg, 0), 54).unwrap();
        d.request(cmd::VALIDATE_CONFIG, &[]).unwrap();
        s.lock().unwrap().drop_next_response = true;
        d.commit().unwrap();
        assert_eq!(s.lock().unwrap().saves, 1);
    }

    #[test]
    fn test_mode_round_trip() {
        let (mut d, _) = fake(56);
        assert_eq!(d.set_test_mode(true).unwrap(), (true, 30));
        assert!(d.status().unwrap().test_mode);
        assert_eq!(d.set_test_mode(false).unwrap(), (false, 30));
        assert!(!d.status().unwrap().test_mode);
    }

    #[test]
    fn bluetooth_switch_reported() {
        let (mut d, s) = fake(56);
        assert!(!d.status().unwrap().bluetooth_switch_off);
        s.lock().unwrap().bluetooth_switch_off = true;
        assert!(d.status().unwrap().bluetooth_switch_off);
        // Firmware before the switch sends 23 bytes: reads as "on".
        s.lock().unwrap().status_len = 23;
        assert!(!d.status().unwrap().bluetooth_switch_off);
    }
}
