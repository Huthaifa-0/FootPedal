#include "input_state.h"
#include <string.h>

namespace footpedal {

namespace {
int16_t clampScroll(int16_t v) { return v > 127 ? 127 : (v < -127 ? -127 : v); }
}

InputState::InputState()
    : keyCount_(0), pendingVertical_(0), pendingHorizontal_(0),
      keyboardChanged_(false), mouseChanged_(false) {
  memset(modifierOwners_, 0, sizeof(modifierOwners_));
  memset(keys_, 0, sizeof(keys_));
  memset(mouseOwners_, 0, sizeof(mouseOwners_));
}

void InputState::clearAll() {
  const KeyboardReport beforeKb = keyboardReport();
  const uint8_t beforeMouse = mouseButtons();
  memset(modifierOwners_, 0, sizeof(modifierOwners_));
  memset(keys_, 0, sizeof(keys_));
  keyCount_ = 0;
  memset(mouseOwners_, 0, sizeof(mouseOwners_));
  pendingVertical_ = 0;
  pendingHorizontal_ = 0;
  markIfChanged(beforeKb, beforeMouse);
}

void InputState::acquire(uint8_t pedal, const Action& a) {
  if (pedal >= 8) return;
  const uint8_t bit = static_cast<uint8_t>(1u << pedal);
  const KeyboardReport beforeKb = keyboardReport();
  const uint8_t beforeMouse = mouseButtons();

  if (a.type == ActionType::Keyboard) {
    uint8_t mods = a.modifiers;
    if (hid::isModifierUsage(a.key)) {
      mods |= hid::modifierBitForUsage(a.key);
    } else if (a.key != hid::kKeyNone) {
      uint8_t i = 0;
      while (i < keyCount_ && keys_[i].usage != a.key) ++i;
      if (i < keyCount_) {
        keys_[i].owners |= bit;
      } else if (keyCount_ < hid::kMaxReportKeys) {
        keys_[keyCount_++] = KeySlot{a.key, bit};
      }
      // else: rollover. Cannot happen with 3 pedals x 1 key each; ignored.
    }
    for (uint8_t m = 0; m < 8; ++m)
      if (mods & (1u << m)) modifierOwners_[m] |= bit;
  } else if (a.type == ActionType::MouseButton) {
    for (uint8_t b = 0; b < hid::kMouseButtonCount; ++b)
      if (a.mouseButton & (1u << b)) mouseOwners_[b] |= bit;
  }
  markIfChanged(beforeKb, beforeMouse);
}

void InputState::releasePedal(uint8_t pedal) {
  if (pedal >= 8) return;
  const uint8_t keep = static_cast<uint8_t>(~(1u << pedal));
  const KeyboardReport beforeKb = keyboardReport();
  const uint8_t beforeMouse = mouseButtons();

  for (uint8_t m = 0; m < 8; ++m) modifierOwners_[m] &= keep;
  uint8_t out = 0;
  for (uint8_t i = 0; i < keyCount_; ++i) {
    keys_[i].owners &= keep;
    if (keys_[i].owners) keys_[out++] = keys_[i];  // compact, keep order
  }
  for (uint8_t i = out; i < keyCount_; ++i) keys_[i] = KeySlot{0, 0};
  keyCount_ = out;
  for (uint8_t b = 0; b < hid::kMouseButtonCount; ++b) mouseOwners_[b] &= keep;

  markIfChanged(beforeKb, beforeMouse);
}

void InputState::addScroll(int8_t vertical, int8_t horizontal) {
  pendingVertical_ = clampScroll(static_cast<int16_t>(pendingVertical_ + vertical));
  pendingHorizontal_ = clampScroll(static_cast<int16_t>(pendingHorizontal_ + horizontal));
}

bool InputState::takeScroll(int8_t& vertical, int8_t& horizontal) {
  if (pendingVertical_ == 0 && pendingHorizontal_ == 0) return false;
  vertical = static_cast<int8_t>(pendingVertical_);
  horizontal = static_cast<int8_t>(pendingHorizontal_);
  pendingVertical_ = 0;
  pendingHorizontal_ = 0;
  return true;
}

KeyboardReport InputState::keyboardReport() const {
  KeyboardReport r;
  r.modifiers = 0;
  for (uint8_t m = 0; m < 8; ++m)
    if (modifierOwners_[m]) r.modifiers |= static_cast<uint8_t>(1u << m);
  for (uint8_t i = 0; i < hid::kMaxReportKeys; ++i)
    r.keys[i] = i < keyCount_ ? keys_[i].usage : 0;
  return r;
}

uint8_t InputState::mouseButtons() const {
  uint8_t b = 0;
  for (uint8_t i = 0; i < hid::kMouseButtonCount; ++i)
    if (mouseOwners_[i]) b |= static_cast<uint8_t>(1u << i);
  return b;
}

bool InputState::consumeKeyboardChanged() {
  const bool c = keyboardChanged_;
  keyboardChanged_ = false;
  return c;
}

bool InputState::consumeMouseButtonsChanged() {
  const bool c = mouseChanged_;
  mouseChanged_ = false;
  return c;
}

void InputState::markIfChanged(const KeyboardReport& beforeKb, uint8_t beforeMouse) {
  const KeyboardReport now = keyboardReport();
  if (memcmp(&now, &beforeKb, sizeof(now)) != 0) keyboardChanged_ = true;
  if (mouseButtons() != beforeMouse) mouseChanged_ = true;
}

}  // namespace footpedal
