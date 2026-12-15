# Test plan

There are two kinds of check: automated ones that need no hardware, and checks
on the hardware. Record each hardware run in the results log at the bottom:
date, firmware revision, operating system and version, and result.

## 1. Automated (no hardware)

```bash
tools/run_tests.sh --firmware --sanitize
```

| Suite | Covers |
|---|---|
| `tests/firmware/test_debouncer` | Debounce, bounce, glitches, timer wrap, pedals held at power-up ignored until released |
| `test_mapping` | Action model, ownership of shared keys, scroll, config validation |
| `test_output` | State-based reports, retries, pacing, transport switch, wake requests |
| `test_connection` | USB priority, BLE fallback, settle time, flapping, end-to-end switching |
| `test_storage` | Record format, two-slot save, torn writes, corruption, wraparound |
| `test_protocol` | COBS, CRC, frames, every command and error, staging rules, retry cache, serial channel, cross-channel lock |
| `test_pairing` | Pairing window, trust rule in both event orders, rejection outside the window |
| `test_gatt_peers` | Which bonded computers need a Service Changed indication |
| Rust `footpedal-core` | Checksums, COBS, frames, record format, action specs, key catalogue |
| Rust configurator backend | Converting between UI pedals and actions; reading the Mac helper's answers, finding it in the app bundle, System Settings pages |
| Swift Mac helper logic (macOS only) | Modifier key → flag mapping, per-device held keys (USB and Bluetooth at once), device removed while held, real modifiers never removed, tap re-enable |
| TypeScript | Configurator UI type check (strict) |
| Firmware builds | Production and diagnostics compile with no warnings; production contains no self-test code |

## 2. Hardware: after any firmware change

Flash the diagnostics build first (`tools/build_firmware.sh --diagnostics
--upload <port>`), then run:

| # | Check | How | Expected |
|---|---|---|---|
| H1 | USB keyboard | `python3 tools/usb_selftest.py <port>` | 9/9 |
| H2 | Storage | `python3 tools/storage_selftest.py <port>` | 18/18 |
| H3 | Switching | `python3 tools/switching_selftest.py <port>` | 19/19 |
| H4 | Protocol over USB | `footpedal conformance` | 19/19 |
| H5 | Protocol over BLE | `tools/ble_config_selftest.py` | 9/9 + 4/4 |

### New checks for the m8 firmware (not yet run)

