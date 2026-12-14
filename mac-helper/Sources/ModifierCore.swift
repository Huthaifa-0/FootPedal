// Pure logic of the FootPedal Helper: which modifiers the pedal holds and how
// they are added to events from other keyboards and mice. No devices here, so
// it is unit-tested (mac-helper/Tests).

import CoreGraphics

/// The event flag for a HID keyboard modifier usage (page 0x07, 0xE0–0xE7).
/// Left and right keys map to the same flag; anything else maps to none.
func flagsForModifierUsage(_ usage: UInt32) -> CGEventFlags {
  switch usage {
  case 0xE0, 0xE4: return .maskControl
  case 0xE1, 0xE5: return .maskShift
  case 0xE2, 0xE6: return .maskAlternate
  case 0xE3, 0xE7: return .maskCommand
  default: return []
  }
}

/// Modifiers held on each keyboard device (the pedal, which can show up twice
/// over USB and Bluetooth, and every other keyboard). The effective flags are
/// the OR over all devices, and a device that goes away takes its held keys
/// with it.
struct PedalModifierState {
  private var held: [Int: Set<UInt32>] = [:]

  mutating func set(device: Int, usage: UInt32, pressed: Bool) {
    guard flagsForModifierUsage(usage) != [] else { return }
    if pressed {
      held[device, default: []].insert(usage)
    } else {
      held[device]?.remove(usage)
    }
  }

  mutating func removeDevice(_ device: Int) {
    held[device] = nil
  }

  /// Checks every held key against the device: `isDown` returns false for a
  /// key that is up (its release was missed), true if down, nil if it cannot
  /// be read (kept). Prevents a missed release from sticking a modifier.
  mutating func reconcile(_ isDown: (_ device: Int, _ usage: UInt32) -> Bool?) {
    for (device, usages) in held {
      for u in usages where isDown(device, u) == false {
        held[device]?.remove(u)
      }
    }
  }

  /// Number of keys held over all devices.
  var heldCount: Int { held.values.reduce(0) { $0 + $1.count } }

  /// Device ids with keys held right now.
  var devicesHolding: [Int] { held.compactMap { $0.value.isEmpty ? nil : $0.key } }

  /// Forget everything held, e.g. when Input Monitoring is taken away and no
  /// release can arrive any more.
  mutating func clear() {
    held.removeAll()
  }

  var flags: CGEventFlags {
    var out: CGEventFlags = []
    for usages in held.values {
      for u in usages { out.formUnion(flagsForModifierUsage(u)) }
    }
    return out
  }

  /// True while at least one device has an entry (pressed something since it
  /// was seen and was not removed).
  var anyDevice: Bool { !held.isEmpty }
}

/// The flags an event should carry: its own plus the pedal's held ones. Never
/// removes a flag, so real modifiers on the keyboard always survive.
func apply(_ heldFlags: CGEventFlags, to flags: CGEventFlags) -> CGEventFlags {
  flags.union(heldFlags)
}

/// macOS switches an event tap off when a callback is slow or during secure
/// input; the tap must then be switched back on.
func shouldReenable(_ type: CGEventType) -> Bool {
  type == .tapDisabledByTimeout || type == .tapDisabledByUserInput
}
