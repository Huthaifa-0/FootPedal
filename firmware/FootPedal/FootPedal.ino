// FootPedal firmware — Milestone 1: read and debounce three pedal inputs.
// No HID output yet. Serial diagnostics print each clean press/release.

// Use the TinyUSB bundled with the Seeed nRF52 core (it provides USB Serial and,
// later, USB HID). Do not install a separate TinyUSB library: see docs/BUILD_VERSIONS.md.
#include <Adafruit_TinyUSB.h>

#include "src/inputs/pedal_input.h"

// Set to 0 to compile out serial diagnostics for production builds.
#ifndef FOOTPEDAL_DIAGNOSTICS
#define FOOTPEDAL_DIAGNOSTICS 1
#endif

using namespace footpedal;

static PedalInput pedals;

void setup() {
#if FOOTPEDAL_DIAGNOSTICS
  Serial.begin(115200);
  // Brief, bounded wait for a serial monitor: the device must work without one.
  const uint32_t start = millis();
  while (!Serial && millis() - start < 1500) {
  }
  Serial.println(F("FootPedal input test (M1: debounced)"));
#endif
  pedals.begin(millis());
}

void loop() {
  const PedalTransitions t = pedals.poll(millis());

#if FOOTPEDAL_DIAGNOSTICS
  if (t.any()) {
    for (uint8_t i = 0; i < kPedalCount; ++i) {
      const uint8_t bit = 1u << i;
      if (t.pressedMask & bit || t.releasedMask & bit) {
        Serial.print(F("Pedal "));
        Serial.print(i + 1);
        Serial.print((t.pressedMask & bit) ? F(" pressed") : F(" released"));
        Serial.print(F("   held:"));
        for (uint8_t j = 0; j < kPedalCount; ++j) {
          Serial.print(pedals.isPressed(j) ? F(" P") : F(" -"));
          Serial.print(j + 1);
        }
        Serial.println();
      }
    }
  }
#else
  (void)t;
#endif
  // Debounce is time-based, so no delay() is needed; yield to the scheduler.
  yield();
}
