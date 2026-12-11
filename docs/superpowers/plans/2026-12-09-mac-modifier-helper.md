# FootPedal Helper (macOS) Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** A small login helper that adds the pedal's held Shift/Control/Option/Command to keys and clicks from every other keyboard and mouse on a Mac, switched on from the configurator.

**Architecture:** A Swift app bundle `FootPedal Helper.app` (no UI) reads the pedal's modifier keys with IOHIDManager and ORs them into passing events with a CGEventTap. It registers itself as a login item and has a tiny argument interface (`--enable`, `--disable`, `--status`, `--request-permissions`). The Tauri configurator ships it inside its bundle and drives it through that interface.

**Tech Stack:** Swift 6 (`swiftc`, no Xcode project), IOKit HID, CoreGraphics event taps, ServiceManagement; Rust/Tauri 2; TypeScript UI.

**Spec:** `docs/superpowers/specs/2026-12-09-mac-modifier-helper-design.md`

## Global Constraints

- Bundle id `org.footpedal.helper`; name `FootPedal Helper`; executable `FootPedalHelper`; `LSUIElement` true; `LSMinimumSystemVersion` 13.0.
- Shipped at `FootPedal.app/Contents/Library/LoginItems/FootPedal Helper.app`.
- Pedal match: `Product` == `FootPedal` AND (VID 0x2886 & PID 0x8044, OR `Transport` == `Bluetooth Low Energy`).
- Modifier usages page 0x07, 0xE0–0xE7 → flags: Ctrl 0xE0/0xE4 → `.maskControl`, Shift 0xE1/0xE5 → `.maskShift`, Alt 0xE2/0xE6 → `.maskAlternate`, GUI 0xE3/0xE7 → `.maskCommand`.
- The helper never posts events of its own, never logs, stores or sends keystrokes. It only ORs flags into events passing through.
- Default off. The configurator section shows on macOS only.
- Status JSON keys exactly: `enabled`, `running`, `inputMonitoring`, `accessibility`, `pedalSeen`.
- Plain-language UI text, accessible like the rest of the app (labels, `role="status"` live region, keyboard reachable).
- **No commits unless the user asks** (standing project rule; overrides the usual commit steps).

## Review Focus

1. **Pedal disappears while held** (USB unplugged, Bluetooth drops): no modifier may stay. Test: `removeDevice` clears that device's bits (Task 1).
2. **Pedal on USB and Bluetooth at once** (the usual setup here): one device releasing must not clear the other's held keys, and the mask is their OR. Test: two devices (Task 1).
3. **Real Shift held on the keyboard, no pedal**: events pass unchanged, so real modifiers are never removed. Test: `apply` with empty mask returns flags unchanged (Task 1).
4. **macOS disables the tap** (slow callback or secure input): it must be re-enabled, not silently dead. Test: `shouldReenable` for both disable event types (Task 1).
5. **Helper missing or its output unreadable** (dev build, broken bundle): the app says "not available on this copy" and does not crash. Test: Rust parse/locate tests (Task 4).

---

### Task 1: Modifier logic core (pure, tested)

**Files:**
- Create: `mac-helper/Sources/ModifierCore.swift`
- Create: `mac-helper/Tests/ModifierCoreTests.swift` (plain `main`-style runner using `precondition`-free checks that print PASS/FAIL and exit 1 on failure; XCTest is not available without Xcode)
- Create: `tools/build_mac_helper.sh` (with `--test` mode now; bundle mode in Task 2)

**Interfaces:**
- Produces:
  - `func flagsForModifierUsage(_ usage: UInt32) -> CGEventFlags` (empty for anything outside 0xE0–0xE7)
  - `struct PedalModifierState { mutating func set(device: Int, usage: UInt32, pressed: Bool); mutating func removeDevice(_ device: Int); var flags: CGEventFlags { get }; var anyDevice: Bool { get } }` (device key = IOHIDDevice registry id as `Int`)
  - `func apply(_ held: CGEventFlags, to flags: CGEventFlags) -> CGEventFlags` (OR)
  - `func shouldReenable(_ type: CGEventType) -> Bool` (true for `.tapDisabledByTimeout`, `.tapDisabledByUserInput`)

