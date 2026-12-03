# Milestone 4: BLE HID compatibility spike

**Result: adopt Bluefruit52Lib 0.21.0**, the copy bundled with Seeed nRF52
1.1.13, for BLE HOGP. It works on the same board package, alongside TinyUSB
USB HID and USB serial, with no extra libraries installed.

Spike sketch: `firmware/spikes/ble_hid_spike/`. Test script:
`tools/ble_spike_selftest.py`. Recorded on 2026-12-02 on macOS 26.0.

## What the spike does

| Item | Value |
|---|---|
| BLE services | HID (`BLEHidAdafruit`: keyboard, mouse with wheel and pan, consumer), Device Information |
| Advertised name / appearance | `FootPedal` / HID keyboard |
| Advertising | 20 ms for 30 s (fast), then 152.5 ms (slow); restarts after a disconnect |
| Pairing | Just Works with bonding (LE Secure Connections where supported). Bonds are stored in InternalFS by Bluefruit |
| Connection interval | `BLEHidAdafruit::begin()` asks for 11.25–15 ms. macOS gave 15 ms on first connect and 30 ms right after a reconnect |
| USB at the same time | USB HID keyboard (report ID 1) plus CDC serial, driven by the same sketch |
| Flash / RAM | 122,836 B (15%) / 14,092 B (5%) |

## Results (macOS 26.0, `tools/ble_spike_selftest.py`: 15 of 15 checks passed)

| Check | Result |
|---|---|
| Paired through System Settings → Bluetooth, no app or driver | OK: connected, bonded and encrypted |
| BLE Shift down / up, checked through macOS (`CGEventSourceFlagsState`) | 20/20 each |
| BLE latency from serial command to macOS | press median 10–13 ms (max 20 ms); release median 11–12 ms (max 47 ms) |
| 2 s hold over BLE | down the whole time |
| USB HID keyboard while BLE is connected | 10/10 down and up, median 3–4 ms; BLE stayed connected |
| Serial control channel dropped while BLE Shift was held | released within 2–31 ms |
| Board rebooted | the bonded Mac reconnected and encrypted on its own **1.8 s after boot** |
| BLE keyboard after reconnecting | 5/5 down and up |

## Not verified by the spike

- **BLE mouse buttons and wheel.** They're implemented in the spike (`m`/`M`/`w`
  commands), but not run automatically because they act on whatever is under
  the pointer. Verify them with wired pedals.
- **Clearing bonds (`x`).** Clearing them forces the host to pair again, so
  it's left for a manual test.
- **Windows and Linux pairing and reconnect.**
- **Reconnecting** after the host sleeps, after moving out of range, and on
  battery power. Those belong to Milestones 5 and 9.
- **Pairing security.** Just Works pairing has no MITM protection. That's fine
  for keyboard input in v1. The configuration channel over BLE (Milestone 7)
  must require an encrypted, bonded link before it accepts writes.

## Decisions for integration (Milestone 5)

- `BleHidTransport` implements `HidTransport`. It sends through
  `blehid.keyboardReport(conn, …)` and `blehid.mouseReport(conn, …, wheel, pan)`.
  `ready()` means connected **and** `secured()`, because reports sent before
  encryption are dropped by the host.
- Disconnect callback calls `OutputManager::transportLost()`.
- USB and BLE run at the same time without problems, so the connection manager
  can keep BLE advertising or connected while USB is active. Only one of them
  is the output transport at any moment.
- Keep `restartOnDisconnect(true)`. Bonded hosts reconnect within about 2 s
  of the device rebooting.
