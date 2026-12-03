// FootPedal firmware — Milestone 3: standalone USB keyboard and mouse.
// Pedals -> debounce -> mapping engine -> input state -> output manager -> USB HID.
// Works with no app and no serial monitor; serial diagnostics are optional.

// Use the TinyUSB bundled with the Seeed nRF52 core. Do not install a separate
// TinyUSB library: see docs/BUILD_VERSIONS.md.
#include <Adafruit_TinyUSB.h>

#include "src/inputs/pedal_input.h"
#include "src/actions/mapping_engine.h"
#include "src/config/config_defaults.h"
#include "src/config/config_validation.h"
#include "src/output/input_state.h"
#include "src/output/output_manager.h"
#include "src/transports/usb_hid.h"

// Set to 0 to compile out serial diagnostics for production builds.
#ifndef FOOTPEDAL_DIAGNOSTICS
#define FOOTPEDAL_DIAGNOSTICS 1
#endif

// Set to 1 to use the bring-up mapping (Shift / left click / scroll down)
// instead of the defaults (Shift / Ctrl / Alt).
#ifndef FOOTPEDAL_HW_TEST_CONFIG
#define FOOTPEDAL_HW_TEST_CONFIG 0
#endif

using namespace footpedal;

static PedalInput pedals;
static InputState inputState;
static MappingEngine mapping(inputState);
static OutputManager output(inputState);
static UsbHidTransport usbTransport;

#if FOOTPEDAL_DIAGNOSTICS
static ConfigError g_configStatus = ConfigError::Ok;

static void printHex2(uint8_t v) {
  if (v < 0x10) Serial.print('0');
  Serial.print(v, HEX);
}

// Wraps the real transport and prints every report the host actually gets.
class LoggingTransport : public HidTransport {
 public:
  explicit LoggingTransport(HidTransport& inner) : inner_(inner) {}
  bool ready() override { return inner_.ready(); }
  bool sendKeyboard(const KeyboardReport& r) override {
    const bool ok = inner_.sendKeyboard(r);
    if (ok) {
      Serial.print(F("  -> USB keyboard: mods=0x"));
      printHex2(r.modifiers);
      Serial.print(F(" keys="));
      for (uint8_t i = 0; i < hid::kMaxReportKeys; ++i) {
        printHex2(r.keys[i]);
        Serial.print(i + 1 < hid::kMaxReportKeys ? ' ' : '\n');
      }
    }
    return ok;
  }
  bool sendMouse(uint8_t buttons, int8_t wheel, int8_t pan) override {
    const bool ok = inner_.sendMouse(buttons, wheel, pan);
    if (ok) {
      Serial.print(F("  -> USB mouse: buttons=0x"));
      printHex2(buttons);
      Serial.print(F(" wheel="));
      Serial.print(wheel);
      Serial.print(F(" pan="));
      Serial.println(pan);
    }
    return ok;
  }

 private:
  HidTransport& inner_;
};
static LoggingTransport loggingTransport(usbTransport);

static uint8_t g_simPressed = 0;  // pedals held by the serial self-test

static void printBanner() {
  Serial.println(F("FootPedal (M3: USB keyboard + mouse)"));
#if FOOTPEDAL_HW_TEST_CONFIG
  Serial.println(F("Mapping: HW TEST (1=Shift, 2=left click, 3=scroll down)"));
#else
  Serial.println(F("Mapping: defaults (1=Shift, 2=Ctrl, 3=Alt/Option)"));
#endif
  Serial.print(F("Config: "));
  Serial.println(configErrorName(g_configStatus));
  Serial.print(F("USB host: "));
  Serial.println(usbTransport.hostMounted() ? F("mounted") : F("not mounted"));
  Serial.print(F("Self-test holds: 0x"));
  printHex2(g_simPressed);
  Serial.println();
  Serial.print(F("Pins now (1=open, 0=to GND): D0="));
  Serial.print(digitalRead(D0));
  Serial.print(F(" D1="));
  Serial.print(digitalRead(D1));
  Serial.print(F(" D2="));
  Serial.println(digitalRead(D2));
}

// Serial self-test (diagnostics builds only). One command per loop pass:
//   a / b / c  press pedal 1 / 2 / 3     A / B / C  release it
//   ?          print the status banner
// Simulated presses go through the same mapping, output and USB path as real
// ones. If the serial connection drops, every simulated hold is released, so a
// crashed test script can never leave a key held.
static PedalTransitions readSelfTestCommand(bool monitorConnected) {
  PedalTransitions sim;
  if (!monitorConnected) {
    sim.releasedMask = g_simPressed;
    g_simPressed = 0;
    return sim;
  }
  if (Serial.available() <= 0) return sim;
  const int c = Serial.read();
  if (c >= 'a' && c < 'a' + kPedalCount) {
    const uint8_t bit = 1u << (c - 'a');
    if (!(g_simPressed & bit)) {
      g_simPressed |= bit;
      sim.pressedMask = bit;
      Serial.print(F("SIM "));
    }
  } else if (c >= 'A' && c < 'A' + kPedalCount) {
    const uint8_t bit = 1u << (c - 'A');
    if (g_simPressed & bit) {
      g_simPressed &= static_cast<uint8_t>(~bit);
      sim.releasedMask = bit;
      Serial.print(F("SIM "));
    }
  } else if (c == '?') {
    printBanner();
  }
  return sim;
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
#endif

void setup() {
  // USB HID first, so the host sees keyboard + mouse at enumeration.
  usbTransport.begin();

#if FOOTPEDAL_DIAGNOSTICS
  Serial.begin(115200);  // No waiting: the banner prints whenever a monitor connects.
#endif

  // Milestone 6 will load the stored config here; for now use the defaults.
#if FOOTPEDAL_HW_TEST_CONFIG
  const DeviceConfig config = hardwareTestConfig();
#else
  const DeviceConfig config = defaultConfig();
#endif
  const ValidationResult v = validateConfig(config);
#if FOOTPEDAL_DIAGNOSTICS
  g_configStatus = v.error;
  output.setTransport(&loggingTransport);
#else
  output.setTransport(&usbTransport);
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

  // A host that disappears (unplug, host USB reset) must not leave anything
  // logically held. Power alone is not a host: mounted() means enumerated.
  static bool hostWasMounted = false;
  const bool hostMounted = usbTransport.hostMounted();
  if (hostWasMounted && !hostMounted) output.transportLost();
  hostWasMounted = hostMounted;

  PedalTransitions t = pedals.poll(millis());
#if FOOTPEDAL_DIAGNOSTICS
  const PedalTransitions sim = readSelfTestCommand(monitorConnected);
  t.pressedMask |= sim.pressedMask;
  t.releasedMask |= sim.releasedMask;
#endif
  mapping.apply(t);
#if FOOTPEDAL_DIAGNOSTICS
  if (t.any()) printPedalEvents(t);
#endif
  output.update();

  // Debounce is time-based, so no delay() is needed. yield() also flushes
  // USB serial and lets the USB task run.
  yield();
}
