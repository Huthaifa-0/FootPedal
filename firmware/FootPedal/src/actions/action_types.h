// Transport-independent action model. Contains no USB/BLE report bytes.
#pragma once
#include <stdint.h>

namespace footpedal {

enum class ActionType : uint8_t {
  None = 0,         // Pedal does nothing
  Keyboard = 1,     // modifiers and/or one key; held while the pedal is held
  MouseButton = 2,  // one mouse button; held while the pedal is held
  Scroll = 3,       // one discrete scroll step per press
};

struct Action {
  ActionType type;
  // Keyboard: modifier bits (hid::kMod*) plus an optional key usage.
  // A modifier-only action has key == 0. A key that is itself a modifier
  // usage (0xE0..0xE7) is treated as that modifier.
  uint8_t modifiers;
  uint8_t key;
  // MouseButton: exactly one hid::kMouse* bit.
  uint8_t mouseButton;
  // Scroll: signed steps per press. Positive vertical = up, positive
  // horizontal = right (HID wheel/AC Pan convention).
  int8_t scrollVertical;
  int8_t scrollHorizontal;
};

inline Action noAction() { return Action{ActionType::None, 0, 0, 0, 0, 0}; }
inline Action keyAction(uint8_t key, uint8_t modifiers = 0) {
  return Action{ActionType::Keyboard, modifiers, key, 0, 0, 0};
}
inline Action mouseButtonAction(uint8_t button) {
  return Action{ActionType::MouseButton, 0, 0, button, 0, 0};
}
inline Action scrollAction(int8_t vertical, int8_t horizontal = 0) {
  return Action{ActionType::Scroll, 0, 0, 0, vertical, horizontal};
}

}  // namespace footpedal
