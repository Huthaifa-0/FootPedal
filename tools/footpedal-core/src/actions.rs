//! Human-readable action specs <-> protocol actions.
//!
//! Grammar (case-insensitive):
//!   none
//!   key:<KEY>            e.g. key:SPACE, key:F13, key:0x2C
//!   key:<MOD>+...+<KEY>  e.g. key:CTRL+C, key:CMD+SHIFT+Z
//!   key:<MOD>[+<MOD>]    modifiers only, e.g. key:SHIFT, key:CTRL+ALT
//!   mouse:<BUTTON>       left | right | middle | back | forward
//!   scroll:<V>[,<H>]     steps per press; V>0 up, V<0 down, H>0 right (|n| <= 10)
//!
//! Keys are HID usages (physical key positions); the computer's keyboard layout
//! decides which character a key produces.

use crate::protocol::Action;

const MODIFIERS: &[(&str, u8)] = &[
    ("CTRL", 0x01), ("CONTROL", 0x01), ("LCTRL", 0x01), ("LEFT_CTRL", 0x01),
    ("SHIFT", 0x02), ("LSHIFT", 0x02), ("LEFT_SHIFT", 0x02),
    ("ALT", 0x04), ("OPTION", 0x04), ("OPT", 0x04), ("LALT", 0x04), ("LEFT_ALT", 0x04),
    ("GUI", 0x08), ("CMD", 0x08), ("COMMAND", 0x08), ("WIN", 0x08), ("META", 0x08),
    ("SUPER", 0x08), ("LGUI", 0x08), ("LEFT_GUI", 0x08),
    ("RCTRL", 0x10), ("RIGHT_CTRL", 0x10),
    ("RSHIFT", 0x20), ("RIGHT_SHIFT", 0x20),
    ("RALT", 0x40), ("RIGHT_ALT", 0x40), ("ROPTION", 0x40),
    ("RGUI", 0x80), ("RIGHT_GUI", 0x80), ("RCMD", 0x80),
];

const MODIFIER_NAMES: [&str; 8] = ["Ctrl", "Shift", "Alt/Option", "Cmd/Win", "Right Ctrl", "Right Shift", "Right Alt", "Right Cmd/Win"];

const NAMED_KEYS: &[(&str, u8)] = &[
    ("ENTER", 0x28), ("RETURN", 0x28), ("ESC", 0x29), ("ESCAPE", 0x29), ("BACKSPACE", 0x2A),
    ("TAB", 0x2B), ("SPACE", 0x2C), ("MINUS", 0x2D), ("EQUAL", 0x2E), ("LEFTBRACKET", 0x2F),
    ("RIGHTBRACKET", 0x30), ("BACKSLASH", 0x31), ("SEMICOLON", 0x33), ("QUOTE", 0x34),
    ("GRAVE", 0x35), ("COMMA", 0x36), ("PERIOD", 0x37), ("SLASH", 0x38), ("CAPSLOCK", 0x39),
    ("PRINTSCREEN", 0x46), ("SCROLLLOCK", 0x47), ("PAUSE", 0x48), ("INSERT", 0x49),
    ("HOME", 0x4A), ("PAGEUP", 0x4B), ("DELETE", 0x4C), ("END", 0x4D), ("PAGEDOWN", 0x4E),
    ("RIGHT", 0x4F), ("LEFT", 0x50), ("DOWN", 0x51), ("UP", 0x52),
];

const MOUSE_BUTTONS: &[(&str, u8)] = &[("LEFT", 0x01), ("RIGHT", 0x02), ("MIDDLE", 0x04), ("BACK", 0x08), ("FORWARD", 0x10)];

fn key_usage(name: &str) -> Option<u8> {
    let n = name.to_ascii_uppercase();
    if let Some(hex) = n.strip_prefix("0X") {
        return u8::from_str_radix(hex, 16).ok();
    }
    if n.len() == 1 {
        let c = n.as_bytes()[0];
        return match c {
            b'A'..=b'Z' => Some(0x04 + (c - b'A')),
            b'1'..=b'9' => Some(0x1E + (c - b'1')),
            b'0' => Some(0x27),
            _ => None,
        };
    }
    if let Some(num) = n.strip_prefix('F').and_then(|d| d.parse::<u8>().ok()) {
        return match num {
            1..=12 => Some(0x3A + num - 1),
            13..=24 => Some(0x68 + num - 13),
            _ => None,
        };
    }
    NAMED_KEYS.iter().find(|(k, _)| *k == n).map(|(_, u)| *u)
}