| # | Check | Expected |
|---|---|---|
| N0 | Pedal order (pins remapped to D2, D0, D1 on 2026-12-07): press each pedal in turn, with the app open | The app highlights the pedal with the same number. The diagnostics report's "Pedal wiring" line says pedal 1=D2 pedal 2=D0 pedal 3=D1 |
| N1 | Hold pedal 1 (D2 to GND) while plugging in USB, then release | No Shift on the computer at any point. The next press works normally |
| N2 | Hold pedals 1 and 3 while powering up | Banner: "Bluetooth pairing window: 120 s left". FootPedal appears in a second computer's Bluetooth list. It pairs and types. The window closes after that pairing |
| N3 | A second computer tries to pair with the window closed | Pairing fails, or connects then drops. No keystrokes reach it. No new bond stays stored (status shows it isn't connected) |
| N4 | The already-paired Mac reconnects with the window closed | Reconnects and types as before (switching self-test passes) |
| N5 | `footpedal pair`, then `footpedal status` | "Bluetooth pairing: open for … seconds" |
| N6 | The Mac paired under m7 firmware reconnects after flashing m8 | Receives Service Changed. Configuration over BLE works **without** re-pairing (H5 passes) |
| N7 | Mac asleep, USB connected, press pedal 1 | The Mac wakes (if macOS allows wake from this device). No wake on release, and no wake while idle |
| N9 | Configurator with no FootPedal connected | The three pedals still show, with the last settings read from a FootPedal (or the defaults Shift / Ctrl / Alt on a first run) and the caption says which ("last known settings" or "default settings"). Pedal rows, Undo, Reset and Save do nothing; plugging the FootPedal in loads its settings and enables them |
| N10 | Configurator over Bluetooth: no USB cable, FootPedal paired and on, open FootPedal.app | macOS asks once for Bluetooth permission. The header says "Connected by Bluetooth". Reading, saving and the live pedal states all work. A computer that isn't paired gets no settings access |
| N11 | Windows: install, then uninstall from Settings > Apps (app closed, then again with the app open) | No admin prompt either way. Afterwards: no FootPedal in Apps or the Start menu, the pedal still types, its settings unchanged. With the app open the uninstaller asks to close it first. (Install/uninstall without the app open is also checked on every GitHub build) |
| N8 | Production build (`tools/build_firmware.sh --upload <port>`) | `footpedal info` and `footpedal conformance` work. Typing in a serial monitor has no effect on the pedals |

## 3. Hardware: needs wired switches and/or a battery

| # | Check | Expected |
|---|---|---|
| W1 | Mouse left, right and middle over USB and BLE | Click and release at the pointer |
| W2 | Scroll up, down, left and right over USB and BLE | One step per press, no repeats while held |
| W3 | Back and forward buttons on macOS, Windows and Linux | Works on all three, or gets removed from the choices |
| W4 | Two and three pedals held, shared keys | Releasing one pedal never releases another pedal's key |
| W5 | Real USB unplug while held, with a battery | No stuck key. BLE takes over |
| W6 | USB charger only (no computer), with a battery | BLE stays active |
| W7 | 1000 press/release cycles per pedal | No missed or doubled events |

## 3b. Hardware: Bluetooth power switch (D3)

Flash the diagnostics build first; `?` prints the switch line.

| # | Check | Expected |
|---|---|---|
| P1 | `?` report, switch both ways | `Power switch (D3)` line matches the switch label (if reversed, change `kPowerSwitchOnLevel` in `src/power/power_hw.h`) |
| P2 | Battery only, switch off | Red LED blinks, Bluetooth disconnects on the computer, pedals do nothing |
| P3 | Switch back on | Green blink, wakes within ~1 s, the computer reconnects without pairing again, keys work |
| P4 | USB cable, switch off | Bluetooth off, pedals still type over USB; app Settings shows "Bluetooth: Off (switch)" |
| P5 | Switch off with USB, then unplug USB | Sleeps; plugging USB back in wakes it (Bluetooth stays off while the switch is off) |
| P6 | Hold a pedal (Shift) over Bluetooth, switch off | No stuck Shift on the computer |
| P7 | Leave it off overnight on battery | Battery about the same next day (rough check until battery reporting) |

## 3a. Hardware: Mac helper (macOS only)

Build with `tools/run_app.sh` (the helper is bundled inside FootPedal.app).
Turn it on in Settings → "Use pedal keys with this Mac's keyboard" and give
FootPedal Helper both permissions. After a rebuild, macOS may forget the
permissions (ad-hoc signing): turn them off and on again in System Settings.

| # | Check | Expected |
|---|---|---|
| M1 | Hold pedal Shift over USB, type on the built-in keyboard (TextEdit) | Capitals. Release → lowercase straight away |
| M2 | M1 over Bluetooth only (USB unplugged) | Same as M1 |
| M3 | Unplug USB / turn the pedal off while holding Shift | No modifier stays: built-in typing is lowercase at once |
| M4 | Firmware test mode on (`footpedal test-mode-check`; the app no longer has a switch for it), hold pedal Shift, type on the built-in keyboard | Lowercase: no modifier added |
| M5 | Quit the configurator; then log out and in | Pedal Shift still works with the built-in keyboard, with no window open |
| M6 | Untick the switch | Status "Off.", `pgrep FootPedalHelper` empty, FootPedal Helper gone from System Settings → General → Login Items |
| M7 | Turn off Accessibility (then Input Monitoring) for FootPedal Helper | Status names the missing permission; the buttons open the right System Settings page |
| M8 | Pedals set to Control, Option, Command with built-in keys and trackpad clicks | Control-click opens a menu, Command-click adds to a selection, Option types special characters |
| M9 | Type quickly on the built-in keyboard with the helper on | No noticeable delay |
| M10 | Pedal set to a letter (e.g. C): hold Shift, then Command, on the built-in keyboard and press the pedal | Capital C, then Command-C (copies). Release the keyboard key → the pedal types a plain c |
| M11 | Hold Shift on the built-in keyboard, click into a password field, release Shift there, click out | Typing is lowercase again within 2 s (Secure Input can hide the release) |
| M12 | Turn Input Monitoring off for FootPedal Helper, then on again, without touching the app | Status shows the missing permission, then "On." within a few seconds; the helper restarts itself |

## 4. Operating systems

Run sections 2 and 3, plus the accessibility plan, on each of the following:

| | macOS | Windows | Linux |
|---|---|---|---|
| USB keyboard/mouse | partly (keyboard) | — | — |
| BLE keyboard/mouse | partly (keyboard) | — | — |
| Configuration over USB | yes | — | — |
| Configuration over BLE | yes | — | — |
| Configurator app | not yet | — | — |
| Screen reader | VoiceOver: — | NVDA: — | Orca: — |

## Results log

| Date | Firmware | OS | Checks | Result |
|---|---|---|---|---|
| 2026-12-09 | m8-dev | macOS 26.0 | N9 (part), pedal Shift with the built-in keyboard | Frozen-app lease passed: `footpedal test-mode-check` saw test mode end by itself after 30.2 s. Found a macOS limit: holding pedal 1 (Shift) and typing on the MacBook's own keyboard gives lowercase. A recording showed the pedal hold Shift down (Mac saw it down for 2.2 s), then the Mac dropped it at the exact moment of the first keypress on the other keyboard, with no release from the pedal. macOS keeps modifier keys per keyboard, so the pedal cannot fix this from the firmware. The ticked/unticked/quit steps of N9 still need redoing without relying on typing on another keyboard |
| 2026-12-09 | m8-dev | macOS 26.0 | N0 | Passed. Flashed the remapped diagnostics build; the report shows pedal 1=D2 pedal 2=D0 pedal 3=D1, and each pedal lit its own number in the app. BLE reconnected without re-pairing |
| 2026-12-07 | m8-dev | macOS 26.0 | App, first run with the pedal | Pedal numbers were shifted: the switch labelled pedal 1 is wired to D2 and pedal 2 to D0. The firmware was changed to match the wiring (pedal 1=D2, 2=D0, 3=D1); flashing and N0 are still to do |
| 2026-12-07 | m8-dev | macOS 26.0 | H1–H5, N4, N5, N6 | All passed. The first H1 run straight after flashing failed the 1.5 s hold checks (3/9); three later runs passed 9/9. N6: the Mac paired under m7 used configuration over BLE without re-pairing |
| 2026-12-02 | m7-dev | macOS 26.0 | H1–H5 | All passed |
