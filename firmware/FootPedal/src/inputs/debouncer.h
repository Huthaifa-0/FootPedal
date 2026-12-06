// Hardware-independent switch debouncer. Does not include Arduino.h so it can
// be unit-tested on the host (see tests/firmware/).
#pragma once
#include <stdint.h>

namespace footpedal {

enum class PedalEvent : uint8_t { None, Pressed, Released };

// Accepts a new state only after the raw reading has stayed the same for
// `intervalMs`. Elapsed time uses unsigned subtraction, so it stays correct
// when the millisecond counter wraps around.
class Debouncer {
 public:
  explicit Debouncer(uint16_t intervalMs = 20) : intervalMs_(intervalMs) {}

  // `pressedAtStart`: the raw reading at power-up. A pedal already down then
  // (a held foot, or a jammed or shorted switch) is ignored until it has been
  // released once, so it can never hold a key down from the moment the device
  // starts. Neither that press nor its release is reported.
  void reset(uint32_t nowMs, bool pressedAtStart = false) {
    stable_ = pressedAtStart;
    lastRaw_ = pressedAtStart;
    ignoreUntilRelease_ = pressedAtStart;
    lastChangeMs_ = nowMs;
  }

  // Feed one raw sample (true = pressed). Returns an event on the sample where
  // the debounced state changes, otherwise PedalEvent::None.
  PedalEvent update(bool rawPressed, uint32_t nowMs) {
    if (rawPressed != lastRaw_) {
      lastRaw_ = rawPressed;
      lastChangeMs_ = nowMs;
      return PedalEvent::None;
    }
    if (rawPressed != stable_ &&
        static_cast<uint32_t>(nowMs - lastChangeMs_) >= intervalMs_) {
      stable_ = rawPressed;
      if (ignoreUntilRelease_) {
        if (!stable_) ignoreUntilRelease_ = false;  // released: armed from now on
        return PedalEvent::None;
      }
      return stable_ ? PedalEvent::Pressed : PedalEvent::Released;
    }
    return PedalEvent::None;
  }

  bool pressed() const { return stable_ && !ignoreUntilRelease_; }
  bool ignoredSinceStartup() const { return ignoreUntilRelease_; }
  uint16_t intervalMs() const { return intervalMs_; }

 private:
  uint16_t intervalMs_;
  bool stable_ = false;
  bool lastRaw_ = false;
  bool ignoreUntilRelease_ = false;
  uint32_t lastChangeMs_ = 0;
};

}  // namespace footpedal
