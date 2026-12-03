#pragma once
#include <stdint.h>
#include "config_types.h"

namespace footpedal {

enum class ConfigError : uint8_t {
  Ok = 0,
  BadSchemaVersion,
  UnknownActionType,
  EmptyKeyboardAction,   // no modifiers and no key
  UnsupportedKey,
  BadMouseButton,        // zero, several bits, or unknown button
  BadScroll,             // both axes zero, or outside +/-kMaxScrollSteps
  UnusedFieldsNotZero,   // fields that do not belong to the action type
};

struct ValidationResult {
  ConfigError error;
  uint8_t pedalIndex;  // meaningful when error != Ok and the error is per-pedal
  bool ok() const { return error == ConfigError::Ok; }
};

ConfigError validateAction(const Action& a);
ValidationResult validateConfig(const DeviceConfig& c);
const char* configErrorName(ConfigError e);

}  // namespace footpedal
