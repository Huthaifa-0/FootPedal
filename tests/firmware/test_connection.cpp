// Host unit tests: ConnectionManager policy, and transport switching end to
// end with MappingEngine + OutputManager + two fake transports.
#include <cstdint>
#include <vector>
#include "test_common.h"
#include "../../firmware/FootPedal/src/transports/connection_manager.h"
#include "../../firmware/FootPedal/src/actions/mapping_engine.h"
#include "../../firmware/FootPedal/src/output/output_manager.h"

using namespace footpedal;
namespace h = footpedal::hid;
typedef ActiveTransport T;

// Runs the manager from `from` to `to` ms (1 ms steps) with fixed inputs.
static T run(ConnectionManager& c, uint32_t from, uint32_t to, bool usb, bool ble) {
  T t = c.active();
  for (uint32_t ms = from; ms != to + 1; ++ms) t = c.update(ms, usb, ble);
  return t;
}

static void starts_with_none() {
  ConnectionManager c;
  CHECK(c.active() == T::None);
  CHECK(run(c, 0, 1000, false, false) == T::None);
}

static void usb_needs_settle_time() {
  ConnectionManager c(250);
  CHECK(run(c, 0, 248, true, false) == T::None);
  CHECK(run(c, 249, 260, true, false) == T::Usb);
}

static void ble_is_immediate_without_usb() {
  ConnectionManager c(250);
  CHECK(c.update(0, false, true) == T::Ble);
}

static void usb_takes_priority_over_ble_after_settle() {
  ConnectionManager c(250);
  run(c, 0, 100, false, true);
  CHECK(run(c, 101, 300, true, true) == T::Ble);  // settling: stay on BLE
  CHECK(run(c, 301, 400, true, true) == T::Usb);
}

static void usb_unmount_falls_back_to_ble_immediately() {
  ConnectionManager c(250);
  run(c, 0, 500, true, true);
  CHECK(c.active() == T::Usb);
  CHECK(c.update(501, false, true) == T::Ble);
}

static void usb_unmount_without_ble_goes_none() {
  ConnectionManager c(250);
  run(c, 0, 500, true, false);
  CHECK(c.update(501, false, false) == T::None);
}

static void ble_loss_goes_none() {
  ConnectionManager c(250);
  run(c, 0, 10, false, true);
  CHECK(c.update(11, false, false) == T::None);
}

static void ble_loss_while_usb_active_changes_nothing() {
  ConnectionManager c(250);
  run(c, 0, 500, true, true);
  CHECK(run(c, 501, 600, true, false) == T::Usb);
}

static void usb_flapping_never_selects_usb() {
  ConnectionManager c(250);
  bool usb = false;
  T t = T::None;
  bool everUsb = false;
  for (uint32_t ms = 0; ms < 5000; ++ms) {
    if (ms % 100 == 0) usb = !usb;  // 100 ms on, 100 ms off
    t = c.update(ms, usb, true);
    if (t == T::Usb) everUsb = true;
  }
  CHECK(!everUsb && t == T::Ble);
}

static void power_only_usb_keeps_ble() {
  // VBUS without a host never reports mounted: BLE stays active.
  ConnectionManager c(250);
  CHECK(run(c, 0, 10000, false, true) == T::Ble);
}

static void timer_wraparound() {
  ConnectionManager c(250);
  const uint32_t start = 0xFFFFFF00u;
  T t = T::None;
  for (uint32_t i = 0; i < 400; ++i) t = c.update(start + i, true, false);
  CHECK(t == T::Usb);
}

// --- End-to-end switching ---------------------------------------------------

struct Sent { char transport; bool keyboard; uint8_t mods; uint8_t buttons; };
static std::vector<Sent> g_log;

class Fake : public HidTransport {
 public:
  explicit Fake(char n) : name(n) {}
  char name;
  bool up = true;
  bool ready() override { return up; }
  bool sendKeyboard(const KeyboardReport& r) override { g_log.push_back(Sent{name, true, r.modifiers, 0}); return true; }
  bool sendMouse(uint8_t b, int8_t, int8_t) override { g_log.push_back(Sent{name, false, 0, b}); return true; }
};

