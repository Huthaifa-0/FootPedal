# FootPedal

A rechargeable three-switch accessibility controller built on the Seeed Studio
XIAO nRF52840. It acts as a standard USB or Bluetooth keyboard and mouse, keeps
its mappings on the device, and can be configured with an optional desktop app.
You don't need the app to use the pedals.

## Status

| Milestone | State |
|---|---|
| 0 — Clean development setup | Done: builds and uploads |
| 1 — Three physical inputs (debounced) | Done: verified on hardware with jumpers |
| 2 — Action model and mapping engine | Done: unit-tested on the host; each pedal verified on hardware (Shift/Ctrl/Alt) |
| 3 — USB keyboard and mouse | Keyboard verified end-to-end on macOS (self-test); mouse click/scroll still to verify with wired pedals; Windows/Linux untested |
| 4 — BLE HID compatibility spike | Done: Bluefruit52Lib 0.21.0 adopted; BLE keyboard, bonding, reconnect and USB coexistence verified on macOS ([docs/BLE_SPIKE.md](docs/BLE_SPIKE.md)) |
| 5 — Automatic USB/BLE switching | Done: USB priority, BLE fallback and safe switching verified on macOS (19/19 self-test). Real unplug and charging-only USB need a battery (Milestone 9) |
| 6 — On-device configuration storage | Done: two verified slots in internal flash; persistence and corruption recovery verified on hardware (18/18 self-test) |
| 7 — Configuration protocol | Done over USB serial (Rust CLI, 19/19 conformance) and BLE GATT (9/9 BLE + 4/4 cross-channel checks on macOS) |
| 8+ | Not started |

## Repository layout

```text
docs/                 Build versions, hardware, architecture
firmware/FootPedal/   Arduino sketch (modules live under src/)
tests/firmware/       Host-side unit tests for hardware-independent logic
```

## Quick start (macOS)

Build and upload (the Arduino IDE ships `arduino-cli`). The repository path
must not contain spaces; see [docs/BUILD_VERSIONS.md](docs/BUILD_VERSIONS.md#build-gotchas).

```bash
CLI="/Applications/Arduino IDE.app/Contents/Resources/app/lib/backend/resources/arduino-cli"
"$CLI" compile --fqbn Seeeduino:nrf52:xiaonRF52840 firmware/FootPedal
"$CLI" upload  --fqbn Seeeduino:nrf52:xiaonRF52840 -p /dev/cu.usbmodem1101 firmware/FootPedal
```

Configure the pedals from the command line (Rust; builds offline from the local
cargo cache):

```bash
cargo build --manifest-path tools/footpedal-cli/Cargo.toml
```

```bash
tools/footpedal-cli/target/debug/footpedal show
```

```bash
tools/footpedal-cli/target/debug/footpedal set 2 key:CTRL+C
```

Other commands: `ports`, `info`, `status`, `enable`/`disable <pedal>`,
`reset --yes`, `clear-bonds --yes`, `conformance`. The protocol is described in
[docs/CONFIGURATION_PROTOCOL.md](docs/CONFIGURATION_PROTOCOL.md).

BLE configuration self-test (macOS; run from a normal terminal, board paired
and on USB; the first run asks for Bluetooth permission):

```bash
tools/build_ble_client.sh build/blecfg
```

```bash
python3 tools/ble_config_selftest.py build/blecfg /dev/cu.usbmodem1101
```

After a firmware update that changes the Bluetooth services, forget
"FootPedal" in Bluetooth settings and pair it again (macOS caches the old
service table).

Build options (add with `--build-property "compiler.cpp.extra_flags=-D..."`):

| Flag | Default | Effect |
|---|---|---|
| `FOOTPEDAL_DIAGNOSTICS` | 1 | Serial text diagnostics and self-test commands (until a configurator sends `0x00`). Set to 0 for production: the serial port then only speaks the configuration protocol. |

USB self-test (macOS, diagnostics build, close any serial monitor first, don't
type while it runs):

```bash
python3 tools/usb_selftest.py /dev/cu.usbmodem1101
```

It presses and releases pedal 1 (Shift) through the serial self-test commands
and checks through macOS that the USB keyboard really changed Shift's state.

The mapping is stored on the board. In a diagnostics build, the serial command
`T` saves the bring-up mapping (1=Shift, 2=left click, 3=scroll down) and `D`
restores the defaults. See docs/ARCHITECTURE.md for the full command list.

Storage self-test (reboots the board five times; leaves the defaults stored):

```bash
python3 tools/storage_selftest.py /dev/cu.usbmodem1101
```

Transport switching self-test (also needs the board paired over Bluetooth):

```bash
python3 tools/switching_selftest.py /dev/cu.usbmodem1101
```

Run the host unit tests:

```bash
make -C tests/firmware
```

See [docs/BUILD_VERSIONS.md](docs/BUILD_VERSIONS.md) for the pinned toolchain and
[docs/HARDWARE.md](docs/HARDWARE.md) for wiring.