fn key_name(usage: u8) -> String {
    match usage {
        0x04..=0x1D => ((b'A' + usage - 0x04) as char).to_string(),
        0x1E..=0x26 => ((b'1' + usage - 0x1E) as char).to_string(),
        0x27 => "0".into(),
        0x3A..=0x45 => format!("F{}", usage - 0x3A + 1),
        0x68..=0x73 => format!("F{}", usage - 0x68 + 13),
        0xE0..=0xE7 => MODIFIER_NAMES[(usage - 0xE0) as usize].to_string(),
        _ => NAMED_KEYS
            .iter()
            .find(|(_, u)| *u == usage)
            .map(|(k, _)| k.to_string())
            .unwrap_or_else(|| format!("0x{usage:02X}")),
    }
}

/// Every non-modifier key a pedal can send, grouped for pickers, with the
/// name `parse_action` accepts and its HID usage. Order: letters, digits,
/// F1-F24, then named keys.
pub fn key_catalog() -> Vec<(&'static str, String, u8)> {
    let mut v = Vec::new();
    for c in b'A'..=b'Z' {
        v.push(("Letters", (c as char).to_string(), 0x04 + (c - b'A')));
    }
    for (i, d) in "1234567890".chars().enumerate() {
        v.push(("Numbers", d.to_string(), 0x1E + i as u8));
    }
    for n in 1..=24u8 {
        v.push(("Function keys", format!("F{n}"), if n <= 12 { 0x3A + n - 1 } else { 0x68 + n - 13 }));
    }
    let mut seen = std::collections::HashSet::new();
    for (name, usage) in NAMED_KEYS {
        if seen.insert(*usage) {
            v.push(("Other keys", name.to_string(), *usage));
        }
    }
    v
}

/// Left-hand modifiers offered as checkboxes: (label, bit).
pub const MODIFIER_CHOICES: [(&str, u8); 4] = [("Ctrl", 0x01), ("Shift", 0x02), ("Alt / Option", 0x04), ("Cmd / Windows", 0x08)];

/// Plain name of a key usage (e.g. "C", "F13", "SPACE", "Shift").
pub fn key_label(usage: u8) -> String {
    key_name(usage)
}

pub fn parse_action(spec: &str) -> Result<Action, String> {
    let spec = spec.trim();
    if spec.eq_ignore_ascii_case("none") {
        return Ok(Action::None);
    }
    let (kind, rest) = spec.split_once(':').ok_or_else(|| format!("'{spec}': expected none, key:..., mouse:... or scroll:..."))?;
    match kind.to_ascii_lowercase().as_str() {
        "key" => {
            let mut mods = 0u8;
            let mut key = None;
            for part in rest.split('+').map(str::trim) {
                if let Some((_, bit)) = MODIFIERS.iter().find(|(m, _)| m.eq_ignore_ascii_case(part)) {
                    mods |= bit;
                } else if key.is_none() {
                    key = Some(key_usage(part).ok_or_else(|| format!("unknown key '{part}'"))?);
                } else {
                    return Err(format!("'{rest}': only one non-modifier key is allowed"));
                }
            }
            Ok(match key {
                Some(k) => Action::Keyboard { modifiers: mods, key: k },
                // A single modifier is stored as its own key usage (like the defaults).
                None if mods.count_ones() == 1 => Action::Keyboard { modifiers: 0, key: 0xE0 + mods.trailing_zeros() as u8 },
                None if mods != 0 => Action::Keyboard { modifiers: mods, key: 0 },
                None => return Err("key: needs a key or modifier".into()),
            })
        }
        "mouse" => MOUSE_BUTTONS
            .iter()
            .find(|(b, _)| b.eq_ignore_ascii_case(rest.trim()))
            .map(|(_, bit)| Action::MouseButton(*bit))
            .ok_or_else(|| format!("unknown mouse button '{rest}' (left, right, middle, back, forward)")),
        "scroll" => {
            let mut it = rest.split(',').map(|s| s.trim().parse::<i8>());
            let v = it.next().ok_or("scroll: needs a number")?.map_err(|_| format!("bad scroll amount '{rest}'"))?;
            let h = match it.next() {
                Some(r) => r.map_err(|_| format!("bad scroll amount '{rest}'"))?,
                None => 0,
            };
            if v.unsigned_abs() > 10 || h.unsigned_abs() > 10 || (v == 0 && h == 0) {
                return Err("scroll amounts must be between -10 and 10, and not both 0".into());
            }
            Ok(Action::Scroll { vertical: v, horizontal: h })
        }
        _ => Err(format!("unknown action type '{kind}'")),
    }
}