- [ ] **Step 1: Write tests** `ModifierCoreTests.swift`:
  - `flagsForModifierUsage(0xE1) == .maskShift`, `0xE5 == .maskShift`, `0xE0/0xE4 == .maskControl`, `0xE2/0xE6 == .maskAlternate`, `0xE3/0xE7 == .maskCommand`, `0x04 == []`.
  - set(1, 0xE1, true) → flags == .maskShift; set(1, 0xE1, false) → [].
  - Left and right Shift on one device: release left only → still .maskShift.
  - Two devices: device 1 Shift, device 2 Control → both; device 2 releases → .maskShift (Review Focus 2).
  - removeDevice(1) while Shift held → [] and `anyDevice` false (Review Focus 1).
  - `apply([], to: .maskShift) == .maskShift` (Review Focus 3); `apply(.maskShift, to: .maskCommand) == [.maskShift, .maskCommand]`.
  - `shouldReenable(.tapDisabledByTimeout)` and `(.tapDisabledByUserInput)` true; `(.keyDown)` false (Review Focus 4).
- [ ] **Step 2:** `tools/build_mac_helper.sh --test` compiles `Sources/ModifierCore.swift` + `Tests/*.swift` with `swiftc` and runs them. Expected now: compile error (core missing).
- [ ] **Step 3:** Implement `ModifierCore.swift` (per-device dictionary of usage sets; `flags` = OR of mapped usages).
- [ ] **Step 4:** Run `tools/build_mac_helper.sh --test`. Expected: all PASS, exit 0.

### Task 2: Helper app — pedal watcher, event tap, bundle

**Files:**
- Create: `mac-helper/Sources/PedalWatcher.swift`, `mac-helper/Sources/EventTap.swift`, `mac-helper/Sources/main.swift`, `mac-helper/Info.plist`
- Modify: `tools/build_mac_helper.sh` (bundle mode: `tools/build_mac_helper.sh <out-dir>` → `<out-dir>/FootPedal Helper.app`, ad-hoc signed with identifier `org.footpedal.helper`)

**Interfaces:**
- Consumes: Task 1 core.
- Produces: `final class PedalWatcher { init(onChange: @escaping (CGEventFlags) -> Void); func start() -> Bool; var pedalSeen: Bool }` (start returns false when Input Monitoring is denied); `final class ModifierTap { init(held: @escaping () -> CGEventFlags); func start() -> Bool; func stop() }`.
- Event mask: keyDown, keyUp, flagsChanged, left/right/other mouse down/up/dragged. Tap: `.cgSessionEventTap`, `.headInsertEventTap`, `.defaultTap`.
- With no arguments `main.swift` runs the helper: single instance via `flock` on `~/Library/Application Support/FootPedal/helper.lock` (second copy exits 0), starts watcher then tap, runs the run loop; SIGTERM/SIGINT → `tap.stop()` then exit.

- [ ] **Step 1:** Implement the three files; in the tap callback, `shouldReenable(type)` → `CGEvent.tapEnable(tap:enable:true)` and pass the event on; on device removal call `removeDevice`; read values only for page 0x07 usages 0xE0–0xE7 (match elements so other keys never reach the callback).
- [ ] **Step 2:** `tools/build_mac_helper.sh build/mac-helper` then `codesign -dv "build/mac-helper/FootPedal Helper.app"`. Expected: identifier `org.footpedal.helper`, Info.plist has `LSUIElement`.
- [ ] **Step 3 (hardware, manual):** run `"build/mac-helper/FootPedal Helper.app/Contents/MacOS/FootPedalHelper"` from Terminal, grant Input Monitoring and Accessibility when asked, hold pedal 1 and type on the built-in keyboard in TextEdit. Expected: capitals; release → lowercase at once. Unplug USB while holding → no stuck Shift. Ctrl-C the helper → typing normal.

### Task 3: Login item and argument interface

