# Build versions

Recorded on 2026-12-02. These are the versions that were actually tested. Keep
them pinned, and update this file when anything changes.

## Host

| Item | Version |
|---|---|
| OS | macOS 26.0 (25A354) |
| Arduino IDE | 2.3.11 |
| arduino-cli (bundled with the IDE) | 1.6.0 |
| Git | 2.50.1 |
| Host C++ compiler (unit tests) | Apple clang (system `c++`) |
| Rust (tools/footpedal-core, footpedal-cli) | rustc / cargo 1.100.0; crates `serialport` 4.10.1, `anyhow` 1.0 (builds `--offline`) |
| Node / npm | 26.13.0 / 11.20.0 |
| Configurator | Tauri 2.13.0 (crate) and `@tauri-apps/cli` 2.13.0, TypeScript 7.0.2; exact versions in `app/package-lock.json` and `app/src-tauri/Cargo.lock` |
| Bluetooth (core feature `ble`, used by the configurator) | `btleplug` 0.13.5, `tokio` 1.54, `futures` 0.3, `uuid` 1.29 |
| Fonts | `@fontsource/inter` and `@fontsource/roboto-mono` 5.3.0 (SIL OFL 1.1); the Latin 300/400/600 and 400 files are copied into `app/ui/fonts/` with their licences |

## Board support

| Item | Value |
|---|---|
| Board package | Seeed nRF52 Boards (`Seeeduino:nrf52`) 1.1.13 |
| Board menu entry | Seeed XIAO nRF52840 (**not** "Sense" or "Plus") |
| FQBN | `Seeeduino:nrf52:xiaonRF52840` |
| SoftDevice | S140 7.3.0 (default menu option) |
| Toolchain | arm-none-eabi-gcc 9-2019q4 |
| C++ standard used by the core | gnu++11 (keep firmware code C++11-compatible) |
| Default USB VID:PID | 0x2886:0x8044 |
| Board menu options changed from defaults | None |

## Bundled libraries (inside the board package; nothing is installed separately)

| Library | Version | Used for |
|---|---|---|
| Adafruit_TinyUSB_Arduino | 1.7.0 | USB Serial now; USB HID in Milestone 3 |
| Bluefruit52Lib | 0.21.0 | BLE HOGP: **adopted** after the Milestone 4 spike (see BLE_SPIKE.md) |
| InternalFileSytem / Adafruit_LittleFS | 0.11.0 | On-device storage candidate (Milestone 6) |

**Do not install a separate TinyUSB library** into `~/Documents/Arduino/libraries`.
A newer standalone TinyUSB has broken HID on this core before. At the time of
writing, the only user libraries installed there are Adafruit_NeoPixel,
Adafruit_SPIFlash, MIDI_Library and SdFat (Adafruit fork). The sketch doesn't
use any of them.

## Build gotchas

1. **The sketch path must not contain spaces.** The Seeed 1.1.13 `platform.txt`
   passes `-I{build.source.path}` unquoted, so a path such as
   `.../FootPedal 0.1/firmware/FootPedal` fails with
   `arm-none-eabi-g++: error: 0.1/firmware/FootPedal: No such file or directory`.
   A symlink doesn't help, because arduino-cli resolves it. Keep the repository
   in a folder without spaces, or build from a copy.
2. **The sketch must `#include <Adafruit_TinyUSB.h>`.** Without it, the build
   fails to link with `undefined reference to 'Serial'`.
3. **Only one USB HID interface.** The core's TinyUSB config fixes
   `CFG_TUD_HID 1`. Keyboard, mouse and (later) the config channel must share
   it, using report IDs.
4. A `.cpp` file under `src/` that calls Arduino functions such as `delay()`
   must `#include <Arduino.h>` itself.
5. Only the sketch root and `src/` are compiled, so module folders live under
   `firmware/FootPedal/src/`.

## Milestone 1 build result

`Sketch uses 42480 bytes (5%) of program storage. Global variables use 7172 bytes (3%).`
No warnings in project files with `--warnings all`.

## Milestone 2 build result

