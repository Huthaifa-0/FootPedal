//! Wire format of the FootPedal configuration protocol v1 and storage record
//! format 1. Mirrors firmware/FootPedal/src/{protocol,storage}; see
//! docs/CONFIGURATION_PROTOCOL.md.

pub const PROTOCOL_VERSION: u8 = 1;
pub const MAX_PAYLOAD: usize = 256;
pub const RECORD_SIZE: usize = 40;
pub const PEDAL_COUNT: usize = 3;
pub const SCHEMA_VERSION: u8 = 1;
pub const RECORD_FORMAT: u8 = 1;

pub mod cmd {
    pub const GET_DEVICE_INFO: u8 = 0x01;
    pub const GET_STATUS: u8 = 0x02;
    pub const GET_CONFIG: u8 = 0x03;
    pub const BEGIN_CONFIG: u8 = 0x10;
    pub const WRITE_CONFIG: u8 = 0x11;
    pub const VALIDATE_CONFIG: u8 = 0x12;
    pub const COMMIT_CONFIG: u8 = 0x13;
    pub const ABORT_CONFIG: u8 = 0x14;
    pub const RESET_CONFIG: u8 = 0x20;
    pub const CLEAR_BONDS: u8 = 0x21;
    pub const OPEN_PAIRING_WINDOW: u8 = 0x22;
    pub const SET_TEST_MODE: u8 = 0x23;
}

pub mod status {
    pub const OK: u8 = 0;
    pub const UNKNOWN_COMMAND: u8 = 1;
    pub const BAD_LENGTH: u8 = 2;
    pub const BAD_VERSION: u8 = 3;
    pub const INVALID_CONFIG: u8 = 4;
    pub const BAD_STATE: u8 = 9;
    pub const BAD_OFFSET: u8 = 10;
    pub const NOT_CONFIRMED: u8 = 11;
    pub const BAD_FRAME: u8 = 12;
}

/// Plain-language explanation of a status code, for people, not just numbers.
pub fn status_text(s: u8) -> &'static str {
    match s {
        0 => "OK",
        1 => "the device does not know this command (firmware too old?)",
        2 => "the request had the wrong amount of data",
        3 => "the device speaks a different protocol version",
        4 => "the device rejected the new settings as invalid",
        5 => "the device could not save to its memory; the previous settings are still in place",
        6 => "the device is busy with another configuration session",
        7 => "not connected",
        8 => "the device does not support this request",
        9 => "the request came at the wrong step of the update",
        10 => "a piece of the settings arrived out of order",
        11 => "the device needs an explicit confirmation for this",
        12 => "the message was damaged on the way",
        _ => "unknown error",
    }
}

pub fn record_status_name(s: u8) -> &'static str {
    ["OK", "EMPTY", "BAD_LENGTH", "BAD_MAGIC", "UNSUPPORTED_FORMAT", "BAD_CRC", "INVALID_CONFIG"]
        .get(s as usize)
        .copied()
        .unwrap_or("UNKNOWN")
}

pub fn config_error_name(e: u8) -> &'static str {
    [
        "OK",
        "BAD_SCHEMA_VERSION",
        "UNKNOWN_ACTION_TYPE",
        "EMPTY_KEYBOARD_ACTION",
        "UNSUPPORTED_KEY",
        "BAD_MOUSE_BUTTON",
        "BAD_SCROLL",
        "UNUSED_FIELDS_NOT_ZERO",
    ]
    .get(e as usize)
    .copied()
    .unwrap_or("UNKNOWN")
}

pub fn save_status_name(s: u8) -> &'static str {
    ["SAVED", "UNCHANGED", "INVALID_CONFIG", "WRITE_FAILED", "VERIFY_FAILED"]
        .get(s as usize)
        .copied()
        .unwrap_or("UNKNOWN")
}

// --- Checksums -------------------------------------------------------------

pub fn crc16_ccitt(data: &[u8]) -> u16 {
    let mut crc: u16 = 0xFFFF;
    for &b in data {
        crc ^= (b as u16) << 8;
        for _ in 0..8 {
            crc = if crc & 0x8000 != 0 { (crc << 1) ^ 0x1021 } else { crc << 1 };
        }
    }
    crc
}

