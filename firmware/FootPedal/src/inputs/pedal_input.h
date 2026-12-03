// Reads the three pedal pins and debounces them. Knows nothing about USB/BLE.
#pragma once
#include <stdint.h>
#include "debouncer.h"

namespace footpedal {

constexpr uint8_t kPedalCount = 3;
constexpr uint16_t kDefaultDebounceMs = 20;  // Initial value; tune on real switches.

// Bit i is set when pedal i+1 changed this poll.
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

 private:
  Debouncer debouncers_[kPedalCount] = {
      Debouncer(kDefaultDebounceMs), Debouncer(kDefaultDebounceMs),
      Debouncer(kDefaultDebounceMs)};
};

}  // namespace footpedal
