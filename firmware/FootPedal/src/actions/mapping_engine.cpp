#include "mapping_engine.h"

namespace footpedal {

void MappingEngine::apply(const PedalTransitions& t) {
  if (!t.any()) return;

  // Releases first: ownership-based, independent of the current config.
  for (uint8_t i = 0; i < kPedalCount; ++i)
    if (t.releasedMask & (1u << i)) state_.releasePedal(i);

  for (uint8_t i = 0; i < kPedalCount; ++i) {
    if (!(t.pressedMask & (1u << i))) continue;
    const PedalMapping& m = config_.pedals[i];
    if (!m.enabled) continue;
    switch (m.action.type) {
      case ActionType::Keyboard:
      case ActionType::MouseButton:
        state_.acquire(i, m.action);
        break;
      case ActionType::Scroll:
        state_.addScroll(m.action.scrollVertical, m.action.scrollHorizontal);
        break;
      case ActionType::None:
      default:
        break;
    }
  }
}

}  // namespace footpedal
