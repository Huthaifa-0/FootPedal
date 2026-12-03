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
| 3+ | Not started |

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

Run the host unit tests:

```bash
make -C tests/firmware
```

See [docs/BUILD_VERSIONS.md](docs/BUILD_VERSIONS.md) for the pinned toolchain and
[docs/HARDWARE.md](docs/HARDWARE.md) for wiring.
