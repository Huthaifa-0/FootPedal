// BLE HID (HOGP) keyboard + mouse transport on the bundled Bluefruit52Lib
// 0.21.0 (adopted after the Milestone 4 spike, see docs/BLE_SPIKE.md).
//
// Advertises as "FootPedal" (HID keyboard appearance) and restarts advertising
// after every disconnect. Pairing is Just Works with bonding; bonds live in
// InternalFS and survive reflashing.
#pragma once
#include <stdint.h>
#include "hid_transport.h"

namespace footpedal {

class BleHidTransport : public HidTransport {
 public:
  // Call in setup() after the USB transport's begin().
  void begin(const char* firmwareRevision);
  // A host is connected and the link is encrypted (reports sent before
  // encryption would be dropped by the host).
  bool hostReady();
  bool connected();
  bool bonded();
  // Forget all bonded hosts. Hosts must pair again afterwards.
  void clearBonds();

  bool ready() override { return hostReady(); }
  bool sendKeyboard(const KeyboardReport& report) override;
  bool sendMouse(uint8_t buttons, int8_t wheel, int8_t pan) override;
};

}  // namespace footpedal
