// FootPedal firmware — Milestone 6: mappings stored on the device.
// Pedals -> debounce -> mapping engine -> input state -> output manager ->
// exactly one active transport (USB has priority, BLE fallback).
// The mapping is loaded from flash at boot (two verified slots, defaults if
// neither is valid).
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
#include "src/transports/ble_hid.h"
#include "src/transports/connection_manager.h"
#include "src/storage/config_store.h"
#include "src/storage/flash_slot_io.h"

// Set to 0 to compile out serial diagnostics for production builds.
#ifndef FOOTPEDAL_DIAGNOSTICS
#define FOOTPEDAL_DIAGNOSTICS 1
#endif

#define FOOTPEDAL_FIRMWARE_REVISION "m6-dev"

using namespace footpedal;

static PedalInput pedals;
static InputState inputState;
static MappingEngine mapping(inputState);
static OutputManager output(inputState);
static UsbHidTransport usbTransport;
static BleHidTransport bleTransport;
static ConnectionManager connection;
static FlashSlotIO slotIO;
static ConfigStore configStore(slotIO);

#if FOOTPEDAL_DIAGNOSTICS
static LoadResult g_load;           // what boot-time loading found
static bool g_storageMounted = false;
static uint8_t g_simPressed = 0;  // pedals held by the serial self-test
static bool g_simNoUsbHost = false;  // self-test: treat the USB host as absent

static void printHex2(uint8_t v) {
  if (v < 0x10) Serial.print('0');
  Serial.print(v, HEX);
}