pub fn crc32(data: &[u8], crc: u32) -> u32 {
    let mut crc = !crc;
    for &b in data {
        crc ^= b as u32;
        for _ in 0..8 {
            crc = (crc >> 1) ^ (0xEDB8_8320 & 0u32.wrapping_sub(crc & 1));
        }
    }
    !crc
}

// --- COBS ------------------------------------------------------------------

pub fn cobs_encode(input: &[u8]) -> Vec<u8> {
    let mut out = vec![0u8];
    let mut code_idx = 0;
    let mut code: u8 = 1;
    for &b in input {
        if b == 0 {
            out[code_idx] = code;
            code_idx = out.len();
            out.push(0);
            code = 1;
        } else {
            out.push(b);
            code += 1;
            if code == 0xFF {
                out[code_idx] = code;
                code_idx = out.len();
                out.push(0);
                code = 1;
            }
        }
    }
    out[code_idx] = code;
    out
}

pub fn cobs_decode(input: &[u8]) -> Option<Vec<u8>> {
    let mut out = Vec::with_capacity(input.len());
    let mut i = 0;
    while i < input.len() {
        let code = input[i];
        i += 1;
        if code == 0 {
            return None;
        }
        for _ in 1..code {
            if i >= input.len() || input[i] == 0 {
                return None;
            }
            out.push(input[i]);
            i += 1;
        }
        if code != 0xFF && i < input.len() {
            out.push(0);
        }
    }
    Some(out)
}

// --- Frames ----------------------------------------------------------------

#[derive(Clone, Debug, PartialEq)]
pub struct Frame {
    pub version: u8,
    pub request_id: u8,
    pub command: u8,
    pub status: u8,
    pub payload: Vec<u8>,
}

impl Frame {
    pub fn to_bytes(&self) -> Vec<u8> {
        let len = self.payload.len() as u16;
        let mut v = vec![self.version, self.request_id, self.command, self.status, len as u8, (len >> 8) as u8];
        v.extend_from_slice(&self.payload);
        let crc = crc16_ccitt(&v);
        v.push(crc as u8);
        v.push((crc >> 8) as u8);
        v
    }

    pub fn parse(data: &[u8]) -> Option<Frame> {
        if data.len() < 8 {
            return None;
        }
        let len = u16::from_le_bytes([data[4], data[5]]) as usize;
        if len > MAX_PAYLOAD || data.len() != 8 + len {
            return None;
        }
        let crc = u16::from_le_bytes([data[6 + len], data[7 + len]]);
        if crc != crc16_ccitt(&data[..6 + len]) {
            return None;
        }
        Some(Frame {
            version: data[0],
            request_id: data[1],
            command: data[2],
            status: data[3],
            payload: data[6..6 + len].to_vec(),
        })
    }
}

