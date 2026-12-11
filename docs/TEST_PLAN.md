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
| Rust configurator backend | Converting between UI pedals and actions |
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
| N9 | Configurator: tick "Test without sending keys", press each pedal | The app shows Held and Recent input. Nothing reaches the computer (no Shift, no clicks). Untick, and pressing works again. Quitting the app while it's ticked ends test mode straight away. Leaving it ticked with the app frozen ends it within 30 s |
| N10 | Configurator over Bluetooth: no USB cable, FootPedal paired and on, open FootPedal.app | macOS asks once for Bluetooth permission. The header says "Connected by Bluetooth". Reading, saving, test mode and the live pedal states all work. A computer that isn't paired gets no settings access |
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
