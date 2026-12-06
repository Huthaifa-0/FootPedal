#include "output_manager.h"
#include <string.h>

namespace footpedal {

namespace {
int16_t clamp127(int32_t v) { return static_cast<int16_t>(v > 127 ? 127 : (v < -127 ? -127 : v)); }
const KeyboardReport kNeutralKeyboard = {0, {0, 0, 0, 0, 0, 0}};
}

OutputManager::OutputManager(InputState& state) : state_(state), transport_(nullptr) {
  resetSession();
}

void OutputManager::resetSession() {
  sentKeyboard_ = kNeutralKeyboard;
  sentButtons_ = 0;
  keyboardResync_ = true;  // first report on a (re)started session is neutral
  mouseResync_ = true;
  pendingWheel_ = 0;
  pendingPan_ = 0;
}

void OutputManager::setTransport(HidTransport* transport) {
  if (transport == transport_) return;
  // 1-2. Best-effort "all released" on the old transport, if it can still take it.
  if (transport_ && transport_->ready()) {
    transport_->sendKeyboard(kNeutralKeyboard);
    if (transport_->ready()) transport_->sendMouse(0, 0, 0);
  }
  // 3. Clear all held state. 4-5. Activate the new one, starting neutral.
  state_.clearAll();
  transport_ = transport;
  resetSession();
}

void OutputManager::setSuppressed(bool on) {
  if (on == suppressed_) return;
  if (on && transport_ && transport_->ready()) {
    transport_->sendKeyboard(kNeutralKeyboard);
    if (transport_->ready()) transport_->sendMouse(0, 0, 0);
  }
  state_.clearAll();
  resetSession();
  suppressed_ = on;
}

void OutputManager::transportLost() {
  state_.clearAll();
  resetSession();
}

void OutputManager::update() {
  int8_t v = 0, h = 0;
  if (suppressed_) {
    state_.takeScroll(v, h);  // test mode: discard, never deliver later
    return;
  }
  if (state_.takeScroll(v, h)) {
    pendingWheel_ = clamp127(static_cast<int32_t>(pendingWheel_) + v);
    pendingPan_ = clamp127(static_cast<int32_t>(pendingPan_) + h);
  }
  if (!transport_) return;
  if (!transport_->ready()) {
    // Wake a sleeping host only for activity (a press or scroll), never for
    // releases or the neutral reports that start a session.
    const KeyboardReport kb = state_.keyboardReport();
    const bool keyDown = kb.modifiers != 0 || kb.keys[0] != 0;
    if ((keyDown && memcmp(&kb, &sentKeyboard_, sizeof(kb)) != 0) ||
        (state_.mouseButtons() & ~sentButtons_) != 0 || pendingWheel_ || pendingPan_)
      transport_->requestWake();
    return;
  }

  const KeyboardReport kb = state_.keyboardReport();
  if (keyboardResync_ || memcmp(&kb, &sentKeyboard_, sizeof(kb)) != 0) {
    if (transport_->sendKeyboard(kb)) {
      sentKeyboard_ = kb;
      keyboardResync_ = false;
    }
    return;  // one report per update; mouse goes next time
  }

  const uint8_t buttons = state_.mouseButtons();
  if (mouseResync_ || buttons != sentButtons_ || pendingWheel_ || pendingPan_) {
    const int8_t wheel = static_cast<int8_t>(pendingWheel_);
    const int8_t pan = static_cast<int8_t>(pendingPan_);
    if (transport_->sendMouse(buttons, wheel, pan)) {
      sentButtons_ = buttons;
      mouseResync_ = false;
      pendingWheel_ = 0;
      pendingPan_ = 0;
    }
  }
}

}  // namespace footpedal