// Wraps a real transport and prints every report its host actually gets.
class LoggingTransport : public HidTransport {
 public:
  LoggingTransport(HidTransport& inner, const char* label) : inner_(inner), label_(label) {}
  bool ready() override { return inner_.ready(); }
  bool sendKeyboard(const KeyboardReport& r) override {
    const bool ok = inner_.sendKeyboard(r);
    if (ok) {
      Serial.print(F("  -> "));
      Serial.print(label_);
      Serial.print(F(" keyboard: mods=0x"));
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
      Serial.print(F("  -> "));
      Serial.print(label_);
      Serial.print(F(" mouse: buttons=0x"));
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
  const char* label_;
};
static LoggingTransport usbOut(usbTransport, "USB");
static LoggingTransport bleOut(bleTransport, "BLE");

static void printStorage() {
  Serial.print(F("Storage: "));
  if (!g_storageMounted) {
    Serial.println(F("UNAVAILABLE (file system not mounted), using defaults"));
    return;
  }
  if (configStore.activeFromStorage()) {
    Serial.print(F("active slot="));
    Serial.print(configStore.activeSlot());
    Serial.print(F(" seq="));
    Serial.print(configStore.activeSequence());
  } else {
    Serial.print(F("nothing stored, using defaults"));
  }
  Serial.print(F(" (at boot: slot0="));
  Serial.print(recordStatusName(g_load.slotStatus[0]));
  Serial.print(F(" slot1="));
  Serial.print(recordStatusName(g_load.slotStatus[1]));
  Serial.println(')');
}

static void printPedalMapping(uint8_t i) {
  const PedalMapping& m = mapping.config().pedals[i];
  Serial.print(F("Pedal "));
  Serial.print(i + 1);
  Serial.print(m.enabled ? F(": ") : F(": (disabled) "));
  switch (m.action.type) {
    case ActionType::Keyboard:
      Serial.print(F("key mods=0x"));
      printHex2(m.action.modifiers);
      Serial.print(F(" key=0x"));
      printHex2(m.action.key);
      break;
    case ActionType::MouseButton:
      Serial.print(F("mouse button=0x"));
      printHex2(m.action.mouseButton);
      break;
    case ActionType::Scroll:
      Serial.print(F("scroll vertical="));
      Serial.print(m.action.scrollVertical);
      Serial.print(F(" horizontal="));
      Serial.print(m.action.scrollHorizontal);
      break;
    default:
      Serial.print(F("none"));
      break;
  }
  Serial.println();
}

// Harmless mapping for automated persistence tests: modifiers only.
static DeviceConfig selfTestConfig() {
  DeviceConfig c = defaultConfig();
  c.pedals[0] = PedalMapping{true, keyAction(hid::kKeyLeftCtrl)};
  c.pedals[1] = PedalMapping{true, keyAction(hid::kKeyLeftShift)};
  c.pedals[2] = PedalMapping{true, noAction()};
  return c;
}

static void saveAndApply(const DeviceConfig& c, const __FlashStringHelper* what) {
  ConfigError err = ConfigError::Ok;
  const SaveStatus st = configStore.save(c, &err);
  Serial.print(F("SAVE "));
  Serial.print(what);
  Serial.print(F(": "));
  Serial.print(saveStatusName(st));
  if (st == SaveStatus::InvalidConfig) {
    Serial.print(' ');
    Serial.print(configErrorName(err));
  }
  if (st == SaveStatus::Saved) {
    Serial.print(F(" slot="));
    Serial.print(configStore.activeSlot());
    Serial.print(F(" seq="));
    Serial.print(configStore.activeSequence());
  }
  Serial.println();
  mapping.setConfig(configStore.active());  // safe while pedals are held
}

static void printBanner() {
  Serial.println(F("FootPedal (M6: on-device mappings) " FOOTPEDAL_FIRMWARE_REVISION));
  printStorage();
  for (uint8_t i = 0; i < kPedalCount; ++i) printPedalMapping(i);
  Serial.print(F("Active transport: "));
  Serial.println(activeTransportName(connection.active()));
  Serial.print(F("USB host: "));
  Serial.print(usbTransport.hostMounted() ? F("mounted") : F("not mounted"));
  Serial.println(g_simNoUsbHost ? F(" (self-test: treated as absent)") : F(""));
  Serial.print(F("BLE host: connected="));
  Serial.print(bleTransport.connected() ? 1 : 0);
  Serial.print(F(" bonded="));
  Serial.print(bleTransport.bonded() ? 1 : 0);
  Serial.print(F(" secured="));
  Serial.println(bleTransport.hostReady() ? 1 : 0);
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
//   n          treat the USB host as absent (forces BLE fallback)
//   N          back to normal USB detection
//   X          clear all BLE bonds, then reboot (hosts must pair again)
//   T / K / D  save and apply: bring-up mapping (Shift / left click / scroll
//              down) / self-test mapping (Ctrl / Shift / none) / defaults
//   Z          corrupt the active storage slot (tests recovery at next boot)
//   R          reboot
//   ?          print the status banner
// Simulated presses go through the same mapping, output and transport path as
// real ones. If the serial connection drops, every simulated hold is released
// and USB detection returns to normal, so a crashed test script can never
// leave a key held or the device stuck on BLE.
static PedalTransitions readSelfTestCommand(bool monitorConnected) {
  PedalTransitions sim;
  if (!monitorConnected) {
    sim.releasedMask = g_simPressed;
    g_simPressed = 0;
    g_simNoUsbHost = false;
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
  } else if (c == 'n') {
    g_simNoUsbHost = true;
    Serial.println(F("SIM USB host treated as absent"));
  } else if (c == 'N') {
    g_simNoUsbHost = false;
    Serial.println(F("SIM USB host detection normal"));
  } else if (c == 'X') {
    Serial.println(F("Clearing BLE bonds and rebooting"));
    Serial.flush();
    bleTransport.clearBonds();
    delay(100);
    NVIC_SystemReset();
  } else if (c == 'T') {
    saveAndApply(hardwareTestConfig(), F("bring-up mapping"));
  } else if (c == 'K') {
    saveAndApply(selfTestConfig(), F("self-test mapping"));
  } else if (c == 'D') {
    saveAndApply(defaultConfig(), F("defaults"));
  } else if (c == 'Z') {
    if (configStore.activeFromStorage()) {
      const uint8_t junk[5] = {0xDE, 0xAD, 0xBE, 0xEF, 0x00};
      const bool ok = slotIO.write(configStore.activeSlot(), junk, sizeof(junk));
      Serial.print(F("CORRUPTED slot "));
      Serial.print(configStore.activeSlot());
      Serial.println(ok ? F(" (takes effect at next boot)") : F(" FAILED"));
    } else {
      Serial.println(F("CORRUPT: nothing stored"));
    }
  } else if (c == 'R') {
    Serial.println(F("Rebooting"));
    Serial.flush();
    delay(100);
    NVIC_SystemReset();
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

static HidTransport* transportFor(ActiveTransport t) {
#if FOOTPEDAL_DIAGNOSTICS
  switch (t) {
    case ActiveTransport::Usb: return &usbOut;
    case ActiveTransport::Ble: return &bleOut;
    case ActiveTransport::None: break;
  }
#else
  switch (t) {
    case ActiveTransport::Usb: return &usbTransport;
    case ActiveTransport::Ble: return &bleTransport;
    case ActiveTransport::None: break;
  }
#endif
  return nullptr;
}

void setup() {
  // USB HID first, so the host sees keyboard + mouse at enumeration.
  usbTransport.begin();

#if FOOTPEDAL_DIAGNOSTICS
  Serial.begin(115200);  // No waiting: the banner prints whenever a monitor connects.
#endif

  bleTransport.begin(FOOTPEDAL_FIRMWARE_REVISION);

  // Load the stored mapping: newest valid slot, else defaults. A missing or
  // corrupt store never stops the device from working as a keyboard/mouse.
  const bool storageMounted = slotIO.begin();
  const LoadResult loaded = storageMounted ? configStore.load() : LoadResult{defaultConfig(), false, kNoSlot, 0, {RecordStatus::Empty, RecordStatus::Empty}};
  mapping.setConfig(loaded.config);
#if FOOTPEDAL_DIAGNOSTICS
  g_load = loaded;
  g_storageMounted = storageMounted;
#endif

  pedals.begin(millis());
}

void loop() {
#if FOOTPEDAL_DIAGNOSTICS
  static bool monitorWasConnected = false;
  const bool monitorConnected = static_cast<bool>(Serial);  // host asserted DTR
  if (monitorConnected && !monitorWasConnected) printBanner();
  monitorWasConnected = monitorConnected;
  const PedalTransitions sim = readSelfTestCommand(monitorConnected);
  const bool usbHostMounted = usbTransport.hostMounted() && !g_simNoUsbHost;
#else
  const bool usbHostMounted = usbTransport.hostMounted();
#endif

  // Pick the single active transport. setTransport() performs the safe switch:
  // all-released reports on the old transport (if it can still take them),
  // clear every held key/button, start the new transport from neutral.
  const ActiveTransport want =
      connection.update(millis(), usbHostMounted, bleTransport.hostReady());
  HidTransport* const wantTransport = transportFor(want);
  if (wantTransport != output.transport()) {
#if FOOTPEDAL_DIAGNOSTICS
    Serial.print(F("TRANSPORT -> "));
    Serial.println(activeTransportName(want));
#endif
    output.setTransport(wantTransport);
  }

  PedalTransitions t = pedals.poll(millis());
#if FOOTPEDAL_DIAGNOSTICS
  t.pressedMask |= sim.pressedMask;
  t.releasedMask |= sim.releasedMask;
#endif
  mapping.apply(t);
#if FOOTPEDAL_DIAGNOSTICS
  if (t.any()) printPedalEvents(t);
#endif
  output.update();

  // Debounce is time-based, so no delay() is needed. yield() also flushes
  // USB serial and lets the USB and BLE tasks run.
  yield();
}
