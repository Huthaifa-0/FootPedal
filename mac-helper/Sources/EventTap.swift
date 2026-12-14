// Adds the pedal's held modifiers to key and mouse events from every other
// keyboard and mouse. It only ORs flags into events already passing through:
// it never posts events of its own and never reads or keeps what is typed.
// Needs Accessibility.

import CoreGraphics

final class ModifierTap {
  private let held: () -> CGEventFlags
  private var tap: CFMachPort?
  private var source: CFRunLoopSource?

  init(held: @escaping () -> CGEventFlags) {
    self.held = held
  }

  private static let mask: CGEventMask = {
    let types: [CGEventType] = [
      .keyDown, .keyUp, .flagsChanged,
      .leftMouseDown, .leftMouseUp, .leftMouseDragged,
      .rightMouseDown, .rightMouseUp, .rightMouseDragged,
      .otherMouseDown, .otherMouseUp, .otherMouseDragged,
    ]
    return types.reduce(CGEventMask(0)) { $0 | (CGEventMask(1) << $1.rawValue) }
  }()

  /// Installs the tap on the current run loop. Returns false when
  /// Accessibility is not granted (safe to call again later).
  func start() -> Bool {
    if tap != nil { return true }
    let ctx = Unmanaged.passUnretained(self).toOpaque()
    guard let port = CGEvent.tapCreate(
      tap: .cgSessionEventTap, place: .headInsertEventTap, options: .defaultTap,
      eventsOfInterest: ModifierTap.mask,
      callback: { _, type, event, ctx in
        Unmanaged<ModifierTap>.fromOpaque(ctx!).takeUnretainedValue().handle(type, event)
      },
      userInfo: ctx)
    else { return false }
    tap = port
    source = CFMachPortCreateRunLoopSource(kCFAllocatorDefault, port, 0)
    CFRunLoopAddSource(CFRunLoopGetCurrent(), source, .commonModes)
    CGEvent.tapEnable(tap: port, enable: true)
    return true
  }

  func stop() {
    guard let port = tap else { return }
    CGEvent.tapEnable(tap: port, enable: false)
    if let s = source { CFRunLoopRemoveSource(CFRunLoopGetCurrent(), s, .commonModes) }
    CFMachPortInvalidate(port)
    tap = nil
    source = nil
  }

  private func handle(_ type: CGEventType, _ event: CGEvent) -> Unmanaged<CGEvent>? {
    if shouldReenable(type) {
      if let port = tap { CGEvent.tapEnable(tap: port, enable: true) }
      return Unmanaged.passUnretained(event)
    }
    let h = held()
    if !h.isEmpty { event.flags = apply(h, to: event.flags) }
    return Unmanaged.passUnretained(event)
  }
}
