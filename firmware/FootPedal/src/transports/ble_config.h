// Configuration protocol over BLE: a custom GATT service carrying the same
// frames as the USB serial channel (one frame per write / notification, no
// COBS). Both characteristics require an encrypted link, so only a bonded host
// can read or change settings over the air.
//
//   Service   29500001-f640-4b49-a5af-94a62380ec9d
//   Request   29500002-...  write (encrypted)       host -> device
//   Response  29500003-...  notify (encrypted)      device -> host
#pragma once
#include <stdint.h>
#include "../protocol/config_protocol.h"
#include "ble_hid.h"

namespace footpedal {

// Largest frame over BLE: 8-byte header/CRC + 56-byte payload. Needs an ATT
// MTU of at least 67 (macOS/Windows/Linux negotiate far more; the firmware
// offers 247).
constexpr uint16_t kBleConfigMaxPayload = 56;
constexpr uint16_t kBleConfigMaxFrame = kFrameOverhead + kBleConfigMaxPayload;

class BleConfigService {
 public:
  // Requests are served only while `link` reports a trusted computer (see
  // pairing_policy.h); others are dropped unanswered.
  BleConfigService(ProtocolEngine& engine, BleHidTransport& link) : engine_(engine), link_(link) {}
  // Call after Bluefruit.begin() and before advertising starts.
  void begin();
  // Call every loop: handles a received request and notifies the response.
  void service(uint32_t nowMs);
  // For the scan response (128-bit UUIDs don't fit the advertising packet).
  void addToScanResponse();

 private:
  ProtocolEngine& engine_;
  BleHidTransport& link_;
};

}  // namespace footpedal
