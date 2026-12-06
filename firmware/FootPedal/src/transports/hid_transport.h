// Interface a keyboard/mouse transport (USB now, BLE later) implements.
// Arduino-free so the output manager can be tested on the host.
#pragma once
#include <stdint.h>
#include "../output/input_state.h"

namespace footpedal {

class HidTransport {
 public:
  virtual ~HidTransport() {}
  // Host is connected and the transport can accept a report right now.
  virtual bool ready() = 0;
  // Each returns true if the report was queued for the host.
  virtual bool sendKeyboard(const KeyboardReport& report) = 0;
  // Relative mouse report: buttons are absolute state; wheel/pan are one-shot deltas.
  virtual bool sendMouse(uint8_t buttons, int8_t wheel, int8_t pan) = 0;
  // A press is waiting but the transport is not ready (e.g. the computer is
  // asleep). Transports that can wake the host do so here; rate limiting is
  // theirs. Default: nothing.
  virtual void requestWake() {}
};

}  // namespace footpedal
