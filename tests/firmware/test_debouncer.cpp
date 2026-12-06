// Host unit tests for the hardware-independent debouncer.
#include <cstdio>
#include <cstdint>
#include "../../firmware/FootPedal/src/inputs/debouncer.h"

using footpedal::Debouncer;
using footpedal::PedalEvent;

static int failures = 0;
#define CHECK(cond) do { if (!(cond)) { std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); ++failures; } } while (0)

// Feeds `raw` every ms from `from` to `to` inclusive; counts events.
static void feed(Debouncer& d, bool raw, uint32_t from, uint32_t to, int& presses, int& releases) {
  for (uint32_t t = from; t != to + 1; ++t) {
    PedalEvent e = d.update(raw, t);
    if (e == PedalEvent::Pressed) ++presses;
    if (e == PedalEvent::Released) ++releases;
  }
}

static void clean_press_and_release() {
  Debouncer d(20); d.reset(0);
  int p = 0, r = 0;
  feed(d, true, 1, 100, p, r);
  CHECK(p == 1 && r == 0 && d.pressed());
  feed(d, false, 101, 200, p, r);
  CHECK(p == 1 && r == 1 && !d.pressed());
}

static void bounce_yields_single_event() {
  Debouncer d(20); d.reset(0);
  int p = 0, r = 0;
  // 10 ms of chatter on press, then stable.
  for (uint32_t t = 1; t <= 10; ++t) { PedalEvent e = d.update(t % 2, t); if (e == PedalEvent::Pressed) ++p; if (e == PedalEvent::Released) ++r; }
  feed(d, true, 11, 60, p, r);
  CHECK(p == 1 && r == 0);
  // Chatter on release.
  for (uint32_t t = 61; t <= 70; ++t) { PedalEvent e = d.update(t % 2, t); if (e == PedalEvent::Pressed) ++p; if (e == PedalEvent::Released) ++r; }
  feed(d, false, 71, 120, p, r);
  CHECK(p == 1 && r == 1);
}

static void glitch_shorter_than_interval_ignored() {
  Debouncer d(20); d.reset(0);
  int p = 0, r = 0;
  feed(d, true, 1, 15, p, r);     // 15 ms pulse < 20 ms
  feed(d, false, 16, 100, p, r);
  CHECK(p == 0 && r == 0 && !d.pressed());
}

static void long_hold_no_repeat() {
  Debouncer d(20); d.reset(0);
  int p = 0, r = 0;
  feed(d, true, 1, 60000, p, r);
  CHECK(p == 1 && r == 0);
}

static void timer_wraparound() {
  Debouncer d(20);
  const uint32_t start = 0xFFFFFFF0u;  // 16 ms before wrap
  d.reset(start);
  int p = 0, r = 0;
  feed(d, true, start + 1, start + 40, p, r);  // crosses 0
  CHECK(p == 1 && r == 0 && d.pressed());
}

static void released_at_startup_works_normally() {
  Debouncer d(20); d.reset(0, false);
  int p = 0, r = 0;
  feed(d, true, 1, 50, p, r);
  CHECK(p == 1 && d.pressed());
}

// A pedal already down at power-up (held foot, jammed or shorted switch) is
// ignored until it has been released once: no press, no release, and it never
// reads as pressed in the meantime.
static void held_at_startup_is_ignored_until_released() {
  Debouncer d(20); d.reset(0, true);
  int p = 0, r = 0;
  feed(d, true, 1, 5000, p, r);
  CHECK(p == 0 && r == 0 && !d.pressed() && d.ignoredSinceStartup());
  feed(d, false, 5001, 5100, p, r);   // released: armed, but nothing reported
  CHECK(p == 0 && r == 0 && !d.pressed() && !d.ignoredSinceStartup());
  feed(d, true, 5101, 5200, p, r);    // the next real press works
  CHECK(p == 1 && r == 0 && d.pressed());
  feed(d, false, 5201, 5300, p, r);
  CHECK(p == 1 && r == 1);
}

static void bounce_while_ignored_does_not_arm() {
  Debouncer d(20); d.reset(0, true);
  int p = 0, r = 0;
  feed(d, false, 1, 10, p, r);        // 10 ms glitch open: shorter than the interval
  feed(d, true, 11, 200, p, r);
  CHECK(p == 0 && r == 0 && d.ignoredSinceStartup());
}

static void three_independent_pedals() {
  Debouncer d[3] = {Debouncer(20), Debouncer(20), Debouncer(20)};
  for (auto& x : d) x.reset(0);
  int p[3] = {0, 0, 0}, r[3] = {0, 0, 0};
  for (uint32_t t = 1; t <= 300; ++t) {
    bool raw[3] = {t >= 10 && t < 200, t >= 50 && t < 250, t >= 100 && t < 150};
    for (int i = 0; i < 3; ++i) {
      PedalEvent e = d[i].update(raw[i], t);
      if (e == PedalEvent::Pressed) ++p[i];
      if (e == PedalEvent::Released) ++r[i];
    }
    if (t == 140) CHECK(d[0].pressed() && d[1].pressed() && d[2].pressed());
  }
  for (int i = 0; i < 3; ++i) CHECK(p[i] == 1 && r[i] == 1);
}

int main() {
  clean_press_and_release();
  bounce_yields_single_event();
  glitch_shorter_than_interval_ignored();
  long_hold_no_repeat();
  timer_wraparound();
  released_at_startup_works_normally();
  held_at_startup_is_ignored_until_released();
  bounce_while_ignored_does_not_arm();
  three_independent_pedals();
  if (failures) { std::printf("%d failure(s)\n", failures); return 1; }
  std::printf("All debouncer tests passed\n");
  return 0;
}
