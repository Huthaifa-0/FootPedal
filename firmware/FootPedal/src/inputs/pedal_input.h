// Reads the three pedal pins and debounces them. Knows nothing about USB/BLE.
#pragma once
#include <stdint.h>
#include "debouncer.h"

namespace footpedal {

constexpr uint8_t kPedalCount = 3;
constexpr uint16_t kDefaultDebounceMs = 20;  // Initial value; tune on real switches.

// Bit i is set when pedal i+1 changed this poll.
// Board pin name ("D2") wired to pedal index (0-based), for diagnostics.
const char* pedalPinName(uint8_t index);

struct PedalTransitions {
  uint8_t pressedMask = 0;
  uint8_t releasedMask = 0;
  bool any() const { return pressedMask || releasedMask; }
};

class PedalInput {
 public:
  void begin(uint32_t nowMs);
  // Non-blocking. Call every loop iteration.
  PedalTransitions poll(uint32_t nowMs);
  bool isPressed(uint8_t index) const;
  uint8_t pressedMask() const;
  // Pedals that were down at power-up (ignored until released once). Used for
  // the power-up pairing gesture.
  uint8_t heldAtStartMask() const { return heldAtStart_; }

 private:
  Debouncer debouncers_[kPedalCount] = {
      Debouncer(kDefaultDebounceMs), Debouncer(kDefaultDebounceMs),
      Debouncer(kDefaultDebounceMs)};
  uint8_t heldAtStart_ = 0;
};

}  // namespace footpedal