pub fn describe(a: &Action) -> String {
    match *a {
        Action::None => "nothing".into(),
        Action::Keyboard { modifiers, key } => {
            let mut parts: Vec<String> = (0..8)
                .filter(|b| modifiers & (1 << b) != 0)
                .map(|b| MODIFIER_NAMES[b].to_string())
                .collect();
            if key != 0 {
                parts.push(key_name(key));
            }
            format!("key {}", parts.join(" + "))
        }
        Action::MouseButton(b) => {
            let name = MOUSE_BUTTONS.iter().find(|(_, bit)| *bit == b).map(|(n, _)| n.to_ascii_lowercase());
            format!("{} mouse button", name.unwrap_or_else(|| format!("0x{b:02X}")))
        }
        Action::Scroll { vertical, horizontal } => {
            let mut parts = vec![];
            if vertical != 0 {
                parts.push(format!("{} {}", if vertical > 0 { "up" } else { "down" }, vertical.unsigned_abs()));
            }
            if horizontal != 0 {
                parts.push(format!("{} {}", if horizontal > 0 { "right" } else { "left" }, horizontal.unsigned_abs()));
            }
            format!("scroll {} per press", parts.join(", "))
        }
        Action::Unknown { kind, .. } => format!("unknown action type {kind}"),
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn parses_specs() {
        assert_eq!(parse_action("key:SHIFT"), Ok(Action::Keyboard { modifiers: 0, key: 0xE1 }));
        assert_eq!(parse_action("key:ctrl+c"), Ok(Action::Keyboard { modifiers: 0x01, key: 0x06 }));
        assert_eq!(parse_action("key:CMD+SHIFT+Z"), Ok(Action::Keyboard { modifiers: 0x0A, key: 0x1D }));
        assert_eq!(parse_action("key:CTRL+ALT"), Ok(Action::Keyboard { modifiers: 0x05, key: 0 }));
        assert_eq!(parse_action("key:F13"), Ok(Action::Keyboard { modifiers: 0, key: 0x68 }));
        assert_eq!(parse_action("key:space"), Ok(Action::Keyboard { modifiers: 0, key: 0x2C }));
        assert_eq!(parse_action("mouse:left"), Ok(Action::MouseButton(1)));
        assert_eq!(parse_action("scroll:-3"), Ok(Action::Scroll { vertical: -3, horizontal: 0 }));
        assert_eq!(parse_action("scroll:0,2"), Ok(Action::Scroll { vertical: 0, horizontal: 2 }));
        assert_eq!(parse_action("none"), Ok(Action::None));
        for bad in ["key:", "key:A+B", "key:NOPE", "mouse:side", "scroll:11", "scroll:0", "jump:1", "x"] {
            assert!(parse_action(bad).is_err(), "{bad} should be rejected");
        }
    }

    #[test]
    fn catalog_names_parse_back_to_their_usage() {
        let cat = key_catalog();
        for must in ["A", "Z", "0", "F1", "F24", "SPACE", "ENTER", "UP", "PAGEDOWN"] {
            assert!(cat.iter().any(|(_, n, _)| n == must), "{must} missing");
        }
        let mut usages: Vec<u8> = cat.iter().map(|(_, _, u)| *u).collect();
        usages.sort();
        usages.dedup();
        assert_eq!(usages.len(), cat.len(), "each key listed once");
        for (_, name, usage) in &cat {
            assert_eq!(parse_action(&format!("key:{name}")), Ok(Action::Keyboard { modifiers: 0, key: *usage }), "{name}");
        }
    }

    #[test]
    fn describes_actions() {
        assert_eq!(describe(&Action::Keyboard { modifiers: 0, key: 0xE1 }), "key Shift");
        assert_eq!(describe(&Action::Keyboard { modifiers: 0x01, key: 0x06 }), "key Ctrl + C");
        assert_eq!(describe(&Action::MouseButton(2)), "right mouse button");
        assert_eq!(describe(&Action::Scroll { vertical: -3, horizontal: 0 }), "scroll down 3 per press");
    }
}
