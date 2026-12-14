# Bluetooth Power Switch (D3) Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** A switch on D3 turns Bluetooth off; on battery the pedal then sleeps in System OFF until the switch is turned on or USB is plugged in.

**Architecture:** A pure, host-tested `PowerPolicy` (debounced switch + USB power → "Bluetooth allowed", "sleep now") decides; a small hardware layer reads D3 and VBUS, turns the BLE transport on/off and enters System OFF with both wake sources armed. `GET_STATUS` gains one byte so the configurator can show "Off (switch)".

**Tech Stack:** C++11 firmware (Seeed nRF52 core 1.1.13, Bluefruit52Lib, SoftDevice S140), host tests in `tests/firmware`, Rust `footpedal-core`, Tauri configurator.

**Spec:** `docs/superpowers/specs/2026-12-14-bluetooth-power-switch-design.md`

## Global Constraints

- Switch on D3, `INPUT_PULLUP`, D3 to ground when closed. Default polarity: **closed (LOW) = on**, one constant `kPowerSwitchOnLevel = LOW`.
- Switch on: behaviour exactly as today. Switch off + USB powered: Bluetooth off, USB works, never sleep. Switch off + no USB: release everything, sleep after a grace period.
- Wake sources armed on every path into sleep: D3 reaching the on level, and USB power (VBUS).
- Never lose settings or pairings; never leave a key held; never sleep while USB-powered.
- `GET_STATUS` grows from 23 to 24 bytes; byte 23 = Bluetooth switch off (1) / on (0). Hosts must accept 20- and 23-byte responses.
- Configurator text: Bluetooth line shows `Off (switch)`.
- **No commits unless the user asks** (project rule).

## Review Focus

1. **Switch bounce / a hand resting on the switch:** quick flips shorter than the debounce change nothing. Test in Task 1.
2. **USB unplugged while the switch is off:** sleeps after the grace period; plugging back in during the grace cancels it. Test in Task 1.
3. **Switch flipped back on during the grace period:** no sleep. Test in Task 1.
4. **Boot with the switch already off and no USB** (woken by a bounce, or powered up off): goes back to sleep after the grace. Test in Task 1.
5. **millis() wrap during the grace period:** timing stays right. Test in Task 1.

---

### Task 1: Power policy (pure logic)

**Files:**
- Create: `firmware/FootPedal/src/power/power_policy.h`, `firmware/FootPedal/src/power/power_policy.cpp`
- Create: `tests/firmware/test_power.cpp`
- Modify: `tests/firmware/Makefile` (add `power_policy.cpp` to `LIB_SRCS`, `bin/test_power` to `test`)

**Interfaces:**
- Produces:
  ```cpp
  namespace footpedal {
  struct PowerDecision { bool bluetoothAllowed; bool sleepNow; };
  class PowerPolicy {
   public:
    explicit PowerPolicy(uint16_t debounceMs = 50, uint16_t graceMs = 750);
    void begin(uint32_t nowMs, bool switchOnRaw);   // power-up reading is taken as stable
    PowerDecision update(uint32_t nowMs, bool switchOnRaw, bool usbPowered);
    bool switchOn() const;                          // debounced
  };
  }
  ```
  Arduino-free. `bluetoothAllowed == switchOn()`. `sleepNow` becomes true once the switch has been (debounced) off **and** USB unpowered continuously for `graceMs`; switch on or USB powered restarts that timer. Unsigned subtraction for all elapsed times.

- [ ] **Step 1: Write `test_power.cpp`** (style of `test_connection.cpp`, using `test_common.h`):
  - `begin(0, true)`; `update(10, true, false)` → `{true, false}`.
  - Switch off on battery: raw off at t=100; at t=149 still `bluetoothAllowed` true; at t=150 false, `sleepNow` false; at t=899 `sleepNow` false; at t=900 true.
  - Switch off with USB: off from t=100, USB true → never `sleepNow` up to t=10000, `bluetoothAllowed` false.
  - USB unplugged while off (Review 2): off+USB until t=5000, then USB false → `sleepNow` at t=5750, not at 5749; replugging at 5500 cancels (no sleep at 5750).
  - Bounce (Review 1): raw off for 40 ms then on, repeated → `switchOn()` stays true, never `sleepNow`.
  - Back on during grace (Review 3): off at t=100 (debounced 150), on raw at t=500 → debounced on at 550, no `sleepNow` through t=2000.
  - Boot off, no USB (Review 4): `begin(0, false)` → `bluetoothAllowed` false at once; `sleepNow` at t=750.
  - Wrap (Review 5): same as "switch off on battery" starting at `0xFFFFFF00`.
- [ ] **Step 2:** `make -s -C tests/firmware -B test` → fails to build (header missing).
- [ ] **Step 3:** Implement `power_policy.h/.cpp`.
- [ ] **Step 4:** `make -s -C tests/firmware -B test` → all suites pass, including `test_power`.

### Task 2: Status byte for the switch (firmware protocol, Rust core, configurator)

**Files:**
- Modify: `firmware/FootPedal/src/protocol/config_protocol.h` (`DeviceStatusInfo`: add `bool bluetoothSwitchOff;`), `config_protocol.cpp` (`p[23]`, `resp.length = 24`)
- Modify: `tests/firmware/test_protocol.cpp` (status length 24; byte 23 reflects the hook)
- Modify: `docs/CONFIGURATION_PROTOCOL.md` §4.2 (24 bytes; new row "Bluetooth switch off (1) or on (0). Added in m9; hosts must accept 20- and 23-byte responses")
- Modify: `tools/footpedal-core/src/device.rs` (`Status::bluetooth_switch_off: bool`, `p.len() >= 24 && p[23] != 0`; fake device sends 24 bytes; test that a 23-byte reply gives `false`)
- Modify: `app/src-tauri/src/main.rs` (`overview`: when `s.bluetooth_switch_off` the Bluetooth line is `"Off (switch)"`)

