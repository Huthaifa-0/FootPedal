#include "pedal_input.h"
#include <Arduino.h>

namespace footpedal {

namespace {
const uint8_t kPedalPins[kPedalCount] = {D0, D1, D2};
}

void PedalInput::begin(uint32_t nowMs) {
  for (uint8_t i = 0; i < kPedalCount; ++i) {
    pinMode(kPedalPins[i], INPUT_PULLUP);  // Pressed reads LOW.
    debouncers_[i].reset(nowMs);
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
