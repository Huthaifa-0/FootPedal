// Chooses the single active output transport. Arduino-free.
//
// Policy (v1): USB has priority once a USB host has been mounted (enumerated
// and configured, not just VBUS power) continuously for `usbSettleMs`.
// Otherwise BLE, if a bonded host is connected and the link is encrypted.
// Otherwise none.
//
// Leaving a transport is immediate (its host is gone, so holding on gains
// nothing). Entering USB waits for the settle time so that a noisy insertion
// cannot flap between transports. Entering BLE is immediate: "secured" is
// already a stable, late signal.
#pragma once
#include <stdint.h>

namespace footpedal {

enum class ActiveTransport : uint8_t { None = 0, Usb = 1, Ble = 2 };

const char* activeTransportName(ActiveTransport t);

class ConnectionManager {
 public:
  explicit ConnectionManager(uint16_t usbSettleMs = 250) : usbSettleMs_(usbSettleMs) {}

  // Call every loop. Returns the transport that should be active now.
  ActiveTransport update(uint32_t nowMs, bool usbHostMounted, bool bleHostReady);
  ActiveTransport active() const { return active_; }

 private:
  uint16_t usbSettleMs_;
  bool usbSeen_ = false;
  uint32_t usbSinceMs_ = 0;
  ActiveTransport active_ = ActiveTransport::None;
};

}  // namespace footpedal
