#include "config_validation.h"
#include "../actions/hid_codes.h"

namespace footpedal {

namespace {
bool inScrollRange(int8_t v) { return v >= -kMaxScrollSteps && v <= kMaxScrollSteps; }
bool singleBit(uint8_t v) { return v != 0 && (v & (v - 1)) == 0; }
}

ConfigError validateAction(const Action& a) {
  switch (a.type) {
    case ActionType::None:
      if (a.modifiers || a.key || a.mouseButton || a.scrollVertical || a.scrollHorizontal)
        return ConfigError::UnusedFieldsNotZero;
      return ConfigError::Ok;

    case ActionType::Keyboard:
      if (a.mouseButton || a.scrollVertical || a.scrollHorizontal)
        return ConfigError::UnusedFieldsNotZero;
      if (a.key == hid::kKeyNone && a.modifiers == 0) return ConfigError::EmptyKeyboardAction;
      if (a.key != hid::kKeyNone && !hid::isSupportedKey(a.key)) return ConfigError::UnsupportedKey;
      return ConfigError::Ok;

    case ActionType::MouseButton:
      if (a.modifiers || a.key || a.scrollVertical || a.scrollHorizontal)
        return ConfigError::UnusedFieldsNotZero;
      if (!singleBit(a.mouseButton) || (a.mouseButton & ~hid::kMouseAllButtons))
        return ConfigError::BadMouseButton;
      return ConfigError::Ok;

    case ActionType::Scroll:
      if (a.modifiers || a.key || a.mouseButton) return ConfigError::UnusedFieldsNotZero;
      if ((a.scrollVertical == 0 && a.scrollHorizontal == 0) ||
          !inScrollRange(a.scrollVertical) || !inScrollRange(a.scrollHorizontal))
        return ConfigError::BadScroll;
      return ConfigError::Ok;
  }
  return ConfigError::UnknownActionType;
}

ValidationResult validateConfig(const DeviceConfig& c) {
  if (c.schemaVersion != kConfigSchemaVersion) return ValidationResult{ConfigError::BadSchemaVersion, 0};
  // Disabled pedals are validated too, so a stored config is always well-formed.
  for (uint8_t i = 0; i < kPedalCount; ++i) {
    const ConfigError e = validateAction(c.pedals[i].action);
    if (e != ConfigError::Ok) return ValidationResult{e, i};
  }
  return ValidationResult{ConfigError::Ok, 0};
}

const char* configErrorName(ConfigError e) {
  switch (e) {
    case ConfigError::Ok: return "OK";
    case ConfigError::BadSchemaVersion: return "BAD_SCHEMA_VERSION";
    case ConfigError::UnknownActionType: return "UNKNOWN_ACTION_TYPE";
    case ConfigError::EmptyKeyboardAction: return "EMPTY_KEYBOARD_ACTION";
    case ConfigError::UnsupportedKey: return "UNSUPPORTED_KEY";
    case ConfigError::BadMouseButton: return "BAD_MOUSE_BUTTON";
    case ConfigError::BadScroll: return "BAD_SCROLL";
    case ConfigError::UnusedFieldsNotZero: return "UNUSED_FIELDS_NOT_ZERO";
  }
  return "UNKNOWN";
}

}  // namespace footpedal
