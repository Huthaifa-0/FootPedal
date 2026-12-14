# Bluetooth power switch (D3)

Status: approved approach A, 2026-12-14

## Why

The FootPedal runs on a battery when used over Bluetooth. Today nothing ever
turns it off: the radio keeps advertising or stays connected, and the main
loop never rests, so the processor is fully awake all the time and the
battery drains in days even when nobody uses the pedal. The team has wired a
**switch** (not a button) to pin D3 so the person or a carer can switch
Bluetooth off at the end of the day without unplugging anything.

## Goals

- Switch in the **on** position: the pedal works exactly as today (USB and
  Bluetooth).
- Switch **off**, on battery (no USB cable): Bluetooth disconnects and the
  chip goes into its deepest sleep (System OFF, a few µA). No keys are sent.
- Switch **off**, with a USB cable: Bluetooth is off (disconnected, not
  advertising, no reconnection), the pedal keeps working over USB. Unplugging
  USB then puts it to sleep.
- Waking: flipping the switch to on, or plugging in USB, wakes it within about
  a second. Waking is a fresh start (like power-up); saved pedal settings and
  Bluetooth pairings are kept, and paired computers reconnect by themselves.
- Feedback: the board's LED shows the change (a short blink pattern for
  "turning off" before sleeping, and for "on" after waking).
- The configurator's Settings shows "Bluetooth: Off (switch)" when the pedal
  is reachable over USB with the switch off.

## Non-goals

- Battery level measurement (milestone 9).
- Lowering power use while the switch is on (e.g. pacing the main loop); a
  possible later improvement, noted only.
- A software way to turn Bluetooth off from the app.

## Anti-goals

- **A stuck key.** Switching off while a pedal is held must release
  everything on every transport before disconnecting or sleeping.
- **Losing settings or pairings** when switching off or waking.
- **Accidental sleep while in use over USB.** Over USB the pedal never
  sleeps, whatever the switch says.
- **Contact bounce** turning things off and on repeatedly: the switch is
  debounced like the pedals.
- **A pedal that cannot be woken.** Every way into sleep must arm both wake
  sources (D3 and USB power).

## Approaches considered

- **A. Deep sleep when off — chosen.** System OFF on battery, Bluetooth off
  but USB working when powered by USB. Months of standby instead of days.
- B. Radio off only, program keeps running: still drains in days; rejected.
- C. Light sleep (short naps in the loop): saves much less than A and is
  harder to get right; rejected.

## Design

- **Wiring and reading.** D3 with the internal pull-up; the switch connects
  D3 to ground. Recommended: **closed (D3 to ground) = on, open = off**, so
  the off position draws no pull-up current during sleep (~0.25 mA would
  otherwise flow). The polarity is one constant in the firmware; the
  diagnostics `?` report prints what D3 reads and what it means, so the
  direction is confirmed on the real board.
- **Power policy (pure logic, host-tested like the connection manager):**
  inputs debounced switch state, USB powered (VBUS present), time; outputs
  `bluetoothAllowed` and `shouldSleep`. Switch on → Bluetooth allowed, never
  sleep. Switch off + USB powered → Bluetooth not allowed, no sleep. Switch
  off + no USB → release everything, then sleep after a short grace period
  (so the LED blink shows and held keys are released).
- **Bluetooth off:** disconnect any connection, stop advertising, and do not
  restart advertising (the existing pairing-window logic must respect it).
  The connection manager then sees no Bluetooth host.
- **Sleep:** release all output, LED off, arm wake on D3 changing to the on
  level and on USB power appearing, then enter System OFF. Wake = reset;
  setup reads the switch again.
- **Pedals held at power-up** keep their current meaning (pairing gesture);
  waking from sleep is a power-up for that purpose.
- **Status for the app:** `GET_STATUS` grows to 24 bytes; byte 23 =
  Bluetooth switch (0 on, 1 off). Older hosts read 23 bytes and ignore it,
  like the m8 additions. `footpedal-core` reads it when present; the
  configurator shows "Off (switch)" in the Bluetooth line.
- **Tests:** host unit tests for the power policy and debounced switch;
  firmware builds; hardware rows added to docs/TEST_PLAN.md (switch off on
  battery sleeps; on wakes and reconnects; off with USB keeps USB typing;
  unplug USB while off sleeps; held pedal released on switch-off; no bounce).

## Left to the builder

- Exact LED colours and blink patterns (accessible: not the only feedback,
  the app shows the state too).
- Grace period length (around 0.5–1 s).
- How VBUS is read (the nRF52840 USB power-detect register is the obvious
  source) and the exact System OFF / wake register setup on the Seeed core.
