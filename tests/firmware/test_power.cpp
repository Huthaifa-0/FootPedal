// Host unit tests: PowerPolicy (Bluetooth power switch on D3).
#include <cstdint>
#include "test_common.h"
#include "../../firmware/FootPedal/src/power/power_policy.h"

using namespace footpedal;

// Runs the policy from `from` to `to` ms (1 ms steps, wraps correctly) with
// fixed inputs; returns the last decision. Stops early at the first sleepNow
// and reports the time in *sleptAt (if given).
static PowerDecision run(PowerPolicy& p, uint32_t from, uint32_t to, bool switchOn, bool usb,
                         uint32_t* sleptAt = nullptr) {
  PowerDecision d = {true, false};
  for (uint32_t ms = from;; ++ms) {
    d = p.update(ms, switchOn, usb);
    if (d.sleepNow && sleptAt) { *sleptAt = ms; return d; }
    if (ms == to) break;
  }
  return d;
}

static void on_runs_normally() {
  PowerPolicy p;
  p.begin(0, true);
  PowerDecision d = p.update(10, true, false);
  CHECK(d.bluetoothAllowed && !d.sleepNow);
  d = run(p, 11, 10000, true, false);
  CHECK(d.bluetoothAllowed && !d.sleepNow);
}

static void off_on_battery_sleeps_after_grace(uint32_t t0) {
  PowerPolicy p;  // 50 ms debounce, 750 ms grace
  p.begin(t0, true);
  run(p, t0, t0 + 99, true, false);
  CHECK(run(p, t0 + 100, t0 + 149, false, false).bluetoothAllowed);
  PowerDecision d = p.update(t0 + 150, false, false);
  CHECK(!d.bluetoothAllowed && !d.sleepNow);
  CHECK(!run(p, t0 + 151, t0 + 899, false, false).sleepNow);
  CHECK(p.update(t0 + 900, false, false).sleepNow);
}

static void off_with_usb_never_sleeps() {
  PowerPolicy p;
  p.begin(0, true);
  run(p, 0, 99, true, true);
  uint32_t slept = 0;
  PowerDecision d = run(p, 100, 10000, false, true, &slept);
  CHECK(!d.sleepNow && slept == 0);
  CHECK(!d.bluetoothAllowed);
}

static void usb_unplugged_while_off_sleeps_and_replug_cancels() {
  PowerPolicy p;
  p.begin(0, true);
  run(p, 0, 99, true, true);
  run(p, 100, 4999, false, true);
  PowerPolicy q = p;  // same state, second scenario
  CHECK(!run(p, 5000, 5749, false, false).sleepNow);
  CHECK(p.update(5750, false, false).sleepNow);

  run(q, 5000, 5499, false, false);
  uint32_t slept = 0;
  CHECK(!run(q, 5500, 7000, false, true, &slept).sleepNow && slept == 0);
}

static void bounce_changes_nothing() {
  PowerPolicy p;
  p.begin(0, true);
  uint32_t t = 0;
  for (int i = 0; i < 50; ++i) {
    uint32_t slept = 0;
    run(p, t, t + 39, false, false, &slept);  // 40 ms "off" blip
    CHECK(slept == 0);
    run(p, t + 40, t + 99, true, false);
    t += 100;
  }
  CHECK(p.switchOn());
}

static void back_on_during_grace_cancels_sleep() {
  PowerPolicy p;
  p.begin(0, true);
  run(p, 0, 99, true, false);
  run(p, 100, 499, false, false);
  CHECK(!p.switchOn());
  uint32_t slept = 0;
  PowerDecision d = run(p, 500, 2000, true, false, &slept);
  CHECK(slept == 0 && d.bluetoothAllowed && p.switchOn());
}

static void boot_off_without_usb_sleeps_again() {
  PowerPolicy p;
  p.begin(0, false);
  PowerDecision d = p.update(0, false, false);
  CHECK(!d.bluetoothAllowed && !d.sleepNow);
  uint32_t slept = 0;
  run(p, 1, 2000, false, false, &slept);
  CHECK(slept == 750);
}

int main() {
  RUN(on_runs_normally);
  off_on_battery_sleeps_after_grace(0);
  off_on_battery_sleeps_after_grace(0xFFFFFF00u);  // millis() wraps in the grace period
  RUN(off_with_usb_never_sleeps);
  RUN(usb_unplugged_while_off_sleeps_and_replug_cancels);
  RUN(bounce_changes_nothing);
  RUN(back_on_during_grace_cancels_sleep);
  RUN(boot_off_without_usb_sleeps_again);
  FINISH("power");
}
