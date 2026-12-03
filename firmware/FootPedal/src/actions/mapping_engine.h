// Turns debounced pedal transitions into logical input-state changes.
// Knows nothing about USB or BLE.
#pragma once
#include "../config/config_types.h"
#include "../inputs/pedal_input.h"
#include "../output/input_state.h"

namespace footpedal {

class MappingEngine {
 public:
  explicit MappingEngine(InputState& state) : state_(state) {}

  // Copy of an already-validated config. Safe while pedals are held: releases
  // are ownership-based, so a held pedal releases what it actually acquired.
  void setConfig(const DeviceConfig& config) { config_ = config; }
  const DeviceConfig& config() const { return config_; }

  // Releases are applied before presses within one poll.
  void apply(const PedalTransitions& t);

 private:
  InputState& state_;
  DeviceConfig config_{};
};

}  // namespace footpedal
