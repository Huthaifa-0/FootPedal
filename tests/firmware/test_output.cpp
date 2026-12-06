// Host unit tests: OutputManager with a fake transport.
#include <cstdint>
#include <cstring>
#include <vector>
#include "test_common.h"
#include "../../firmware/FootPedal/src/actions/mapping_engine.h"
#include "../../firmware/FootPedal/src/output/output_manager.h"

using namespace footpedal;
namespace h = footpedal::hid;

struct Sent {
  bool keyboard;
  KeyboardReport kb;
  uint8_t buttons;
  int8_t wheel, pan;
};

class FakeTransport : public HidTransport {
 public:
  bool isReady = true;
  bool busyAfterSend = false;  // emulate one-report-per-poll-interval
  int failNext = 0;
  std::vector<Sent> log;

  int wakeRequests = 0;
  bool ready() override { return isReady; }
  void requestWake() override { ++wakeRequests; }
  bool sendKeyboard(const KeyboardReport& r) override {
    if (failNext > 0) { --failNext; return false; }
    Sent s{}; s.keyboard = true; s.kb = r; log.push_back(s);
    if (busyAfterSend) isReady = false;
    return true;
  }
  bool sendMouse(uint8_t b, int8_t w, int8_t p) override {
    if (failNext > 0) { --failNext; return false; }
    Sent s{}; s.keyboard = false; s.buttons = b; s.wheel = w; s.pan = p; log.push_back(s);
    if (busyAfterSend) isReady = false;
    return true;
  }
};

static bool neutralKb(const Sent& s) {
  if (!s.keyboard || s.kb.modifiers) return false;
  for (uint8_t k : s.kb.keys) if (k) return false;
  return true;
}
static bool neutralMouse(const Sent& s) { return !s.keyboard && !s.buttons && !s.wheel && !s.pan; }

static PedalTransitions press(uint8_t p) { PedalTransitions t; t.pressedMask = 1u << p; return t; }
static PedalTransitions release(uint8_t p) { PedalTransitions t; t.releasedMask = 1u << p; return t; }

static DeviceConfig cfg(Action a0, Action a1, Action a2) {
  DeviceConfig c; c.schemaVersion = kConfigSchemaVersion;
  c.pedals[0] = PedalMapping{true, a0};
  c.pedals[1] = PedalMapping{true, a1};
  c.pedals[2] = PedalMapping{true, a2};
  return c;
}

struct Rig {
  InputState s;
  MappingEngine e{s};
  OutputManager o{s};
  FakeTransport t;
  explicit Rig(const DeviceConfig& c) { e.setConfig(c); o.setTransport(&t); }
  void settle(int n = 5) { for (int i = 0; i < n; ++i) o.update(); }
};

static void starts_with_neutral_keyboard_then_mouse() {
  Rig r(cfg(keyAction(h::kKeyA), noAction(), noAction()));
  r.o.update();
  CHECK(r.t.log.size() == 1 && neutralKb(r.t.log[0]));
  r.o.update();
  CHECK(r.t.log.size() == 2 && neutralMouse(r.t.log[1]));
  r.settle(100);
  CHECK(r.t.log.size() == 2);  // nothing more while idle
}

static void key_press_and_release_sent_once_each() {
  Rig r(cfg(keyAction(h::kKeyA, h::kModLeftCtrl), noAction(), noAction()));
  r.settle(); r.t.log.clear();
  r.e.apply(press(0)); r.settle(100);
  CHECK(r.t.log.size() == 1 && r.t.log[0].keyboard &&
        r.t.log[0].kb.modifiers == h::kModLeftCtrl && r.t.log[0].kb.keys[0] == h::kKeyA);
  r.e.apply(release(0)); r.settle(100);
  CHECK(r.t.log.size() == 2 && neutralKb(r.t.log[1]));
}

static void waits_while_not_ready_then_sends_latest() {
  Rig r(cfg(keyAction(h::kKeyLeftShift), noAction(), noAction()));
  r.settle(); r.t.log.clear();
  r.t.isReady = false;
  r.e.apply(press(0)); r.settle(50);
  CHECK(r.t.log.empty());
  r.t.isReady = true; r.settle();
  CHECK(r.t.log.size() == 1 && r.t.log[0].kb.modifiers == h::kModLeftShift);
}

static void failed_send_is_retried() {
  Rig r(cfg(keyAction(h::kKeySpace), noAction(), noAction()));
  r.settle(); r.t.log.clear();
  r.t.failNext = 2;
  r.e.apply(press(0)); r.settle();
  CHECK(r.t.log.size() == 1 && r.t.log[0].kb.keys[0] == h::kKeySpace);
}

