#include "pairing_policy.h"

namespace footpedal {

void PairingPolicy::openWindow(uint32_t nowMs) {
  open_ = true;
  openedAtMs_ = nowMs;
}

bool PairingPolicy::windowOpen(uint32_t nowMs) {
  if (open_ && static_cast<uint32_t>(nowMs - openedAtMs_) >= windowMs_) open_ = false;
  return open_;
}

uint16_t PairingPolicy::secondsLeft(uint32_t nowMs) {
  if (!windowOpen(nowMs)) return 0;
  const uint32_t left = windowMs_ - static_cast<uint32_t>(nowMs - openedAtMs_);
  return static_cast<uint16_t>((left + 999) / 1000);
}

void PairingPolicy::onConnected() {
  connected_ = true;
  encrypted_ = false;
  pairingOnThisLink_ = false;
  pairingAccepted_ = false;
}

void PairingPolicy::onPairingStarted() {
  pairingOnThisLink_ = true;
  pairingAccepted_ = false;
}

PairingOutcome PairingPolicy::onPairingFinished(bool success, uint32_t nowMs) {
  pairingOnThisLink_ = true;
  if (!success) {
    pairingAccepted_ = false;
    return PairingOutcome::None;
  }
  if (windowOpen(nowMs)) {
    pairingAccepted_ = true;
    open_ = false;  // one new computer per window
    return PairingOutcome::Accept;
  }
  pairingAccepted_ = false;
  return PairingOutcome::Reject;
}

void PairingPolicy::onEncrypted() { encrypted_ = true; }

void PairingPolicy::onDisconnected() {
  connected_ = false;
  encrypted_ = false;
  pairingOnThisLink_ = false;
  pairingAccepted_ = false;
}

bool PairingPolicy::trusted() const {
  return connected_ && encrypted_ && (pairingOnThisLink_ ? pairingAccepted_ : true);
}

}  // namespace footpedal
