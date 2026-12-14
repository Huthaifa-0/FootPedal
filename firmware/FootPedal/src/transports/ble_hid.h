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
  // Setup order (all in setup(), after the USB transport's begin()):
  //   beginStack()        Bluefruit + Device Information service
  //   <other services>    e.g. the configuration service
  //   beginHid()          HID service
  //   startAdvertising()
  // Keep the attribute table order stable between firmware versions: hosts
  // cache it for bonded devices (see docs/CONFIGURATION_PROTOCOL.md, 1.2).
  void beginStack(const char* firmwareRevision);
  void beginHid();
  void startAdvertising();
  // Call every loop: keeps advertising in step with the pairing window and
  // sends a GATT Service Changed indication to known computers that last saw
  // an older service layout.
  void service(uint32_t nowMs);

  // Pairing window (see pairing_policy.h). Returns its length in seconds.
  uint16_t openPairingWindow(uint32_t nowMs);
  uint16_t pairingSecondsLeft(uint32_t nowMs);
  // True if no computer has ever been paired (bond store empty).
  bool noBondsStored();
  // The connected computer is a known one, or was paired during the window.
  bool trusted();
  // A TRUSTED host is connected over an encrypted link. Only then are
  // keystrokes sent (reports before encryption are dropped by the host, and an
  // unapproved pairing must never receive input).
  bool hostReady();
  bool connected();
  // Power switch: off disconnects, stops advertising and keeps it stopped;
  // on starts advertising again (bonded computers reconnect by themselves).
  void setEnabled(bool on);
  bool enabled() const;
  bool bonded();
  // Forget all bonded hosts. Hosts must pair again afterwards.
  void clearBonds();

  bool ready() override { return hostReady(); }
  bool sendKeyboard(const KeyboardReport& report) override;
  bool sendMouse(uint8_t buttons, int8_t wheel, int8_t pan) override;
};

}  // namespace footpedal
