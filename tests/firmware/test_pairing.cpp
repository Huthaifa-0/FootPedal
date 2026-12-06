// Host unit tests: Bluetooth pairing window and trust decisions.
#include <cstdint>
#include "test_common.h"
#include "../../firmware/FootPedal/src/transports/pairing_policy.h"

using namespace footpedal;
typedef PairingOutcome O;

static void window_opens_expires_and_counts_down() {
  PairingPolicy p(120000);
  CHECK(!p.windowOpen(0));
  p.openWindow(1000);
  CHECK(p.windowOpen(1000) && p.secondsLeft(1000) == 120);
  CHECK(p.windowOpen(120999) && p.secondsLeft(120999) == 1);
  CHECK(!p.windowOpen(121000) && p.secondsLeft(121000) == 0);
  p.openWindow(200000);
  p.closeWindow();
  CHECK(!p.windowOpen(200001));
}

static void window_survives_timer_wrap() {
  PairingPolicy p(120000);
  p.openWindow(0xFFFFFF00u);
  CHECK(p.windowOpen(0x00000100u) && !p.windowOpen(0xFFFFFF00u + 120000u));
}

static void known_computer_reconnecting_is_trusted() {
  PairingPolicy p;                    // window closed
  p.onConnected();
  CHECK(!p.trusted());                // not encrypted yet
  p.onEncrypted();                    // stored keys, no new pairing
  CHECK(p.trusted());
  p.onDisconnected();
  CHECK(!p.trusted());
}

static void new_pairing_inside_window_is_accepted_and_closes_it() {
  PairingPolicy p;
  p.openWindow(0);
  p.onConnected();
  p.onPairingStarted();
  p.onEncrypted();                    // encryption reported before pairing finishes
  CHECK(!p.trusted());                // never trusted in between
  CHECK(p.onPairingFinished(true, 5000) == O::Accept);
  CHECK(p.trusted() && !p.windowOpen(5000));
}

static void new_pairing_outside_window_is_rejected_whatever_the_order() {
  PairingPolicy a;                    // order 1: encrypted, then finished
  a.onConnected(); a.onPairingStarted(); a.onEncrypted();
  CHECK(!a.trusted());
  CHECK(a.onPairingFinished(true, 0) == O::Reject && !a.trusted());

  PairingPolicy b;                    // order 2: finished, then encrypted
  b.onConnected(); b.onPairingStarted();
  CHECK(b.onPairingFinished(true, 0) == O::Reject);
  b.onEncrypted();
  CHECK(!b.trusted());
}

static void window_expiring_during_pairing_rejects() {
  PairingPolicy p(120000);
  p.openWindow(0);
  p.onConnected(); p.onPairingStarted();
  CHECK(p.onPairingFinished(true, 120000) == O::Reject && !p.trusted());
}

static void failed_pairing_changes_nothing() {
  PairingPolicy p;
  p.openWindow(0);
  p.onConnected(); p.onPairingStarted();
  CHECK(p.onPairingFinished(false, 10) == O::None && !p.trusted());
  CHECK(p.windowOpen(10));            // still open for another attempt
}

static void trust_does_not_leak_into_the_next_connection() {
  PairingPolicy p;
  p.openWindow(0);
  p.onConnected(); p.onPairingStarted(); p.onPairingFinished(true, 1); p.onEncrypted();
  CHECK(p.trusted());
  p.onDisconnected();
  p.onConnected();                    // an unknown device, window now closed
  p.onPairingStarted();
  CHECK(p.onPairingFinished(true, 2) == O::Reject);
  p.onEncrypted();
  CHECK(!p.trusted());
}

int main() {
  RUN(window_opens_expires_and_counts_down);
  RUN(window_survives_timer_wrap);
  RUN(known_computer_reconnecting_is_trusted);
  RUN(new_pairing_inside_window_is_accepted_and_closes_it);
  RUN(new_pairing_outside_window_is_rejected_whatever_the_order);
  RUN(window_expiring_during_pairing_rejects);
  RUN(failed_pairing_changes_nothing);
  RUN(trust_does_not_leak_into_the_next_connection);
  FINISH("pairing");
}
