// USB HID keyboard + mouse transport on the bundled Adafruit TinyUSB.
//
// The Seeed nRF52 core builds TinyUSB with CFG_TUD_HID = 1 (one HID
// interface), so keyboard and mouse share one HID interface and are told apart
// by report ID. Report ID 3 is reserved for the vendor configuration channel
// (Milestone 7). The CDC serial port stays available for diagnostics.
#pragma once
#include <stdint.h>
#include "hid_transport.h"

namespace footpedal {

constexpr uint8_t kUsbReportIdKeyboard = 1;
constexpr uint8_t kUsbReportIdMouse = 2;
// constexpr uint8_t kUsbReportIdConfig = 3;  // Milestone 7

class UsbHidTransport : public HidTransport {
 public:
  // Call first thing in setup(). Forces re-enumeration if the host already
  // enumerated the device before the HID interface was added.
  void begin();
  // A host has enumerated and configured the device (not just VBUS power).
  bool hostMounted();
  bool ready() override;
  bool sendKeyboard(const KeyboardReport& report) override;
  bool sendMouse(uint8_t buttons, int8_t wheel, int8_t pan) override;
  // Remote wakeup for a sleeping (suspended) computer, at most once a second.
  // Works only if the computer allowed wake-up for this device.
  void requestWake() override;
};

}  // namespace footpedal
