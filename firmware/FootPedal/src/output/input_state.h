// Logical keyboard/mouse state with per-pedal ownership. Transport-independent.
//
// Every held key, modifier and mouse button records which pedals own it (a
// bitmask). It is reported as pressed while at least one owner remains, so
// releasing one pedal never releases something another pedal still holds.
#pragma once
#include <stdint.h>
#include "../actions/action_types.h"
#include "../actions/hid_codes.h"

namespace footpedal {

struct KeyboardReport {
  uint8_t modifiers;
  uint8_t keys[hid::kMaxReportKeys];  // unused slots are 0
};

class InputState {
 public:
  InputState();

  // Pedal `pedal` (0-based) starts holding the keys/modifiers/button of `a`.
  // Scroll and None actions are ignored here (see addScroll).
  void acquire(uint8_t pedal, const Action& a);
  // Drops everything `pedal` owns, whatever action it was acquired with.
  void releasePedal(uint8_t pedal);
  // Queue a discrete scroll step. Accumulates (clamped) until taken.
  void addScroll(int8_t vertical, int8_t horizontal);
  // Release everything and drop pending scroll (transport change, disconnect).
  void clearAll();

  KeyboardReport keyboardReport() const;
  uint8_t mouseButtons() const;
  // Returns true and the pending scroll if any is queued, then clears it.
  bool takeScroll(int8_t& vertical, int8_t& horizontal);

  // True once after the reported keyboard / mouse-button state changed.
  bool consumeKeyboardChanged();
  bool consumeMouseButtonsChanged();

  // Ownership introspection (tests/diagnostics).
  uint8_t heldKeyCount() const { return keyCount_; }

 private:
  struct KeySlot { uint8_t usage; uint8_t owners; };

  void markIfChanged(const KeyboardReport& beforeKb, uint8_t beforeMouse);

  uint8_t modifierOwners_[8];
  KeySlot keys_[hid::kMaxReportKeys];  // in acquisition order, compacted
  uint8_t keyCount_;
  uint8_t mouseOwners_[hid::kMouseButtonCount];
  int16_t pendingVertical_;
  int16_t pendingHorizontal_;
  bool keyboardChanged_;
  bool mouseChanged_;
};

}  // namespace footpedal
