// Which Bluetooth computers the FootPedal trusts. Arduino-free.
//
// New pairings are accepted only while the pairing window is open (opened by
// holding pedals 1 and 3 at power-up, by the configurator's
// OPEN_PAIRING_WINDOW command, or automatically at power-up when no computer
// has been paired yet). Outside the window a new pairing is rejected: the
// firmware forgets the bond and disconnects. Computers bonded earlier
// reconnect at any time.
//
// A link is TRUSTED only when it is encrypted and either
//   - no new pairing happened on this connection (a known computer
//     re-encrypted with its stored keys), or
//   - a new pairing happened while the window was open.
// Only a trusted link receives keystrokes or may use the configuration
// service. The decision is driven by the raw BLE events, in the order the
// stack processes them, so there is no moment where a fresh, unapproved
// pairing counts as trusted.
#pragma once
#include <stdint.h>

namespace footpedal {

constexpr uint32_t kPairingWindowMs = 120000;  // 2 minutes

enum class PairingOutcome : uint8_t {
  None,     // pairing failed: nothing to keep or remove
  Accept,   // keep the bond; the window closes
  Reject,   // forget the new bond and disconnect
};

class PairingPolicy {
 public:
  explicit PairingPolicy(uint32_t windowMs = kPairingWindowMs) : windowMs_(windowMs) {}

  // --- Window ---
  void openWindow(uint32_t nowMs);
  void closeWindow() { open_ = false; }
  // Also expires the window when its time is up.
  bool windowOpen(uint32_t nowMs);
  uint16_t secondsLeft(uint32_t nowMs);

  // --- One connection (the device allows one BLE host at a time) ---
  void onConnected();
  void onPairingStarted();                                   // SEC_PARAMS_REQUEST
  PairingOutcome onPairingFinished(bool success, uint32_t nowMs);  // AUTH_STATUS
  void onEncrypted();                                        // CONN_SEC_UPDATE (level >= 2)
  void onDisconnected();
  bool trusted() const;

 private:
  uint32_t windowMs_;
  bool open_ = false;
  uint32_t openedAtMs_ = 0;

  bool connected_ = false;
  bool encrypted_ = false;
  bool pairingOnThisLink_ = false;
  bool pairingAccepted_ = false;
};

}  // namespace footpedal
