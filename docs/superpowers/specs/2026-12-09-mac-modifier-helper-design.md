# FootPedal Helper for macOS: pedal modifiers with the Mac's own keyboard

Status: draft for approval, 2026-12-09

## Why

A pedal set to Shift, Control, Option or Command is meant to be held while
the person types with the other hand. On macOS this does not work with a
second keyboard (e.g. the MacBook's built-in one): macOS keeps modifier state
per keyboard, so a letter typed on the built-in keyboard carries only that
keyboard's modifiers. Measured on 2026-12-09 (docs/TEST_PLAN.md results log):
the Mac kept the pedal's Shift down for 2.2 s while nothing was typed, then
dropped it at the exact moment of the first built-in keypress; the pedal sent
no release. Combinations the pedal sends itself (e.g. Shift+A from the pedal)
work.

The pedal cannot fix this; only software on the Mac can. The person wants it
to **just work from login**, with nobody opening the app.

## Goals

**Amended 2026-12-14 (user request): both directions.** Shift, Control,
Option and Command held on *any* keyboard (the pedal, the built-in keyboard,
an external one) apply to keys and clicks from every other one: pedal Shift +
laptop letter, and laptop Shift or Command + a pedal key, both make the
combination. This is how Windows and Linux already behave.


- While a pedal holds Shift/Control/Option/Command, keys typed on any other
  keyboard on this Mac (and clicks from any mouse or trackpad) get that
  modifier, exactly as if the real key were held.
- Starts at login, runs with no window and no menu-bar icon, survives the
  configurator being closed or crashing.
- Works with the pedal over USB and over Bluetooth.
- Turned on and checked from the configurator with plain-language status
  and step-by-step help for the two macOS permissions.

## Non-goals

- Windows and Linux (they combine modifiers across keyboards; verify later
  under the W/L test rows, no helper planned).
- Any firmware or protocol change.
- Remapping keys, macros, or anything beyond adding held pedal modifiers.
- Sticky Keys–style latching.

## Anti-goals (a failure even if it "works")

- **A stuck modifier.** If the pedal is unplugged, Bluetooth drops, the pedal
  enters test mode, the helper is turned off or crashes, no modifier may stay
  applied. The helper never posts key events of its own; it only adds flags to
  events already passing through, so a dead helper cannot leave a key held.
- **Looking like a keylogger.** The helper never records, stores, logs or sends
  any keystroke. It reads only modifier keys (Shift, Control, Option, Command) of keyboards; other events are
  touched only to OR in flags and are passed on unread.
- **Making the pedal depend on the app.** Everything the pedal does today keeps
  working with the helper off or absent.
- Noticeable typing delay (the tap must add well under 1 ms per event).

## Approaches considered

- **A. Whole configurator runs in the background** (menu-bar icon, hide on
  close, helper inside the Tauri process). One app and one permission entry,
  but keeps the web view in memory all day (~50–100 MB) and a UI crash takes
  the helper with it.
- **B. Separate small login helper inside FootPedal.app — chosen.** Few MB,
  independent of the configurator, restartable by macOS. Costs more build work,
  and the permissions are granted to "FootPedal Helper", which the app must
  explain.
- C. Ask the pedal over the settings connection whether a modifier is held —
  dropped: adds latency and would block the configurator from the port.

## Design

### The helper

- A Swift command-line-built app bundle, `FootPedal Helper.app`
  (bundle id `org.footpedal.helper`, `LSUIElement` = true: no Dock icon, no
  menu bar), shipped at
  `FootPedal.app/Contents/Library/LoginItems/FootPedal Helper.app`.
  Built with `swiftc` like `tools/ble_config_client.swift`; no Xcode project.
- **Seeing the pedal:** IOHIDManager matching keyboard devices whose
  `Product` is `FootPedal` and that are either USB VID 0x2886 / PID 0x8044 or
  transport `Bluetooth Low Energy` (macOS reports VID/PID 0 for the BLE pedal).
  An input-value callback on usage page 0x07, usages 0xE0–0xE7, keeps a
  per-device bitmask of held modifiers. The effective mask is the OR over all
  connected pedal devices. Device removal clears that device's bits.
  Requires **Input Monitoring** (`IOHIDRequestAccess(kIOHIDRequestTypeListenEvent)`).
  *Amended 2026-12-14:* the same watcher matches every keyboard (Generic
  Desktop / Keyboard) as well as the pedal, so the effective mask is the OR of
  held modifiers over all keyboards. Only usages 0xE0–0xE7 are delivered, so
  letters are never read. Because a missed release would now stick a modifier
  on every keyboard, the helper also (a) re-reads the current value of every
  held modifier every 2 s and drops any that are up, (b) clears everything
  when macOS Secure Input turns on or off (password fields) and when Input
  Monitoring is lost. macOS does not tell a running process that Input
  Monitoring was granted, so while it is missing the helper checks in a fresh
  child process every 2 s and restarts itself (exec) once it is granted.
- **Applying it:** a CGEventTap (session level, head insert, active) on
  keyDown, keyUp, flagsChanged and mouse down/up/drag events. If the effective
  mask is non-empty, OR the matching `CGEventFlags` (Shift, Control,
  Alternate, Command) into the event; otherwise pass it untouched. Left/right
  variants map to the same flag. Requires **Accessibility**
  (`AXIsProcessTrustedWithOptions`).
  If macOS disables the tap (timeout or user input), re-enable it at once.
- **Test mode needs nothing special:** in test mode the pedal sends no HID
  reports, so the helper sees no modifiers.
- **Login:** the helper registers itself with `SMAppService.mainApp`
  (macOS 13+), so macOS starts it at login and lists it under
  System Settings → General → Login Items as "FootPedal Helper".
  First build step is a quick check that `SMAppService.mainApp` accepts a
  helper nested in another app's bundle. If it refuses, fall back to a
  LaunchAgent plist in `FootPedal.app/Contents/Library/LaunchAgents`
  registered with `SMAppService.agent(plistName:)`; the `--enable` /
  `--disable` interface stays the same either way.
- **Interface for the configurator** (no IPC daemon; the app runs the helper's
  executable with an argument and reads one line of JSON):
  - `--enable`: register as login item and start now.
  - `--disable`: unregister and stop the running instance.
  - `--status`: `{"enabled":bool,"running":bool,"inputMonitoring":bool,
    "accessibility":bool,"pedalSeen":bool}`.
  - `--request-permissions`: trigger the two macOS prompts.
  Without arguments it runs as the background helper (what login starts).
  A single running instance is enforced (lock file in the user's
  Application Support folder).
- **Safety on exit:** on SIGTERM/disable the tap is removed first; since
  flags are only ever added to passing events, nothing remains held.

### The configurator (macOS only)

- A new section, "Use pedal keys with this Mac's keyboard", visible only on
  macOS, with a switch and a status line in plain words, e.g.
  "On. Holding a pedal set to Shift now works with any keyboard." or
  "Needs permission: Accessibility. Open System Settings → Privacy & Security
  → Accessibility and turn on FootPedal Helper." Buttons open the exact
  System Settings pane (`x-apple.systempreferences:` URLs).
- The section explains in one sentence why it is needed and that the helper
  never records what you type.
- Status refreshes when the window gains focus, plus every few seconds while
  the section is visible.
- Default: off. The person turns it on once; it then starts at every login.
- Rust side: Tauri commands `helper_status`, `helper_set_enabled`,
  `helper_request_permissions` that run the bundled helper executable.
  Accessible like the rest of the app (labels, live region for status
  changes, keyboard reachable).

### Build and packaging

- `tools/build_mac_helper.sh <out-dir>` builds and ad-hoc signs the helper.
- The Tauri bundle copies it into `Contents/Library/LoginItems` (via
  `bundle.macOS.files`), and the whole app is signed after.
- Dev caveat to document: with ad-hoc signing, macOS may forget the two
  permissions after each rebuild; re-grant them when testing.
- `tools/run_tests.sh` builds the helper and runs its unit tests on macOS.

### Testing

- Unit tests (pure Swift, no devices): modifier-byte → CGEventFlags mapping,
  per-device mask OR and removal, "no pedal → event untouched".
- New manual rows in docs/TEST_PLAN.md (M = Mac helper), recorded with the
  existing `watch.py`-style recorder where useful:
  - M1 hold pedal Shift, type on built-in keyboard → capitals; release →
    lowercase straight away.
  - M2 the same over Bluetooth only (USB unplugged).
  - M3 unplug / turn off the pedal while held → no modifier stays.
  - M4 test mode ticked → no modifiers added.
  - M5 quit the configurator → still works; log out and in → still works.
  - M6 turn the switch off → helper stops, login item gone.
  - M7 missing permission → the app says which one and how to fix it.
  - M8 pedal Ctrl/Option/Command with built-in keys and with trackpad clicks.
  - M9 no noticeable typing delay.

## Calls made in writing this (check these)

- Off until turned on once in the app (both macOS permissions need the
  person anyway); after that it starts at every login by itself.
- Clicks also get the pedal's modifiers (Shift-click, Command-click), not only
  typed keys.
- Minimum macOS 13 (needed for `SMAppService`).

## Left to the builder

- Exact Swift structure, lock-file name, refresh interval.
- Exact wording of the UI text (plain language, matching the app's tone).
- Whether `--status` also reports the pedal's connection type.