**Interfaces:**
- Consumes: nothing from Task 1.
- Produces: `DeviceStatusInfo::bluetoothSwitchOff` (filled by `DeviceProtocolHooks::fillStatus` in Task 3); `Status::bluetooth_switch_off`.

- [ ] **Step 1:** Update `test_protocol.cpp` (length 24, byte 23 = 1 when the test hooks set it) and add the Rust tests (24-byte status with byte 23 = 1 → `true`; 23-byte → `false`).
- [ ] **Step 2:** `make -s -C tests/firmware -B test` and `cd tools/footpedal-core && cargo test --offline --quiet` → fail.
- [ ] **Step 3:** Implement the firmware, Rust and configurator changes and the doc row.
- [ ] **Step 4:** `tools/run_tests.sh` → "All checks passed."

### Task 3: Hardware layer and wiring into the firmware

**Files:**
- Create: `firmware/FootPedal/src/power/power_hw.h`, `firmware/FootPedal/src/power/power_hw.cpp` (Arduino/nRF only)
- Modify: `firmware/FootPedal/src/transports/ble_hid.h/.cpp` (`void setEnabled(bool on); bool enabled() const;`)
- Modify: `firmware/FootPedal/FootPedal.ino` (setup, loop, `fillStatus`, diagnostics `?` line)
- Modify: `docs/TEST_PLAN.md` (rows P1–P7, below), `docs/ARCHITECTURE.md` (short "Power switch" section)

**Interfaces:**
- Consumes: `PowerPolicy` (Task 1), `DeviceStatusInfo::bluetoothSwitchOff` (Task 2).
- Produces (`power_hw.h`):
  - `constexpr uint8_t kPowerSwitchPin = D3; constexpr int kPowerSwitchOnLevel = LOW;`
  - `void powerSwitchBegin();` (`pinMode(D3, INPUT_PULLUP)`)
  - `bool powerSwitchOnRaw();`
  - `bool usbPowered();` (VBUS present: `NRF_POWER->USBREGSTATUS & POWER_USBREGSTATUS_VBUSDETECT_Msk`)
  - `void showPowerChange(bool on);` (board LED pattern; builder's choice, under 600 ms)
  - `[[noreturn]] void enterSystemOff();` (LED off; D3 sense for `kPowerSwitchOnLevel` with pull-up via `nrf_gpio_cfg_sense_input`; USB detect wakes System OFF on the nRF52840 by itself; `sd_power_system_off()`, falling back to `NRF_POWER->SYSTEMOFF = 1` if the SoftDevice is off)

Behaviour to wire:
- `BleHidTransport::setEnabled(false)`: `restartOnDisconnect(false)`, stop advertising, disconnect any connection. `setEnabled(true)`: `restartOnDisconnect(true)`, start advertising. `service()` must not start advertising while disabled.
- Loop: `const PowerDecision d = power.update(millis(), powerSwitchOnRaw(), usbPowered());` on a change of `d.bluetoothAllowed`: when turning off and the active output is BLE, `output.setTransport(nullptr)` first (all-released goes out on the live link), then `bleTransport.setEnabled(false)`; `showPowerChange(...)`. On `d.sleepNow`: `output.setTransport(nullptr)`, `bleTransport.setEnabled(false)`, `showPowerChange(false)`, `enterSystemOff()`.
- Setup: `powerSwitchBegin(); power.begin(millis(), powerSwitchOnRaw());` before `startAdvertising()`; if the switch is off, call `bleTransport.setEnabled(false)` right after `startAdvertising()` (and skip opening the pairing window).
- `fillStatus`: `info.bluetoothSwitchOff = !power.switchOn();`
- Diagnostics `?`: line `Power switch (D3): reads LOW -> Bluetooth on` (or `HIGH -> Bluetooth off`), plus `USB power: yes/no`.

- [ ] **Step 1:** Implement `power_hw`, `setEnabled`, the `.ino` wiring and docs.
- [ ] **Step 2:** `tools/run_tests.sh --firmware` → both firmware builds compile with no warnings; "All checks passed."
- [ ] **Step 3 (hardware, with the user):** flash diagnostics (`tools/build_firmware.sh --diagnostics --upload /dev/cu.usbmodem101`), `?` shows the D3 line; flip the switch and confirm the polarity (if reversed, change `kPowerSwitchOnLevel` and reflash).

Test plan rows (docs/TEST_PLAN.md, new section "Power switch"):

| # | Check | Expected |
|---|---|---|
| P1 | `?` report, switch both ways | D3 line matches the switch label |
| P2 | Battery only, switch off | LED pattern, Bluetooth disconnects on the computer, pedals do nothing |
| P3 | Switch back on | Wakes within ~1 s, the computer reconnects without pairing again, keys work |
| P4 | USB cable, switch off | Bluetooth off, pedals still type over USB; app shows "Bluetooth: Off (switch)" |
| P5 | Switch off with USB, then unplug USB | Sleeps; plugging USB back in wakes it |
| P6 | Hold a pedal (Shift) over Bluetooth, switch off | No stuck Shift on the computer |
| P7 | Leave it off overnight | Battery level next day about the same (rough check until M9) |