struct Device {
  InputState s;
  MappingEngine e{s};
  OutputManager o{s};
  ConnectionManager c{250};
  Fake usb{'U'}, ble{'B'};
  uint32_t now = 0;
  Device() {
    DeviceConfig cfg; cfg.schemaVersion = kConfigSchemaVersion;
    cfg.pedals[0] = PedalMapping{true, keyAction(h::kKeyLeftShift)};
    cfg.pedals[1] = PedalMapping{true, mouseButtonAction(h::kMouseLeft)};
    cfg.pedals[2] = PedalMapping{true, noAction()};
    e.setConfig(cfg);
  }
  HidTransport* ptr(T t) { return t == T::Usb ? static_cast<HidTransport*>(&usb) : t == T::Ble ? &ble : nullptr; }
  // The sketch's loop, minus hardware.
  void loop(uint32_t ms, bool usbMounted, bool bleReady, PedalTransitions t = PedalTransitions()) {
    for (uint32_t i = 0; i < ms; ++i, ++now) {
      const T want = c.update(now, usbMounted, bleReady);
      if (ptr(want) != o.transport()) o.setTransport(ptr(want));
      e.apply(i == 0 ? t : PedalTransitions());
      o.update();
    }
  }
};

static PedalTransitions press(uint8_t p) { PedalTransitions t; t.pressedMask = 1u << p; return t; }
static PedalTransitions release(uint8_t p) { PedalTransitions t; t.releasedMask = 1u << p; return t; }
static int count(char tr) { int n = 0; for (const Sent& s : g_log) if (s.transport == tr) ++n; return n; }

static void switch_ble_to_usb_while_held_releases_and_does_not_repress() {
  g_log.clear();
  Device d;
  d.loop(50, false, true);                // BLE active
  d.loop(10, false, true, press(0));      // Shift down via BLE
  CHECK(!g_log.empty() && g_log.back().transport == 'B' && g_log.back().mods == h::kModLeftShift);
  g_log.clear();
  d.loop(400, true, true);                // USB host appears and settles
  CHECK(d.o.transport() == &d.usb);
  // BLE told "all released" first; USB starts neutral; Shift NOT re-pressed.
  CHECK(g_log.size() >= 3 && g_log[0].transport == 'B' && g_log[0].keyboard && g_log[0].mods == 0);
  bool shiftOnUsb = false;
  for (const Sent& s : g_log) if (s.transport == 'U' && s.mods) shiftOnUsb = true;
  CHECK(!shiftOnUsb);
  const size_t before = g_log.size();
  d.loop(10, true, true, release(0));     // physical release: nothing to send
  CHECK(g_log.size() == before);
  d.loop(10, true, true, press(0));       // new press goes to USB only
  CHECK(g_log.back().transport == 'U' && g_log.back().mods == h::kModLeftShift);
}

static void usb_unplug_while_button_held_falls_back_clean() {
  g_log.clear();
  Device d;
  d.loop(400, true, true);
  d.loop(10, true, true, press(1));       // left button via USB
  CHECK(g_log.back().transport == 'U' && g_log.back().buttons == h::kMouseLeft);
  d.usb.up = false;                       // cable pulled: USB can't take reports
  g_log.clear();
  d.loop(20, false, true);
  CHECK(d.o.transport() == &d.ble);
  CHECK(count('U') == 0);                 // nothing sent to a dead transport
  CHECK(g_log.size() == 2 && g_log[0].mods == 0 && g_log[1].buttons == 0);  // BLE neutral only
}

static void no_duplicate_output() {
  g_log.clear();
  Device d;
  d.loop(400, true, true);
  g_log.clear();
  for (int i = 0; i < 10; ++i) { d.loop(5, true, true, press(0)); d.loop(5, true, true, release(0)); }
  CHECK(count('B') == 0 && count('U') == 20);
}

static void ble_drop_and_return_starts_neutral() {
  g_log.clear();
  Device d;
  d.loop(20, false, true);
  d.loop(10, false, true, press(0));
  d.ble.up = false;
  d.loop(20, false, false);               // BLE gone
  CHECK(d.o.transport() == nullptr);
  d.ble.up = true;
  g_log.clear();
  d.loop(20, false, true);                // reconnects
  CHECK(g_log.size() == 2 && g_log[0].transport == 'B' && g_log[0].mods == 0);
}

int main() {
  RUN(starts_with_none);
  RUN(usb_needs_settle_time);
  RUN(ble_is_immediate_without_usb);
  RUN(usb_takes_priority_over_ble_after_settle);
  RUN(usb_unmount_falls_back_to_ble_immediately);
  RUN(usb_unmount_without_ble_goes_none);
  RUN(ble_loss_goes_none);
  RUN(ble_loss_while_usb_active_changes_nothing);
  RUN(usb_flapping_never_selects_usb);
  RUN(power_only_usb_keeps_ble);
  RUN(timer_wraparound);
  RUN(switch_ble_to_usb_while_held_releases_and_does_not_repress);
  RUN(usb_unplug_while_button_held_falls_back_clean);
  RUN(no_duplicate_output);
  RUN(ble_drop_and_return_starts_neutral);
  FINISH("connection");
}
