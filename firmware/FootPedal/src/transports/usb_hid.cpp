#include "usb_hid.h"
#include <Arduino.h>
#include <Adafruit_TinyUSB.h>

namespace footpedal {

namespace {

const uint8_t kReportDescriptor[] = {
    TUD_HID_REPORT_DESC_KEYBOARD(HID_REPORT_ID(kUsbReportIdKeyboard)),
    TUD_HID_REPORT_DESC_MOUSE(HID_REPORT_ID(kUsbReportIdMouse)),
};

Adafruit_USBD_HID usbHid;

}  // namespace

void UsbHidTransport::begin() {
  TinyUSBDevice.setProductDescriptor("FootPedal");
  usbHid.setPollInterval(1);  // ms; full-speed USB allows 1
  usbHid.setReportDescriptor(kReportDescriptor, sizeof(kReportDescriptor));
  usbHid.begin();

  // Interfaces added after enumeration only appear after re-enumeration.
  if (TinyUSBDevice.mounted()) {
    TinyUSBDevice.detach();
    delay(10);
    TinyUSBDevice.attach();
  }
}

bool UsbHidTransport::hostMounted() { return TinyUSBDevice.mounted(); }

bool UsbHidTransport::ready() {
  // Suspended host (sleeping computer): hold reports until it resumes.
  return TinyUSBDevice.mounted() && !TinyUSBDevice.suspended() && usbHid.ready();
}

void UsbHidTransport::requestWake() {
  static uint32_t lastWakeMs = 0;
  if (!TinyUSBDevice.mounted() || !TinyUSBDevice.suspended()) return;
  const uint32_t now = millis();
  if (lastWakeMs != 0 && now - lastWakeMs < 1000) return;
  lastWakeMs = now == 0 ? 1 : now;
  TinyUSBDevice.remoteWakeup();
}

bool UsbHidTransport::sendKeyboard(const KeyboardReport& report) {
  uint8_t keys[hid::kMaxReportKeys];
  for (uint8_t i = 0; i < hid::kMaxReportKeys; ++i) keys[i] = report.keys[i];
  return usbHid.keyboardReport(kUsbReportIdKeyboard, report.modifiers, keys);
}

bool UsbHidTransport::sendMouse(uint8_t buttons, int8_t wheel, int8_t pan) {
  return usbHid.mouseReport(kUsbReportIdMouse, buttons, 0, 0, wheel, pan);
}

}  // namespace footpedal
