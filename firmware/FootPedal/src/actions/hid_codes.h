// Standard HID usage codes (USB HID Usage Tables, Keyboard/Keypad page 0x07
// and Button page 0x09). Hardware-independent.
//
// These are physical key positions, not characters: the host's keyboard layout
// decides which character a usage produces.
#pragma once
#include <stdint.h>

namespace footpedal {
namespace hid {

// Modifier bits in the first byte of a boot-compatible keyboard report.
constexpr uint8_t kModLeftCtrl   = 0x01;
constexpr uint8_t kModLeftShift  = 0x02;
constexpr uint8_t kModLeftAlt    = 0x04;  // Option on macOS
constexpr uint8_t kModLeftGui    = 0x08;  // Command on macOS, Windows key on Windows
constexpr uint8_t kModRightCtrl  = 0x10;
constexpr uint8_t kModRightShift = 0x20;
constexpr uint8_t kModRightAlt   = 0x40;
constexpr uint8_t kModRightGui   = 0x80;

// Keyboard page usages (subset; any usage in the supported ranges is valid).
constexpr uint8_t kKeyNone      = 0x00;
constexpr uint8_t kKeyA         = 0x04;  // A..Z = 0x04..0x1D
constexpr uint8_t kKeyZ         = 0x1D;
constexpr uint8_t kKey1         = 0x1E;  // 1..9 = 0x1E..0x26, 0 = 0x27
constexpr uint8_t kKey0         = 0x27;
constexpr uint8_t kKeyEnter     = 0x28;
constexpr uint8_t kKeyEscape    = 0x29;
constexpr uint8_t kKeyBackspace = 0x2A;
constexpr uint8_t kKeyTab       = 0x2B;
constexpr uint8_t kKeySpace     = 0x2C;
constexpr uint8_t kKeyF1        = 0x3A;  // F1..F12 = 0x3A..0x45
constexpr uint8_t kKeyF12       = 0x45;
constexpr uint8_t kKeyPageUp    = 0x4B;
constexpr uint8_t kKeyPageDown  = 0x4E;
constexpr uint8_t kKeyRight     = 0x4F;
constexpr uint8_t kKeyLeft      = 0x50;
constexpr uint8_t kKeyDown      = 0x51;
constexpr uint8_t kKeyUp        = 0x52;
constexpr uint8_t kKeyF13       = 0x68;  // F13..F24 = 0x68..0x73
constexpr uint8_t kKeyF24       = 0x73;

// Modifier keys as usages. A mapping may name these as its key; they are
// reported through the modifier byte, not the key array.
constexpr uint8_t kKeyLeftCtrl   = 0xE0;
constexpr uint8_t kKeyLeftShift  = 0xE1;
constexpr uint8_t kKeyLeftAlt    = 0xE2;
constexpr uint8_t kKeyLeftGui    = 0xE3;
constexpr uint8_t kKeyRightCtrl  = 0xE4;
constexpr uint8_t kKeyRightShift = 0xE5;
constexpr uint8_t kKeyRightAlt   = 0xE6;
constexpr uint8_t kKeyRightGui   = 0xE7;

// Supported ordinary key range for v1: A (0x04) through F24 (0x73).
constexpr uint8_t kFirstSupportedKey = 0x04;
constexpr uint8_t kLastSupportedKey  = 0x73;

inline bool isModifierUsage(uint8_t usage) { return usage >= 0xE0 && usage <= 0xE7; }
inline uint8_t modifierBitForUsage(uint8_t usage) {
  return isModifierUsage(usage) ? static_cast<uint8_t>(1u << (usage - 0xE0)) : 0;
}
inline bool isSupportedKey(uint8_t usage) {
  return (usage >= kFirstSupportedKey && usage <= kLastSupportedKey) || isModifierUsage(usage);
}

// Mouse buttons (Button page bits in the mouse report).
constexpr uint8_t kMouseLeft    = 0x01;
constexpr uint8_t kMouseRight   = 0x02;
constexpr uint8_t kMouseMiddle  = 0x04;
constexpr uint8_t kMouseBack    = 0x08;  // Button 4; support varies by OS/app
constexpr uint8_t kMouseForward = 0x10;  // Button 5; support varies by OS/app
constexpr uint8_t kMouseButtonCount = 5;
constexpr uint8_t kMouseAllButtons  = 0x1F;

// Boot keyboard reports carry at most this many non-modifier keys.
constexpr uint8_t kMaxReportKeys = 6;

}  // namespace hid
}  // namespace footpedal