**Files:**
- Create: `mac-helper/Sources/Control.swift`
- Modify: `mac-helper/Sources/main.swift` (argument dispatch)

**Interfaces:**
- Produces the CLI used by Task 4, each printing exactly one JSON line and exiting 0 (non-zero only on internal error, with `{"error": "<plain text>"}`):
  - `--status` → `{"enabled":B,"running":B,"inputMonitoring":B,"accessibility":B,"pedalSeen":B}`. `enabled` = `SMAppService.mainApp.status == .enabled`; `running` = lock file held by another process; `inputMonitoring` = `IOHIDCheckAccess(kIOHIDRequestTypeListenEvent) == kIOHIDAccessTypeGranted`; `accessibility` = `AXIsProcessTrusted()`; `pedalSeen` = a matching device is present now (one-shot IOHIDManager scan, no value reads).
  - `--enable` → register, then launch the bundle (`open -g`) if not running; prints status.
  - `--disable` → unregister, SIGTERM the running instance (pid stored in the lock file); prints status.
  - `--request-permissions` → `IOHIDRequestAccess(kIOHIDRequestTypeListenEvent)` and `AXIsProcessTrustedWithOptions(prompt: true)`; prints status.

- [ ] **Step 1 (first, per spec):** check that `SMAppService.mainApp.register()` works for the helper nested in `FootPedal.app/Contents/Library/LoginItems` (build the app bundle from Task 5 first, or copy the helper into the existing built `FootPedal.app` by hand). Expected: `--status` shows `"enabled":true` and System Settings → Login Items lists FootPedal Helper. **If it refuses**, switch to a LaunchAgent plist `org.footpedal.helper.plist` in `FootPedal.app/Contents/Library/LaunchAgents` (`BundleProgram` = `Contents/Library/LoginItems/FootPedal Helper.app/Contents/MacOS/FootPedalHelper`, `KeepAlive` false, `RunAtLoad` true) registered with `SMAppService.agent(plistName:)`. Same CLI either way; record which in `docs/ARCHITECTURE.md`.
- [ ] **Step 2:** Implement `Control.swift` and the dispatch.
- [ ] **Step 3:** Run `--status`, `--enable`, `--status`, `--disable`, `--status` on the bundled helper. Expected: enabled/running flip true then false; `pgrep FootPedalHelper` empty after disable.
- [ ] **Step 4:** Log out and in after `--enable`. Expected: `pgrep FootPedalHelper` finds it; pedal Shift works without opening the configurator.

### Task 4: Configurator backend

**Files:**
- Create: `app/src-tauri/src/helper.rs`
- Modify: `app/src-tauri/src/main.rs` (mod + three commands in `generate_handler!`)

**Interfaces:**
- Produces Tauri commands (macOS; on other platforms they return `HelperStatus { available: false, .. }` / error "Only needed on a Mac"):
  - `helper_status() -> Result<HelperStatus, String>`
  - `helper_set_enabled(on: bool) -> Result<HelperStatus, String>`
  - `helper_request_permissions() -> Result<HelperStatus, String>`
  - `helper_open_settings(pane: String) -> Result<(), String>`: `pane` must be `"input-monitoring"` or `"accessibility"` (anything else → error); runs `/usr/bin/open` with the matching `x-apple.systempreferences:` URL from Task 5. Test: unknown pane is rejected.
- `#[derive(Serialize, Deserialize)] #[serde(rename_all = "camelCase")] struct HelperStatus { #[serde(default)] available: bool, enabled: bool, running: bool, input_monitoring: bool, accessibility: bool, pedal_seen: bool }`
- `fn helper_executable(current_exe: &Path) -> PathBuf` → `<exe dir>/../Library/LoginItems/FootPedal Helper.app/Contents/MacOS/FootPedalHelper`.
- `fn parse_status(line: &str) -> Result<HelperStatus, String>` (sets `available: true`; an `{"error": …}` line becomes `Err(that text)`; anything else → `Err("The helper gave an answer this app does not understand.")`).
- Missing executable → `Ok(HelperStatus { available: false, ..Default })`. Run with `std::process::Command`, off the UI thread like the other commands (`run(...)`).

