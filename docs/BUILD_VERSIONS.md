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
| Bluefruit52Lib | 0.21.0 | BLE HOGP candidate (Milestone 4 spike) |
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
3. Only the sketch root and `src/` are compiled, so module folders live under
   `firmware/FootPedal/src/`.

## Milestone 1 build result

`Sketch uses 42480 bytes (5%) of program storage. Global variables use 7172 bytes (3%).`
No warnings in project files with `--warnings all`.

## Milestone 2 build result

With diagnostics: `46416 bytes (5%)` of flash and `7232 bytes (3%)` of RAM.
With `-DFOOTPEDAL_DIAGNOSTICS=0`: `44432 bytes`. No warnings in project files.
Host tests are built as C++11 to match the core, and pass under ASan and UBSan.
