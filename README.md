# FootPedal

A rechargeable three-switch accessibility controller built on the Seeed Studio
XIAO nRF52840. It acts as a standard USB or Bluetooth keyboard and mouse, keeps
its mappings on the device, and can be configured with an optional desktop app.
You don't need the app to use the pedals.

## Run the app (quick start)

The desktop app lets you see the pedals and change what each one does. On
Windows, use the installer from the latest "Windows build" run on GitHub
(Actions tab); installing and uninstalling are in [docs/WINDOWS.md](docs/WINDOWS.md).
These steps are for a Mac; they take about 10 minutes the first time, mostly
waiting for the build.

**1. Install the tools (once).** You need Xcode's command-line tools, Rust and
Node. In Terminal:

```bash
xcode-select --install
```

```bash
curl --proto '=https' --tlsv1.2 -sSf https://sh.rustup.rs | sh
```

Install Node (version 26 or newer) from [nodejs.org](https://nodejs.org), then
close and reopen Terminal.

**2. Get the code.**

```bash
git clone https://github.com/Huthaifa-0/FootPedal.git
```

```bash
cd FootPedal
```

**3. Build and open the app.**

```bash
tools/run_app.sh
```

The first time it builds the app (several minutes), then opens it. After
that, the same command opens it straight away, and rebuilds by itself only
when you've pulled new code. The app it opens is
`app/src-tauri/target/release/bundle/macos/FootPedal.app`; drag it into
Applications if you want it in Launchpad.

**4. Connect the pedal.** Plug it in with a USB cable that carries data (some
cables only charge). The app finds it by itself and shows each pedal light up
as you press it. Close any other program using the pedal (a serial monitor,
the `footpedal` command-line tool) or the app can't reach it.

**Stuck?**

| You see | Do this |
|---|---|
| `command not found: npm` or `cargo` | Close and reopen Terminal after installing Node or Rust |
| The app says it can't find the FootPedal | Try another USB cable, and quit other programs using the pedal |
| Pedal numbers in the app don't match your pedals | The pedal needs the latest firmware: see [Building the firmware](#building-the-firmware) |
| Holding Shift on the pedal doesn't affect the Mac's own keyboard (or the other way round) | Known macOS limit. In the app, open Settings → "Use pedal keys with this Mac's keyboard", turn it on and give FootPedal Helper the two permissions it asks for ([how it works](docs/ARCHITECTURE.md#mac-helper-macos-only)) |

For working on the app's code, `npm run tauri dev` (in `app/`) opens it with
live reloading instead of building it.

## Status

| Milestone | State |
|---|---|
| 0 — Clean development setup | Done: builds and uploads; `tools/build_firmware.sh` builds from a clean checkout |
| 1 — Three physical inputs (debounced) | Done: verified on hardware with jumpers. Pedals held at power-up are ignored until released (host-tested; hardware check pending) |
| 2 — Action model and mapping engine | Done: unit-tested on the host; each pedal verified on hardware (Shift/Ctrl/Alt) |
| 3 — USB keyboard and mouse | Keyboard verified end-to-end on macOS (self-test); mouse click/scroll still to verify with wired pedals; Windows/Linux untested. Remote wakeup added (hardware check pending) |
| 4 — BLE HID compatibility spike | Done: Bluefruit52Lib 0.21.0 adopted ([docs/BLE_SPIKE.md](docs/BLE_SPIKE.md)) |
| 5 — Automatic USB/BLE switching | Done: verified on macOS (19/19 self-test). Real unplug and charging-only USB need a battery (Milestone 9) |
| 6 — On-device configuration storage | Done: verified on hardware (18/18 self-test) |
| 7 — Configuration protocol | Done over USB serial (19/19 conformance) and BLE GATT (9/9 + 4/4 cross-channel on macOS). Bluetooth pairing window and trusted-computer rule added (host-tested; hardware check pending) |
| 8 — Accessible desktop configurator | In progress: single-screen Tauri app styled after Lea's Figma design (live held states, recent input, assign/settings dialogs, pedals and mappings shown even when not connected); connects by USB or, failing that, Bluetooth. First runs with the real pedal done on macOS (pedal order verified); Mac modifier helper built (hardware checks M1–M9 to run); Bluetooth keystrokes still an open issue |
| 9 — Battery and enclosure | Not started |
| 10 — Release readiness | Not started |

Hardware checks still to run after the latest firmware changes are listed in
[docs/TEST_PLAN.md](docs/TEST_PLAN.md).

## Repository layout

```text
app/                  Desktop configurator (Tauri 2: Rust backend, TypeScript/HTML/CSS UI)
docs/                 Architecture, protocol, hardware, build versions, test plans
firmware/FootPedal/   Arduino sketch (modules live under src/)
firmware/spikes/      Throwaway compatibility spikes (BLE)
tests/firmware/       Host-side unit tests for hardware-independent firmware logic
tools/                Build/test scripts, Rust core library + CLI, hardware self-tests
```

## Building the firmware

`tools/build_firmware.sh` builds from a clean checkout. It finds `arduino-cli`
(in your PATH, `$ARDUINO_CLI`, or the Arduino IDE 2 app) and works around the
Seeed core's problem with spaces in paths.

```bash
tools/build_firmware.sh
```

```bash
tools/build_firmware.sh --upload /dev/cu.usbmodem1101
```

There are two kinds of build:

| Build | How | Serial port |
|---|---|---|
| Production (default) | `tools/build_firmware.sh` | Configuration protocol only |
| Diagnostics | `tools/build_firmware.sh --diagnostics` | Text diagnostics and self-test commands, until a configurator sends `0x00`. The hardware self-tests below need this build. **Never ship it**: any program on the computer could simulate pedal presses, clear Bluetooth pairings or corrupt the stored settings. |

## Bluetooth pairing

The FootPedal only accepts a **new** computer while its pairing window is open
(2 minutes). Computers paired before reconnect at any time. To open the window:

- hold **pedals 1 and 3 while powering it up**, or
- run `footpedal pair` (or use the configurator) over USB, or
- power it up for the first time, before any computer has been paired.

While the window is open, the FootPedal appears in the computer's Bluetooth
settings. A computer that pairs outside the window is forgotten and
disconnected straight away, and gets no keystrokes or settings access.

## Configuring from the command line

The CLI is written in Rust and builds offline from the local cargo cache.

```bash
cargo build --manifest-path tools/footpedal-cli/Cargo.toml
```

```bash
tools/footpedal-cli/target/debug/footpedal show
```

```bash
tools/footpedal-cli/target/debug/footpedal set 2 key:CTRL+C
```

Other commands: `ports`, `info`, `status`, `enable`/`disable <pedal>`, `pair`,
`reset --yes`, `clear-bonds --yes`, `conformance`. The protocol is described in
[docs/CONFIGURATION_PROTOCOL.md](docs/CONFIGURATION_PROTOCOL.md).

**Linux:** the serial port belongs to the `dialout` group (`uucp` on Arch).
Add yourself once, then log out and back in. Don't run the tools as root.

```bash
sudo usermod -aG dialout "$USER"
```

## The desktop configurator

See [Run the app (quick start)](#run-the-app-quick-start) at the top. Tauri's
crates and npm tools are pinned in `app/package-lock.json` and
`app/src-tauri/Cargo.lock`.

## Tests

Everything that needs no hardware: the firmware logic tests on this computer,
the Rust tests, and the TypeScript type check. Add `--firmware` to also compile
both firmware builds, and `--sanitize` for ASan/UBSan.

```bash
tools/run_tests.sh
```

The hardware self-tests (diagnostics firmware, board on USB, no serial monitor
open, nobody typing) are:

| Self-test | Command |
|---|---|
| USB keyboard | `python3 tools/usb_selftest.py /dev/cu.usbmodem1101` |
| Storage (reboots 5×) | `python3 tools/storage_selftest.py /dev/cu.usbmodem1101` |
| USB/BLE switching (needs Bluetooth pairing) | `python3 tools/switching_selftest.py /dev/cu.usbmodem1101` |
| Configuration protocol | `tools/footpedal-cli/target/debug/footpedal conformance` |
| BLE configuration (from a normal terminal) | `tools/build_ble_client.sh build/blecfg`, then `python3 tools/ble_config_selftest.py build/blecfg /dev/cu.usbmodem1101` |

The full checklist is in [docs/TEST_PLAN.md](docs/TEST_PLAN.md).

See [docs/BUILD_VERSIONS.md](docs/BUILD_VERSIONS.md) for the pinned toolchain and
[docs/HARDWARE.md](docs/HARDWARE.md) for wiring.