static void keyboard_goes_before_mouse_one_report_per_update() {
  Rig r(cfg(keyAction(h::kKeyLeftCtrl), mouseButtonAction(h::kMouseLeft), noAction()));
  r.settle(); r.t.log.clear();
  PedalTransitions both; both.pressedMask = 0x3;
  r.e.apply(both);
  r.o.update();
  CHECK(r.t.log.size() == 1 && r.t.log[0].keyboard && r.t.log[0].kb.modifiers == h::kModLeftCtrl);
  r.o.update();
  CHECK(r.t.log.size() == 2 && !r.t.log[1].keyboard && r.t.log[1].buttons == h::kMouseLeft);
}

static void busy_transport_paces_reports() {
  Rig r(cfg(keyAction(h::kKeyLeftCtrl), mouseButtonAction(h::kMouseRight), noAction()));
  r.t.busyAfterSend = true;
  for (int i = 0; i < 4; ++i) { r.o.update(); r.t.isReady = true; }  // neutral kb + mouse
  r.t.log.clear();
  PedalTransitions both; both.pressedMask = 0x3;
  r.e.apply(both);
  r.o.update(); r.o.update();  // second update: transport still busy
  CHECK(r.t.log.size() == 1);
  r.t.isReady = true; r.o.update();
  CHECK(r.t.log.size() == 2 && r.t.log[1].buttons == h::kMouseRight);
}

static void mouse_button_hold_and_release() {
  Rig r(cfg(mouseButtonAction(h::kMouseMiddle), noAction(), noAction()));
  r.settle(); r.t.log.clear();
  r.e.apply(press(0)); r.settle(50);
  CHECK(r.t.log.size() == 1 && r.t.log[0].buttons == h::kMouseMiddle && !r.t.log[0].wheel);
  r.e.apply(release(0)); r.settle(50);
  CHECK(r.t.log.size() == 2 && neutralMouse(r.t.log[1]));
}

static void scroll_sent_once_and_kept_until_ready() {
  Rig r(cfg(scrollAction(-2), noAction(), noAction()));
  r.settle(); r.t.log.clear();
  r.e.apply(press(0)); r.settle(50);
  CHECK(r.t.log.size() == 1 && r.t.log[0].wheel == -2 && r.t.log[0].pan == 0);
  r.e.apply(release(0)); r.settle(50);
  CHECK(r.t.log.size() == 1);  // release sends nothing, no repeat

  r.t.isReady = false;
  r.e.apply(press(0)); r.o.update(); r.e.apply(release(0)); r.o.update();
  r.e.apply(press(0)); r.o.update();
  CHECK(r.t.log.size() == 1);
  r.t.isReady = true; r.settle();
  CHECK(r.t.log.size() == 2 && r.t.log[1].wheel == -4);  // two presses, accumulated
}

static void scroll_keeps_held_mouse_button() {
  Rig r(cfg(mouseButtonAction(h::kMouseLeft), scrollAction(1), noAction()));
  r.settle(); r.t.log.clear();
  r.e.apply(press(0)); r.settle();
  r.e.apply(press(1)); r.settle();
  CHECK(r.t.log.size() == 2 && r.t.log[1].buttons == h::kMouseLeft && r.t.log[1].wheel == 1);
}

static void transport_lost_clears_held_state() {
  Rig r(cfg(keyAction(h::kKeyLeftShift), mouseButtonAction(h::kMouseLeft), scrollAction(3)));
  r.settle(); r.t.log.clear();
  PedalTransitions all; all.pressedMask = 0x7;
  r.e.apply(all); r.settle();
  r.t.isReady = false;          // unplugged
  r.o.transportLost();
  r.t.isReady = true; r.t.log.clear();  // plugged back in
  r.settle(20);
  CHECK(r.t.log.size() == 2 && neutralKb(r.t.log[0]) && neutralMouse(r.t.log[1]));
  // Pedals released later: nothing stuck, nothing extra sent.
  PedalTransitions rel; rel.releasedMask = 0x7;
  r.e.apply(rel); r.settle(20);
  CHECK(r.t.log.size() == 2);
}

static void switching_transport_neutralizes_old_and_starts_new_neutral() {
  Rig r(cfg(keyAction(h::kKeyLeftCtrl), noAction(), noAction()));
  r.settle();
  r.e.apply(press(0)); r.settle();
  FakeTransport other;
  r.t.log.clear();
  r.o.setTransport(&other);
  CHECK(r.t.log.size() >= 1 && neutralKb(r.t.log[0]));  // old told "all released"
  const size_t oldCount = r.t.log.size();
  r.settle(10);
  CHECK(other.log.size() == 2 && neutralKb(other.log[0]) && neutralMouse(other.log[1]));
  r.e.apply(release(0)); r.e.apply(press(0)); r.settle(10);
  CHECK(r.t.log.size() == oldCount);  // old transport never used again
  CHECK(other.log.size() == 3 && other.log[2].kb.modifiers == h::kModLeftCtrl);
}

