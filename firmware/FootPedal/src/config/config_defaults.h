#pragma once
#include "config_types.h"

namespace footpedal {
// Pedal 1 = Left Shift, Pedal 2 = Left Ctrl, Pedal 3 = Left Alt/Option.
DeviceConfig defaultConfig();
// Hardware bring-up mapping covering one of each action type:
// Pedal 1 = Left Shift, Pedal 2 = left mouse button, Pedal 3 = scroll down 3.
DeviceConfig hardwareTestConfig();
}
