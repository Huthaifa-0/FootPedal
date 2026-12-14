// Bluetooth power switch policy (switch on D3). Arduino-free, host-tested
// (tests/firmware/test_power.cpp).
//
//   switch on                 Bluetooth allowed, never sleep (as before)
//   switch off, USB powered   Bluetooth off, USB keeps working, never sleep
//   switch off, no USB        Bluetooth off, sleep once this has lasted
//                             `graceMs` (time to release keys and blink)
//
// The switch is debounced: a new position counts only after the raw reading
// has stayed the same for `debounceMs`. Elapsed times use unsigned
// subtraction, so they stay correct when millis() wraps.
#pragma once
#include <stdint.h>

namespace footpedal {

struct PowerDecision {
  bool bluetoothAllowed;
  bool sleepNow;
};

class PowerPolicy {
 public:
  explicit PowerPolicy(uint16_t debounceMs = 50, uint16_t graceMs = 750)
      : debounceMs_(debounceMs), graceMs_(graceMs) {}

  // The power-up reading is taken as stable at once.
  void begin(uint32_t nowMs, bool switchOnRaw);
  PowerDecision update(uint32_t nowMs, bool switchOnRaw, bool usbPowered);
  bool switchOn() const { return stable_; }

 private:
  uint16_t debounceMs_;
  uint16_t graceMs_;
  bool stable_ = true;
  bool lastRaw_ = true;
  uint32_t rawSinceMs_ = 0;
  bool idle_ = false;        // switch off and no USB
  uint32_t idleSinceMs_ = 0;
};

}  // namespace footpedal
