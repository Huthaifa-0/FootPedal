// Unit tests for ModifierCore.swift (the test runner's main.swift). XCTest needs Xcode, so this is a plain
// runner: each check prints PASS or FAIL and the program exits 1 on any FAIL.
// Run with tools/build_mac_helper.sh --test.

import CoreGraphics
import Foundation

var failures = 0

func check(_ ok: Bool, _ name: String) {
  print(ok ? "PASS" : "FAIL", name)
  if !ok { failures += 1 }
}

// Modifier usage → flag mapping (left and right map to the same flag)
check(flagsForModifierUsage(0xE1) == .maskShift, "0xE1 left Shift")
check(flagsForModifierUsage(0xE5) == .maskShift, "0xE5 right Shift")
check(flagsForModifierUsage(0xE0) == .maskControl, "0xE0 left Control")
check(flagsForModifierUsage(0xE4) == .maskControl, "0xE4 right Control")
check(flagsForModifierUsage(0xE2) == .maskAlternate, "0xE2 left Option")
check(flagsForModifierUsage(0xE6) == .maskAlternate, "0xE6 right Option")
check(flagsForModifierUsage(0xE3) == .maskCommand, "0xE3 left Command")
check(flagsForModifierUsage(0xE7) == .maskCommand, "0xE7 right Command")
check(flagsForModifierUsage(0x04) == [], "0x04 (letter A) is not a modifier")
check(flagsForModifierUsage(0xE8) == [], "0xE8 is not a modifier")

// Press and release on one device
do {
  var s = PedalModifierState()
  check(s.flags == [] && !s.anyDevice, "new state is empty")
  s.set(device: 1, usage: 0xE1, pressed: true)
  check(s.flags == .maskShift, "Shift pressed")
  s.set(device: 1, usage: 0xE1, pressed: false)
  check(s.flags == [], "Shift released")
}

// Left and right Shift on one device: releasing left keeps Shift
do {
  var s = PedalModifierState()
  s.set(device: 1, usage: 0xE1, pressed: true)
  s.set(device: 1, usage: 0xE5, pressed: true)
  s.set(device: 1, usage: 0xE1, pressed: false)
  check(s.flags == .maskShift, "right Shift still held after left released")
}

// Non-modifier usages are ignored
do {
  var s = PedalModifierState()
  s.set(device: 1, usage: 0x04, pressed: true)
  check(s.flags == [], "letter key adds no flag")
}

// Two devices (pedal on USB and Bluetooth at once) — Review Focus 2
do {
  var s = PedalModifierState()
  s.set(device: 1, usage: 0xE1, pressed: true)
  s.set(device: 2, usage: 0xE0, pressed: true)
  check(s.flags == [.maskShift, .maskControl], "two devices OR together")
  s.set(device: 2, usage: 0xE0, pressed: false)
  check(s.flags == .maskShift, "device 2 release keeps device 1 Shift")
}

// Device removed while held — Review Focus 1
do {
  var s = PedalModifierState()
  s.set(device: 1, usage: 0xE1, pressed: true)
  s.removeDevice(1)
  check(s.flags == [] && !s.anyDevice, "removed device leaves nothing held")
}

// Input Monitoring lost while held (no release will ever arrive): clear all
do {
  var s = PedalModifierState()
  s.set(device: 1, usage: 0xE1, pressed: true)
  s.set(device: 2, usage: 0xE0, pressed: true)
  s.clear()
  check(s.flags == [] && !s.anyDevice, "clear() drops every held key")
}

// Laptop keyboard Shift + pedal key: any keyboard's modifiers count
do {
  var s = PedalModifierState()
  s.set(device: 7, usage: 0xE1, pressed: true)  // built-in keyboard Shift
  check(s.flags == .maskShift, "built-in keyboard Shift applies to all")
}

// reconcile: drop held keys that are up now, keep unreadable ones
do {
  var s = PedalModifierState()
  s.set(device: 1, usage: 0xE1, pressed: true)
  s.set(device: 1, usage: 0xE3, pressed: true)
  s.set(device: 2, usage: 0xE0, pressed: true)
  s.reconcile { device, usage in
    if device == 1 && usage == 0xE1 { return false }  // released, missed
    if device == 2 { return nil }                      // can't read: keep
    return true
  }
  check(s.flags == [.maskCommand, .maskControl], "reconcile drops missed releases only")
  check(s.heldCount == 2, "two keys still held")
}

// apply: empty mask leaves events alone — Review Focus 3
check(apply([], to: .maskShift) == .maskShift, "no pedal → real Shift kept")
check(apply(.maskShift, to: .maskCommand) == [.maskShift, .maskCommand], "pedal Shift added to Command")
check(apply([], to: []) == [], "no pedal, no flags → unchanged")

// Tap re-enable — Review Focus 4
check(shouldReenable(.tapDisabledByTimeout), "re-enable after timeout")
check(shouldReenable(.tapDisabledByUserInput), "re-enable after user input")
check(!shouldReenable(.keyDown), "keyDown is not a disable event")

if failures > 0 {
  print("\(failures) FAILED")
  exit(1)
}
print("All Mac helper logic tests passed.")
