#include "connection_manager.h"

namespace footpedal {

const char* activeTransportName(ActiveTransport t) {
  switch (t) {
    case ActiveTransport::Usb: return "USB";
    case ActiveTransport::Ble: return "BLE";
    case ActiveTransport::None: break;
  }
  return "none";
}

ActiveTransport ConnectionManager::update(uint32_t nowMs, bool usbHostMounted, bool bleHostReady) {
  if (usbHostMounted) {
    if (!usbSeen_) {
      usbSeen_ = true;
      usbSinceMs_ = nowMs;
    }
  } else {
    usbSeen_ = false;
  }
  const bool usbSettled =
      usbSeen_ && static_cast<uint32_t>(nowMs - usbSinceMs_) >= usbSettleMs_;

  if (usbSettled) {
    active_ = ActiveTransport::Usb;
  } else {
    active_ = bleHostReady ? ActiveTransport::Ble : ActiveTransport::None;
  }
  return active_;
}

}  // namespace footpedal