- [ ] **Step 1: Write tests** in `helper.rs`: `parse_status` of the exact Task 3 status line → fields true/false as given and `available` true; error line → `Err("<text>")`; `"garbage"` → the not-understood error (Review Focus 5); `helper_executable(Path::new("/A/FootPedal.app/Contents/MacOS/FootPedal"))` == `/A/FootPedal.app/Contents/Library/LoginItems/FootPedal Helper.app/Contents/MacOS/FootPedalHelper`.
- [ ] **Step 2:** `cd app/src-tauri && cargo test --quiet` → fails (not defined).
- [ ] **Step 3:** Implement `helper.rs` and register the commands.
- [ ] **Step 4:** `cargo test --quiet` → all pass, including the existing two.

### Task 5: Configurator UI, packaging, tests and docs

**Files:**
- Modify: `app/ui/index.html` (new block in the Settings dialog, before "How this app looks")
- Modify: `app/ts/main.ts` (render + handlers; refresh on `openSettings`, on window `focus`, and every 3 s while the dialog is open)
- Modify: `app/ui/styles.css` only if the existing `.facts`, `.hint`, `.check`, `.pill` styles are not enough
- Modify: `app/src-tauri/tauri.conf.json`: `bundle.macOS.minimumSystemVersion` `"13.0"`; `bundle.macOS.files` `{"Library/LoginItems/FootPedal Helper.app": "../../build/mac-helper/FootPedal Helper.app"}`; `build.beforeBuildCommand` also runs `../tools/build_mac_helper.sh ../build/mac-helper` on macOS
- Modify: `tools/run_tests.sh` (step "Swift: Mac helper logic" → `tools/build_mac_helper.sh --test`, only when `uname` is Darwin)
- Modify: `docs/TEST_PLAN.md` (rows M1–M9 from the spec, verbatim intent), `docs/ARCHITECTURE.md` (helper section, which login mechanism Task 3 chose, dev caveat: ad-hoc signing may forget permissions after a rebuild)

**Interfaces:**
- Consumes: Task 4 commands and `HelperStatus`.
- UI block (shown only when `navigator.platform` starts with "Mac" and `available` is true; if not available on a Mac, show the one-line "not available in this copy of the app" hint):
  - Heading "Use pedal keys with this Mac's keyboard".
  - Hint: "A Mac applies Shift, Control, Option and Command only to keys on the same keyboard. Turn this on so holding a pedal works with any keyboard. It never records what you type."
  - Checkbox `#helper-enabled` labelled "Turn on (starts by itself when you log in)".
  - Status `<p id="helper-status" role="status">` with exactly one of: "Off." / "On. Holding a pedal set to Shift, Control, Option or Command now works with any keyboard." / "Needs permission: Input Monitoring." / "Needs permission: Accessibility." / "Needs permission: Input Monitoring and Accessibility." / "Turned on but not running. Turn it off and on again." (+ " No FootPedal found right now." appended when on, permitted and `pedalSeen` false).
  - Buttons (shown only for missing permissions): "Ask for permission" → `helper_request_permissions`; "Open Input Monitoring settings" → `x-apple.systempreferences:com.apple.preference.security?Privacy_ListenEvent`; "Open Accessibility settings" → `x-apple.systempreferences:com.apple.preference.security?Privacy_Accessibility` (via `helper_open_settings` from Task 4; no new dependency).

- [ ] **Step 1:** Implement the UI block and handlers; `npm run --silent build:ui` passes.
- [ ] **Step 2:** `tools/run_tests.sh --firmware --sanitize` → "All checks passed."
- [ ] **Step 3:** `cd app && npx tauri build`; check `FootPedal.app/Contents/Library/LoginItems/FootPedal Helper.app` exists and `codesign --verify --deep` passes.
- [ ] **Step 4 (hardware, with the user):** run M1–M9 from docs/TEST_PLAN.md and log results in its Results log.