// --- Configuration model and record format 1 --------------------------------

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Action {
    None,
    Keyboard { modifiers: u8, key: u8 },
    MouseButton(u8),
    Scroll { vertical: i8, horizontal: i8 },
    /// An action type this client does not know (kept so it round-trips).
    Unknown { kind: u8, bytes: [u8; 5] },
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Pedal {
    pub enabled: bool,
    pub action: Action,
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Config {
    pub schema_version: u8,
    pub pedals: [Pedal; PEDAL_COUNT],
}

pub fn encode_record(cfg: &Config, sequence: u32) -> [u8; RECORD_SIZE] {
    let mut r = [0u8; RECORD_SIZE];
    r[..4].copy_from_slice(b"FPCF");
    r[4] = RECORD_FORMAT;
    r[5] = cfg.schema_version;
    r[6..8].copy_from_slice(&24u16.to_le_bytes());
    r[8..12].copy_from_slice(&sequence.to_le_bytes());
    for (i, p) in cfg.pedals.iter().enumerate() {
        let e = &mut r[16 + i * 8..24 + i * 8];
        e[0] = p.enabled as u8;
        match p.action {
            Action::None => e[1] = 0,
            Action::Keyboard { modifiers, key } => {
                e[1] = 1;
                e[2] = modifiers;
                e[3] = key;
            }
            Action::MouseButton(b) => {
                e[1] = 2;
                e[4] = b;
            }
            Action::Scroll { vertical, horizontal } => {
                e[1] = 3;
                e[5] = vertical as u8;
                e[6] = horizontal as u8;
            }
            Action::Unknown { kind, bytes } => {
                e[1] = kind;
                e[2..7].copy_from_slice(&bytes);
            }
        }
    }
    let crc = crc32(&r[16..], crc32(&r[..12], 0));
    r[12..16].copy_from_slice(&crc.to_le_bytes());
    r
}

/// Structural decode (magic, versions, length, CRC). Returns (config, sequence).
pub fn decode_record(r: &[u8]) -> Result<(Config, u32), &'static str> {
    if r.len() != RECORD_SIZE {
        return Err("wrong length");
    }
    if &r[..4] != b"FPCF" {
        return Err("bad magic");
    }
    if r[4] != RECORD_FORMAT || u16::from_le_bytes([r[6], r[7]]) != 24 {
        return Err("unsupported record format");
    }
    let crc = u32::from_le_bytes([r[12], r[13], r[14], r[15]]);
    if crc != crc32(&r[16..], crc32(&r[..12], 0)) {
        return Err("checksum mismatch");
    }
    let mut pedals = [Pedal { enabled: false, action: Action::None }; PEDAL_COUNT];
    for (i, p) in pedals.iter_mut().enumerate() {
        let e = &r[16 + i * 8..24 + i * 8];
        p.enabled = e[0] == 1;
        p.action = match e[1] {
            0 => Action::None,
            1 => Action::Keyboard { modifiers: e[2], key: e[3] },
            2 => Action::MouseButton(e[4]),
            3 => Action::Scroll { vertical: e[5] as i8, horizontal: e[6] as i8 },
            k => Action::Unknown { kind: k, bytes: [e[2], e[3], e[4], e[5], e[6]] },
        };
    }
    Ok((Config { schema_version: r[5], pedals }, u32::from_le_bytes([r[8], r[9], r[10], r[11]])))
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn checksums_match_standard_vectors_and_firmware() {
        assert_eq!(crc16_ccitt(b"123456789"), 0x29B1);
        assert_eq!(crc32(b"123456789", 0), 0xCBF4_3926);
    }

    #[test]
    fn cobs_roundtrip() {
        let mut seed: u32 = 1;
        for n in 0..700usize {
            let data: Vec<u8> = (0..n)
                .map(|_| {
                    seed = seed.wrapping_mul(1_103_515_245).wrapping_add(12345);
                    if (seed >> 16) % 4 == 0 { 0 } else { (seed >> 8) as u8 }
                })
                .collect();
            let enc = cobs_encode(&data);
            assert!(!enc.contains(&0));
            assert_eq!(cobs_decode(&enc).unwrap(), data);
        }
        assert_eq!(cobs_decode(&cobs_encode(&[0xAB; 600])).unwrap(), vec![0xAB; 600]);
        assert!(cobs_decode(&[0x05, 0x11]).is_none());
    }

    #[test]
    fn frame_roundtrip_and_crc_check() {
        let f = Frame { version: 1, request_id: 7, command: 1, status: 0, payload: vec![] };
        let mut b = f.to_bytes();
        assert_eq!(Frame::parse(&b), Some(f));
        b[2] ^= 1;
        assert_eq!(Frame::parse(&b), None);
    }

    #[test]
    fn record_roundtrip() {
        let cfg = Config {
            schema_version: 1,
            pedals: [
                Pedal { enabled: true, action: Action::Keyboard { modifiers: 0x01, key: 0x06 } },
                Pedal { enabled: false, action: Action::MouseButton(0x02) },
                Pedal { enabled: true, action: Action::Scroll { vertical: -3, horizontal: 1 } },
            ],
        };
        let r = encode_record(&cfg, 42);
        assert_eq!(decode_record(&r), Ok((cfg, 42)));
        let mut bad = r;
        bad[20] ^= 0x80;
        assert!(decode_record(&bad).is_err());
    }
}
