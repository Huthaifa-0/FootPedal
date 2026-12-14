// Reads the modifier keys (Shift, Control, Option, Command) of the FootPedal
// and of every other keyboard with IOHIDManager. Only usages 0xE0–0xE7 on the
// keyboard page are delivered, so letters and other keys never reach this
// code. Needs Input Monitoring.

import CoreGraphics
import Foundation
import IOKit.hid

/// Matching dictionaries for the pedal: product "FootPedal", and either the
/// USB vendor/product ids or Bluetooth LE (macOS reports VID/PID 0 there).
func pedalMatching() -> [[String: Any]] {
  [
    [kIOHIDProductKey: "FootPedal", kIOHIDVendorIDKey: 0x2886, kIOHIDProductIDKey: 0x8044],
    [kIOHIDProductKey: "FootPedal", kIOHIDTransportKey: "Bluetooth Low Energy"],
  ]
}

/// The pedal plus every keyboard (Generic Desktop / Keyboard).
func keyboardMatching() -> [[String: Any]] {
  pedalMatching() + [
    [kIOHIDDeviceUsagePageKey: kHIDPage_GenericDesktop, kIOHIDDeviceUsageKey: kHIDUsage_GD_Keyboard]
  ]
}

/// True when a pedal is connected right now (one-shot scan; reads no input,
/// needs no permission).
func pedalPresent() -> Bool {
  let m = IOHIDManagerCreate(kCFAllocatorDefault, IOOptionBits(kIOHIDOptionsTypeNone))
  IOHIDManagerSetDeviceMatchingMultiple(m, pedalMatching() as CFArray)
  let devices = IOHIDManagerCopyDevices(m) as? Set<IOHIDDevice>
  return !(devices?.isEmpty ?? true)
}

func registryID(_ device: IOHIDDevice) -> Int {
  var id: UInt64 = 0
  IORegistryEntryGetRegistryEntryID(IOHIDDeviceGetService(device), &id)
  return Int(truncatingIfNeeded: id)
}

final class PedalWatcher {
  private let manager = IOHIDManagerCreate(kCFAllocatorDefault, IOOptionBits(kIOHIDOptionsTypeNone))
  private let onChange: (CGEventFlags) -> Void
  private var state = PedalModifierState()
  private var devices: [Int: IOHIDDevice] = [:]
  private var elements: [Int: [UInt32: IOHIDElement]] = [:]  // for re-reading held keys
  private(set) var started = false

  init(onChange: @escaping (CGEventFlags) -> Void) {
    self.onChange = onChange
  }

  /// Starts watching on the current run loop. Returns false when Input
  /// Monitoring is not granted.
  func start() -> Bool {
    if started { return true }
    IOHIDManagerSetDeviceMatchingMultiple(manager, keyboardMatching() as CFArray)
    IOHIDManagerSetInputValueMatching(manager, [
      kIOHIDElementUsagePageKey: kHIDPage_KeyboardOrKeypad,
      kIOHIDElementUsageMinKey: 0xE0,
      kIOHIDElementUsageMaxKey: 0xE7,
    ] as CFDictionary)
    let ctx = Unmanaged.passUnretained(self).toOpaque()
    IOHIDManagerRegisterDeviceMatchingCallback(manager, { ctx, _, _, device in
      Unmanaged<PedalWatcher>.fromOpaque(ctx!).takeUnretainedValue().added(device)
    }, ctx)
    IOHIDManagerRegisterDeviceRemovalCallback(manager, { ctx, _, _, device in
      Unmanaged<PedalWatcher>.fromOpaque(ctx!).takeUnretainedValue().removed(device)
    }, ctx)
    IOHIDManagerRegisterInputValueCallback(manager, { ctx, _, _, value in
      Unmanaged<PedalWatcher>.fromOpaque(ctx!).takeUnretainedValue().input(value)
    }, ctx)
    IOHIDManagerScheduleWithRunLoop(manager, CFRunLoopGetCurrent(), CFRunLoopMode.defaultMode.rawValue)
    guard IOHIDManagerOpen(manager, IOOptionBits(kIOHIDOptionsTypeNone)) == kIOReturnSuccess else {
      IOHIDManagerUnscheduleFromRunLoop(manager, CFRunLoopGetCurrent(), CFRunLoopMode.defaultMode.rawValue)
      return false
    }
    started = true
    return true
  }

  /// Drops every held key (Input Monitoring lost, Secure Input changed: a
  /// release may be missed, so nothing may stay held).
  func releaseAll() {
    state.clear()
    onChange(state.flags)
  }

  /// Re-reads every held key from its device and drops those that are up
  /// (a release that was missed). Keys that cannot be read are kept.
  func revalidate() {
    guard state.heldCount > 0 else { return }
    let before = state.flags
    state.reconcile { [self] dev, usage in
      guard let device = devices[dev], let element = elements[dev]?[usage] else { return nil }
      var value = Unmanaged<IOHIDValue>?.none
      let r = withUnsafeMutablePointer(to: &value) { p in
        p.withMemoryRebound(to: Unmanaged<IOHIDValue>.self, capacity: 1) {
          IOHIDDeviceGetValue(device, element, $0)
        }
      }
      guard r == kIOReturnSuccess, let v = value else { return nil }
      return IOHIDValueGetIntegerValue(v.takeUnretainedValue()) != 0
    }
    if state.flags != before { onChange(state.flags) }
  }

  private func added(_ device: IOHIDDevice) {
    devices[registryID(device)] = device
  }

  private func removed(_ device: IOHIDDevice) {
    let id = registryID(device)
    devices[id] = nil
    elements[id] = nil
    state.removeDevice(id)
    onChange(state.flags)
  }

  private func input(_ value: IOHIDValue) {
    let element = IOHIDValueGetElement(value)
    guard IOHIDElementGetUsagePage(element) == UInt32(kHIDPage_KeyboardOrKeypad) else { return }
    let usage = IOHIDElementGetUsage(element)
    guard (0xE0...0xE7).contains(usage) else { return }
    let id = registryID(IOHIDElementGetDevice(element))
    elements[id, default: [:]][usage] = element
    state.set(device: id, usage: usage, pressed: IOHIDValueGetIntegerValue(value) != 0)
    onChange(state.flags)
  }
}
