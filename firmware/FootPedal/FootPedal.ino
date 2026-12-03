// FootPedal firmware — Milestone 2: debounced pedals drive the mapping engine.
// No HID output yet: serial diagnostics show the logical keyboard/mouse state
// that a transport will send in Milestone 3.

// Use the TinyUSB bundled with the Seeed nRF52 core (it provides USB Serial and,
// later, USB HID). Do not install a separate TinyUSB library: see docs/BUILD_VERSIONS.md.
#include <Adafruit_TinyUSB.h>

#include "src/inputs/pedal_input.h"
#include "src/actions/mapping_engine.h"
#include "src/config/config_defaults.h"
#include "src/config/config_validation.h"
#include "src/output/input_state.h"

// Set to 0 to compile out serial diagnostics for production builds.
#ifndef FOOTPEDAL_DIAGNOSTICS
#define FOOTPEDAL_DIAGNOSTICS 1
#endif

using namespace footpedal;

static PedalInput pedals;
static InputState inputState;
static MappingEngine mapping(inputState);

#if FOOTPEDAL_DIAGNOSTICS
static void printHex2(uint8_t v) {
  if (v < 0x10) Serial.print('0');
  Serial.print(v, HEX);
}

static void printPedalEvents(const PedalTransitions& t) {
  for (uint8_t i = 0; i < kPedalCount; ++i) {
    const uint8_t bit = 1u << i;
    if (t.pressedMask & bit || t.releasedMask & bit) {
      Serial.print(F("Pedal "));
      Serial.print(i + 1);
      Serial.println((t.pressedMask & bit) ? F(" pressed") : F(" released"));
    }
  }
}

static ConfigError g_configStatus = ConfigError::Ok;

// Printed whenever a serial monitor connects (not only at boot), so an open
// monitor always confirms the link works and shows the live pin readings.
static void printBanner() {
  Serial.println(F("FootPedal (M2: mapping engine, no HID output yet)"));
  Serial.print(F("Config: "));
  Serial.println(configErrorName(g_configStatus));
  Serial.print(F("Pins now (1=open, 0=to GND): D0="));
  Serial.print(digitalRead(D0));
  Serial.print(F(" D1="));
  Serial.print(digitalRead(D1));
  Serial.print(F(" D2="));
  Serial.println(digitalRead(D2));
}

static void printOutputState(bool keyboardChanged, bool mouseChanged,
                             bool scrolled, int8_t v, int8_t h) {
  if (keyboardChanged) {
    const KeyboardReport k = inputState.keyboardReport();
    Serial.print(F("  keyboard: mods=0x"));
    printHex2(k.modifiers);
    Serial.print(F(" keys="));
    for (uint8_t i = 0; i < hid::kMaxReportKeys; ++i) {
      printHex2(k.keys[i]);
      Serial.print(i + 1 < hid::kMaxReportKeys ? ' ' : '\n');
    }
  }
  if (mouseChanged) {
    Serial.print(F("  mouse: buttons=0x"));
    printHex2(inputState.mouseButtons());
    Serial.println();
  }
  if (scrolled) {
    Serial.print(F("  scroll: vertical="));
    Serial.print(v);
    Serial.print(F(" horizontal="));
    Serial.println(h);
  }
}
#endif

void setup() {
#if FOOTPEDAL_DIAGNOSTICS
  Serial.begin(115200);
  // No waiting for a monitor: the banner is printed whenever one connects.
#endif

  // Milestone 6 will load the stored config here; for now use the defaults.
  const DeviceConfig config = defaultConfig();
  const ValidationResult v = validateConfig(config);
#if FOOTPEDAL_DIAGNOSTICS
  g_configStatus = v.error;
#endif
  (void)v;  // Defaults are covered by unit tests; storage will fall back on error.
  mapping.setConfig(config);

  pedals.begin(millis());
}

void loop() {
#if FOOTPEDAL_DIAGNOSTICS
  static bool monitorWasConnected = false;
  const bool monitorConnected = static_cast<bool>(Serial);  // host asserted DTR
  if (monitorConnected && !monitorWasConnected) printBanner();
  monitorWasConnected = monitorConnected;
#endif

  const PedalTransitions t = pedals.poll(millis());
  mapping.apply(t);

  // Milestone 3: the output manager sends these to the active transport.
  const bool keyboardChanged = inputState.consumeKeyboardChanged();
  const bool mouseChanged = inputState.consumeMouseButtonsChanged();
  int8_t scrollV = 0, scrollH = 0;
  const bool scrolled = inputState.takeScroll(scrollV, scrollH);

#if FOOTPEDAL_DIAGNOSTICS
  if (t.any()) printPedalEvents(t);
  printOutputState(keyboardChanged, mouseChanged, scrolled, scrollV, scrollH);
#else
  (void)keyboardChanged;
  (void)mouseChanged;
  (void)scrolled;
#endif
  // Debounce is time-based, so no delay() is needed; yield to the scheduler.
  yield();
}
