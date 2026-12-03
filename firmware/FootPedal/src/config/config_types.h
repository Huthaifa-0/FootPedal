// On-device configuration (logical form). Storage encoding comes in Milestone 6.
#pragma once
#include <stdint.h>
#include "../actions/action_types.h"
#include "../inputs/pedal_input.h"  // kPedalCount (header is Arduino-free)

namespace footpedal {

constexpr uint8_t kConfigSchemaVersion = 1;
constexpr int8_t kMaxScrollSteps = 10;  // per press, per axis

struct PedalMapping {
  bool enabled;
  Action action;
};

// Room for future fields (profiles, per-pedal options) goes here, guarded by
// schemaVersion.
struct DeviceConfig {
  uint8_t schemaVersion;
  PedalMapping pedals[kPedalCount];  // index 0 = pedal 1 (D0)
};

}  // namespace footpedal
