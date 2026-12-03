#include "config_defaults.h"
#include "../actions/hid_codes.h"

namespace footpedal {

DeviceConfig defaultConfig() {
  DeviceConfig c;
  c.schemaVersion = kConfigSchemaVersion;
  c.pedals[0] = PedalMapping{true, keyAction(hid::kKeyLeftShift)};
  c.pedals[1] = PedalMapping{true, keyAction(hid::kKeyLeftCtrl)};
  c.pedals[2] = PedalMapping{true, keyAction(hid::kKeyLeftAlt)};
  return c;
}

DeviceConfig hardwareTestConfig() {
  DeviceConfig c;
  c.schemaVersion = kConfigSchemaVersion;
  c.pedals[0] = PedalMapping{true, keyAction(hid::kKeyLeftShift)};
  c.pedals[1] = PedalMapping{true, mouseButtonAction(hid::kMouseLeft)};
  c.pedals[2] = PedalMapping{true, scrollAction(-3)};  // negative = down
  return c;
}

}  // namespace footpedal
