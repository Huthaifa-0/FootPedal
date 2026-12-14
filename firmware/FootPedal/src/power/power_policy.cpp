#include "power_policy.h"

namespace footpedal {

void PowerPolicy::begin(uint32_t nowMs, bool switchOnRaw) {
  stable_ = switchOnRaw;
  lastRaw_ = switchOnRaw;
  rawSinceMs_ = nowMs;
  idle_ = false;
  idleSinceMs_ = nowMs;
}

PowerDecision PowerPolicy::update(uint32_t nowMs, bool switchOnRaw, bool usbPowered) {
  if (switchOnRaw != lastRaw_) {
    lastRaw_ = switchOnRaw;
    rawSinceMs_ = nowMs;
  } else if (switchOnRaw != stable_ &&
             static_cast<uint32_t>(nowMs - rawSinceMs_) >= debounceMs_) {
    stable_ = switchOnRaw;
  }

  const bool idle = !stable_ && !usbPowered;
  if (idle && !idle_) idleSinceMs_ = nowMs;
  idle_ = idle;

  PowerDecision d;
  d.bluetoothAllowed = stable_;
  d.sleepNow = idle && static_cast<uint32_t>(nowMs - idleSinceMs_) >= graceMs_;
  return d;
}

}  // namespace footpedal