With diagnostics: `46416 bytes (5%)` of flash and `7232 bytes (3%)` of RAM.
With `-DFOOTPEDAL_DIAGNOSTICS=0`: `44432 bytes`. No warnings in project files.
Host tests are built as C++11 to match the core, and pass under ASan and UBSan.

## Milestone 3 build result

With diagnostics: `50168 bytes` of flash. With `-DFOOTPEDAL_DIAGNOSTICS=0`:
`47728 bytes`. No warnings in project files.

macOS 26.0 sees the device as `FootPedal` (2886:8044) with usage pairs
Keyboard (1/6), Mouse (1/2) and Pointer (1/1), using the built-in
AppleUserHIDEventDriver. No app or driver is installed.

`tools/usb_selftest.py` passed 9 of 9 checks. Shift went down and up 20 times
as seen by macOS; latency from serial command to macOS had a median of about
3 ms and a maximum of 9 ms. A 1.5 s hold sent one report. A serial disconnect
while held released Shift within 4 ms.

## Milestone 5 build result

With diagnostics: `127804 bytes` (15%) of flash and `14236 bytes` of RAM. With
`-DFOOTPEDAL_DIAGNOSTICS=0`: `124444 bytes`. No warnings in project files.

`tools/switching_selftest.py` passed 19 of 19 checks on macOS 26.0:
- Reports go only over the active transport (USB 10/10, BLE 10/10, with none
  on the other).
- Fallback to BLE takes 11 ms; switching back to USB takes 256 ms (the settle
  time).
- Switching while Shift is held releases it on the Mac, and it isn't pressed
  again.
- A serial drop restores normal state.

The BLE bond survived reflashing: the Mac reconnected on its own.

## Milestone 6 build result

With diagnostics: `131720 bytes` (16%) of flash and `14304 bytes` of RAM. With
`-DFOOTPEDAL_DIAGNOSTICS=0`: `125600 bytes`. No warnings in project files.

`tools/storage_selftest.py` passed 18 of 18 checks on hardware:
- A saved mapping survives a reboot and drives the output (checked through
  macOS: Ctrl versus Shift).
- With the newest slot corrupted, the board loads the older slot.
- With both slots corrupted, it uses the defaults.
- A new save recovers it.

## Milestone 7 build result

With diagnostics: `136328 bytes` (16%) of flash and `15996 bytes` of RAM. With
`-DFOOTPEDAL_DIAGNOSTICS=0`: `130328 bytes`. No warnings in project files.

`footpedal conformance` passed 19 of 19 checks over USB serial on macOS 26.0:
- Every error path behaved as specified.
- Rejected updates left the settings unchanged.
- Closing the connection mid-upload discarded the staged data.
- A chunked update committed, was read back, and the sequence number advanced.
- An identical config reported UNCHANGED.
- A resent COMMIT saved only once.
- The original settings were restored at the end.

After `footpedal set 1 key:CTRL`, pedal 1 produced Ctrl as seen by macOS.
`usb_selftest.py` (text mode) still passes 9 of 9.

## Milestone 7 BLE configuration result

With diagnostics: `137452 bytes` of flash and `17152 bytes` of RAM. No
warnings.

`tools/ble_config_selftest.py` passed 9 of 9 BLE checks and 4 of 4
cross-channel checks on macOS 26.0. macOS reported a maximum write of 512
bytes.

Regression checks with this firmware, all still passing:
- switching self-test: 19 of 19
- USB self-test: 9 of 9
- USB conformance: 19 of 19

**Finding:** macOS cached the bonded device's GATT table. It refused access to
the new characteristics (`CBErrorUUIDNotAllowed`) until the device was
forgotten and paired again.

## Firmware m8 build result (not yet flashed)

Built with `tools/build_firmware.sh`:

| Build | Flash | Warnings |
|---|---|---|
| Production | `133764 bytes` (16%) | none |
| Diagnostics (`--diagnostics`) | `140004 bytes` (17%) | none |

`tools/run_tests.sh --sanitize` passes: 8 C++ suites (also under ASan/UBSan),
7 Rust core tests, 2 backend tests, and the TypeScript check. The hardware
checks N1–N8 in TEST_PLAN.md are pending.
