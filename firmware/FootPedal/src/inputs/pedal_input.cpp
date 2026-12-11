#include "pedal_input.h"
#include <Arduino.h>

namespace footpedal {

namespace {
// Pedal 1, 2, 3 in order. Matches how the prototype's switches are wired
// (docs/HARDWARE.md); change it here if the wiring changes.
const uint8_t kPedalPins[kPedalCount] = {D2, D0, D1};
const char* const kPedalPinNames[kPedalCount] = {"D2", "D0", "D1"};  // keep in step
}

const char* pedalPinName(uint8_t index) { return index < kPedalCount ? kPedalPinNames[index] : "?"; }

void PedalInput::begin(uint32_t nowMs) {
  for (uint8_t i = 0; i < kPedalCount; ++i) pinMode(kPedalPins[i], INPUT_PULLUP);  // Pressed reads LOW.
  delay(5);  // let the pull-ups settle before sampling the power-up state
  heldAtStart_ = 0;
  for (uint8_t i = 0; i < kPedalCount; ++i) {
    const bool down = digitalRead(kPedalPins[i]) == LOW;
    if (down) heldAtStart_ |= (1u << i);
    debouncers_[i].reset(nowMs, down);
  }
}

PedalTransitions PedalInput::poll(uint32_t nowMs) {
  PedalTransitions t;
  for (uint8_t i = 0; i < kPedalCount; ++i) {
    const bool raw = (digitalRead(kPedalPins[i]) == LOW);
    switch (debouncers_[i].update(raw, nowMs)) {
      case PedalEvent::Pressed:  t.pressedMask |= (1u << i); break;
      case PedalEvent::Released: t.releasedMask |= (1u << i); break;
      case PedalEvent::None: break;
    }
  }
  return t;
}

bool PedalInput::isPressed(uint8_t index) const {
  return index < kPedalCount && debouncers_[index].pressed();
}

uint8_t PedalInput::pressedMask() const {
  uint8_t m = 0;
  for (uint8_t i = 0; i < kPedalCount; ++i)
    if (debouncers_[i].pressed()) m |= (1u << i);
  return m;
}

}  // namespace footpedal