static void no_transport_is_safe() {
  InputState s; MappingEngine e(s); OutputManager o(s);
  e.setConfig(cfg(scrollAction(10), noAction(), noAction()));
  for (int i = 0; i < 100; ++i) { e.apply(press(0)); e.apply(release(0)); o.update(); }
  FakeTransport t; o.setTransport(&t);  // switching drops held state and pending scroll
  for (int i = 0; i < 5; ++i) o.update();
  CHECK(t.log.size() == 2 && neutralKb(t.log[0]) && neutralMouse(t.log[1]));
}

static void press_while_host_asleep_requests_wake() {
  Rig r(cfg(keyAction(h::kKeyLeftShift), mouseButtonAction(h::kMouseLeft), scrollAction(-1)));
  r.settle(); r.t.log.clear();
  r.t.isReady = false;                 // computer asleep (USB suspended)
  r.settle(20);
  CHECK(r.t.wakeRequests == 0);        // nothing to send: never wake on its own
  r.e.apply(press(0)); r.o.update();
  CHECK(r.t.wakeRequests >= 1);        // a key press wants to wake the host
  r.t.isReady = true; r.settle();
  CHECK(!r.t.log.empty() && r.t.log[0].kb.modifiers == h::kModLeftShift);  // delivered after waking

  Rig m(cfg(keyAction(h::kKeyLeftShift), mouseButtonAction(h::kMouseLeft), scrollAction(-1)));
  m.settle(); m.t.isReady = false;
  m.e.apply(press(2)); m.o.update();   // scroll also counts as activity
  CHECK(m.t.wakeRequests >= 1);
}

static void release_alone_never_wakes_the_host() {
  Rig r(cfg(keyAction(h::kKeyLeftShift), noAction(), noAction()));
  r.settle();
  r.e.apply(press(0)); r.settle();
  r.t.isReady = false;                 // host falls asleep while the pedal is held
  r.e.apply(release(0)); r.settle(10);
  CHECK(r.t.wakeRequests == 0);
}

// --- Test mode (pedals report to the configurator but send nothing) --------

static void test_mode_sends_nothing() {
  Rig r(cfg(keyAction(h::kKeyLeftShift), mouseButtonAction(h::kMouseLeft), scrollAction(-2)));
  r.settle(); r.t.log.clear();
  r.o.setSuppressed(true);
  r.settle();
  r.t.log.clear();
  PedalTransitions all; all.pressedMask = 0x7;
  r.e.apply(all); r.settle(20);
  PedalTransitions rel; rel.releasedMask = 0x7;
  r.e.apply(rel); r.settle(20);
  CHECK(r.t.log.empty() && r.t.wakeRequests == 0);
}

static void entering_test_mode_releases_held_keys() {
  Rig r(cfg(keyAction(h::kKeyLeftShift), noAction(), noAction()));
  r.settle();
  r.e.apply(press(0)); r.settle();
  r.t.log.clear();
  r.o.setSuppressed(true);               // Shift is down on the computer right now
  CHECK(!r.t.log.empty() && neutralKb(r.t.log[0]));
  r.settle(20);
  CHECK(r.t.log.size() <= 2);            // the release, then silence
}

static void leaving_test_mode_starts_neutral_and_does_not_repress() {
  Rig r(cfg(keyAction(h::kKeyLeftShift), noAction(), scrollAction(1)));
  r.settle();
  r.o.setSuppressed(true);
  r.e.apply(press(0)); r.e.apply(press(2)); r.settle();   // pedal held + scroll while testing
  r.t.log.clear();
  r.o.setSuppressed(false);
  r.settle(20);
  CHECK(r.t.log.size() == 2 && neutralKb(r.t.log[0]) && neutralMouse(r.t.log[1]));  // no Shift, no queued scroll
  r.e.apply(release(0)); r.settle();
  CHECK(r.t.log.size() == 2);
  r.e.apply(press(0)); r.settle();       // the next real press works
  CHECK(r.t.log.size() == 3 && r.t.log[2].kb.modifiers == h::kModLeftShift);
}

int main() {
  RUN(starts_with_neutral_keyboard_then_mouse);
  RUN(key_press_and_release_sent_once_each);
  RUN(waits_while_not_ready_then_sends_latest);
  RUN(failed_send_is_retried);
  RUN(keyboard_goes_before_mouse_one_report_per_update);
  RUN(busy_transport_paces_reports);
  RUN(mouse_button_hold_and_release);
  RUN(scroll_sent_once_and_kept_until_ready);
  RUN(scroll_keeps_held_mouse_button);
  RUN(transport_lost_clears_held_state);
  RUN(switching_transport_neutralizes_old_and_starts_new_neutral);
  RUN(no_transport_is_safe);
  RUN(press_while_host_asleep_requests_wake);
  RUN(release_alone_never_wakes_the_host);
  RUN(test_mode_sends_nothing);
  RUN(entering_test_mode_releases_held_keys);
  RUN(leaving_test_mode_starts_neutral_and_does_not_repress);
  FINISH("output");
}
