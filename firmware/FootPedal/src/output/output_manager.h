// Sends the logical input state to exactly one active transport.
//
// State-based: it compares what the host was last told with the current
// InputState and sends only differences, so it never repeats key-downs and a
// report that could not be sent is retried on the next update().
//
// One report per update(): keyboard first (so a modifier lands before a
// click), then mouse. Keyboard and mouse share one USB HID endpoint on this
// core, and the transport is busy for one poll interval after each send.
#pragma once
#include <stdint.h>
#include "input_state.h"
#include "../transports/hid_transport.h"

namespace footpedal {

class OutputManager {
 public:
  explicit OutputManager(InputState& state);

  // Switch transports (safe-switch sequence): best-effort neutral reports on
  // the old one, clear all held state, then start the new one with neutral
  // reports. nullptr means "no transport".
  void setTransport(HidTransport* transport);
  HidTransport* transport() const { return transport_; }

  // The transport's host disappeared abruptly (e.g. USB unplugged): clear all
  // held state and drop pending scroll. When the host comes back it first gets
  // neutral reports. Pedals still physically held are NOT re-pressed; the user
  // presses again.
  void transportLost();

  // Test mode: pedals keep being tracked (the configurator shows them) but
  // nothing is sent to the computer. Entering sends all-released first so no
  // key stays down; leaving starts from neutral and does not re-press pedals
  // that happen to be held, nor deliver scrolling made while testing.
  void setSuppressed(bool on);
  bool suppressed() const { return suppressed_; }

  // Call every loop iteration.
  void update();

 private:
  void resetSession();

  InputState& state_;
  HidTransport* transport_;
  KeyboardReport sentKeyboard_;
  uint8_t sentButtons_;
  bool keyboardResync_;
  bool mouseResync_;
  int16_t pendingWheel_;
  int16_t pendingPan_;
  bool suppressed_ = false;
};

}  // namespace footpedal
