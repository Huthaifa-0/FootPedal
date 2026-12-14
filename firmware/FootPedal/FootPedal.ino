// FootPedal firmware — Milestone 7: configuration protocol over USB serial and BLE.
// Pedals -> debounce -> mapping engine -> input state -> output manager ->
// exactly one active transport (USB has priority, BLE fallback).
// The mapping is loaded from flash at boot (two verified slots, defaults if
// neither is valid). The optional configurator reads and changes it through
// the configuration protocol on the USB serial port or an encrypted BLE GATT
// service (docs/CONFIGURATION_PROTOCOL.md).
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
#include "src/protocol/config_protocol.h"
#include "src/protocol/serial_channel.h"
#include "src/transports/ble_config.h"
#include "src/power/power_policy.h"
#include "src/power/power_hw.h"

// Diagnostics builds add serial text output and self-test commands that can
// simulate pedal presses, clear Bluetooth pairings and corrupt storage. They
// are for development only, so they are OFF unless asked for:
//   tools/build_firmware.sh --diagnostics
#ifndef FOOTPEDAL_DIAGNOSTICS
#define FOOTPEDAL_DIAGNOSTICS 0
#endif

#define FOOTPEDAL_FIRMWARE_REVISION "m8-dev"

using namespace footpedal;

static PedalInput pedals;
static InputState inputState;
static MappingEngine mapping(inputState);
static OutputManager output(inputState);
static UsbHidTransport usbTransport;
static BleHidTransport bleTransport;
static ConnectionManager connection;
static PowerPolicy power;  // Bluetooth power switch on D3
static FlashSlotIO slotIO;
static ConfigStore configStore(slotIO);

// Configuration protocol: the engine reads live device facts through these hooks.
class DeviceProtocolHooks : public ProtocolHooks {
 public:
  void fillStatus(DeviceStatusInfo& info) override;
  void applyConfig(const DeviceConfig& config) override { mapping.setConfig(config); }
  bool clearBonds() override { bleTransport.clearBonds(); return true; }
  uint16_t openPairingWindow() override { return bleTransport.openPairingWindow(millis()); }
  void setTestMode(const void* who, bool on) override;
  bool testMode() const { return testModeOwners_ != 0; }

 private:
  uint8_t testModeOwners_ = 0;  // bit 0: USB serial engine, bit 1: BLE engine
};
static DeviceProtocolHooks protocolHooks;
// One engine per channel; the lock lets only one of them stage an update.
static StagingLock stagingLock;
static constexpr uint16_t kCapabilities = 0x7;  // USB HID | BLE HID | BLE configuration
static ProtocolEngine protocol(configStore, protocolHooks, FOOTPEDAL_FIRMWARE_REVISION,
                               kMaxFramePayload, kCapabilities, &stagingLock);
static SerialConfigChannel serialConfig(protocol);
static ProtocolEngine bleProtocol(configStore, protocolHooks, FOOTPEDAL_FIRMWARE_REVISION,
                                  kBleConfigMaxPayload, kCapabilities, &stagingLock);
static BleConfigService bleConfig(bleProtocol, bleTransport);

class SerialSink : public ByteSink {
 public:
  void writeBytes(const uint8_t* d, uint32_t n) override { Serial.write(d, n); }
};
static SerialSink serialSink;

#if FOOTPEDAL_DIAGNOSTICS
static LoadResult g_load;           // what boot-time loading found
static bool g_storageMounted = false;
static uint8_t g_simPressed = 0;  // pedals held by the serial self-test
static bool g_simNoUsbHost = false;  // self-test: treat the USB host as absent
// Serial port mode: text diagnostics until the host sends 0x00, then binary
// protocol frames only, until the serial connection closes.
static bool g_protocolMode = false;

class NullPrint : public Print {
 public:
  size_t write(uint8_t) override { return 1; }
  size_t write(const uint8_t*, size_t n) override { return n; }
};
static NullPrint g_nullPrint;
// Diagnostics output: silenced in protocol mode so text never mixes with frames.
static Print& diag() { return g_protocolMode ? static_cast<Print&>(g_nullPrint) : static_cast<Print&>(Serial); }

static void printHex2(uint8_t v) {
  if (v < 0x10) diag().print('0');
  diag().print(v, HEX);
}

// Wraps a real transport and prints every report its host actually gets.
class LoggingTransport : public HidTransport {
 public:
  LoggingTransport(HidTransport& inner, const char* label) : inner_(inner), label_(label) {}
  bool ready() override { return inner_.ready(); }
  bool sendKeyboard(const KeyboardReport& r) override {
    const bool ok = inner_.sendKeyboard(r);
    if (ok) {
      diag().print(F("  -> "));
      diag().print(label_);
      diag().print(F(" keyboard: mods=0x"));
      printHex2(r.modifiers);
      diag().print(F(" keys="));
      for (uint8_t i = 0; i < hid::kMaxReportKeys; ++i) {
        printHex2(r.keys[i]);
        diag().print(i + 1 < hid::kMaxReportKeys ? ' ' : '\n');
      }
    }
    return ok;
  }
  bool sendMouse(uint8_t buttons, int8_t wheel, int8_t pan) override {
    const bool ok = inner_.sendMouse(buttons, wheel, pan);
    if (ok) {
      diag().print(F("  -> "));
      diag().print(label_);
      diag().print(F(" mouse: buttons=0x"));
      printHex2(buttons);
      diag().print(F(" wheel="));
      diag().print(wheel);
      diag().print(F(" pan="));
      diag().println(pan);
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
  diag().print(F("Storage: "));
  if (!g_storageMounted) {
    diag().println(F("UNAVAILABLE (file system not mounted), using defaults"));
    return;
  }
  if (configStore.activeFromStorage()) {
    diag().print(F("active slot="));
    diag().print(configStore.activeSlot());
    diag().print(F(" seq="));
    diag().print(configStore.activeSequence());
  } else {
    diag().print(F("nothing stored, using defaults"));
  }
  diag().print(F(" (at boot: slot0="));
  diag().print(recordStatusName(g_load.slotStatus[0]));
  diag().print(F(" slot1="));
  diag().print(recordStatusName(g_load.slotStatus[1]));
  diag().println(')');
}

static void printPedalMapping(uint8_t i) {
  const PedalMapping& m = mapping.config().pedals[i];
  diag().print(F("Pedal "));
  diag().print(i + 1);
  diag().print(m.enabled ? F(": ") : F(": (disabled) "));
  switch (m.action.type) {
    case ActionType::Keyboard:
      diag().print(F("key mods=0x"));
      printHex2(m.action.modifiers);
      diag().print(F(" key=0x"));
      printHex2(m.action.key);
      break;
    case ActionType::MouseButton:
      diag().print(F("mouse button=0x"));
      printHex2(m.action.mouseButton);
      break;
    case ActionType::Scroll:
      diag().print(F("scroll vertical="));
      diag().print(m.action.scrollVertical);
      diag().print(F(" horizontal="));
      diag().print(m.action.scrollHorizontal);
      break;
    default:
      diag().print(F("none"));
      break;
  }
  diag().println();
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
  diag().print(F("SAVE "));
  diag().print(what);
  diag().print(F(": "));
  diag().print(saveStatusName(st));
  if (st == SaveStatus::InvalidConfig) {
    diag().print(' ');
    diag().print(configErrorName(err));
  }
  if (st == SaveStatus::Saved) {
    diag().print(F(" slot="));
    diag().print(configStore.activeSlot());
    diag().print(F(" seq="));
    diag().print(configStore.activeSequence());
  }
  diag().println();
  mapping.setConfig(configStore.active());  // safe while pedals are held
}

static void printBanner() {
  diag().println(F("FootPedal (M7: configuration protocol) " FOOTPEDAL_FIRMWARE_REVISION));
  printStorage();
  for (uint8_t i = 0; i < kPedalCount; ++i) printPedalMapping(i);
  diag().print(F("Active transport: "));
  diag().println(activeTransportName(connection.active()));
  diag().print(F("USB host: "));
  diag().print(usbTransport.hostMounted() ? F("mounted") : F("not mounted"));
  diag().println(g_simNoUsbHost ? F(" (self-test: treated as absent)") : F(""));
  diag().print(F("BLE host: connected="));
  diag().print(bleTransport.connected() ? 1 : 0);
  diag().print(F(" bonded="));
  diag().print(bleTransport.bonded() ? 1 : 0);
  diag().print(F(" trusted="));
  diag().println(bleTransport.trusted() ? 1 : 0);
  diag().print(F("Test mode (nothing sent): "));
  diag().println(protocolHooks.testMode() ? F("on") : F("off"));
  diag().print(F("Bluetooth pairing window: "));
  const uint16_t pairSecs = bleTransport.pairingSecondsLeft(millis());
  if (pairSecs) {
    diag().print(pairSecs);
    diag().println(F(" s left"));
  } else {
    diag().println(F("closed"));
  }
  diag().print(F("Self-test holds: 0x"));
  printHex2(g_simPressed);
  diag().println();
  diag().print(F("Pins now (1=open, 0=to GND): D0="));
  diag().print(digitalRead(D0));
  diag().print(F(" D1="));
  diag().print(digitalRead(D1));
  diag().print(F(" D2="));
  diag().println(digitalRead(D2));
  diag().print(F("Power switch (D3): reads "));
  diag().print(digitalRead(kPowerSwitchPin) == HIGH ? F("HIGH") : F("LOW"));
  diag().print(powerSwitchOnRaw() ? F(" -> Bluetooth on") : F(" -> Bluetooth off"));
  diag().print(F(", USB power: "));
  diag().println(usbPowered() ? F("yes") : F("no"));
  diag().print(F("Pedal wiring:"));
  for (uint8_t i = 0; i < kPedalCount; ++i) {
    diag().print(F(" pedal "));
    diag().print(i + 1);
    diag().print('=');
    diag().print(pedalPinName(i));
  }
  diag().println();
}

// Serial self-test (diagnostics builds only). One command per loop pass:
//   a / b / c  press pedal 1 / 2 / 3     A / B / C  release it
//   n          treat the USB host as absent (forces BLE fallback)
//   N          back to normal USB detection
//   X          clear all BLE bonds, then reboot (hosts must pair again)
//   W          open the Bluetooth pairing window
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
  if (g_protocolMode) return sim;  // bytes belong to the protocol channel
  if (Serial.available() <= 0) return sim;
  const int c = Serial.read();
  if (c == 0x00) {
    g_protocolMode = true;  // configurator connected: binary frames from now on
    return sim;
  }
  if (c >= 'a' && c < 'a' + kPedalCount) {
    const uint8_t bit = 1u << (c - 'a');
    if (!(g_simPressed & bit)) {
      g_simPressed |= bit;
      sim.pressedMask = bit;
      diag().print(F("SIM "));
    }
  } else if (c >= 'A' && c < 'A' + kPedalCount) {
    const uint8_t bit = 1u << (c - 'A');
    if (g_simPressed & bit) {
      g_simPressed &= static_cast<uint8_t>(~bit);
      sim.releasedMask = bit;
      diag().print(F("SIM "));
    }
  } else if (c == 'n') {
    g_simNoUsbHost = true;
    diag().println(F("SIM USB host treated as absent"));
  } else if (c == 'N') {
    g_simNoUsbHost = false;
    diag().println(F("SIM USB host detection normal"));
  } else if (c == 'W') {
    diag().print(F("Pairing window open for "));
    diag().print(bleTransport.openPairingWindow(millis()));
    diag().println(F(" s"));
  } else if (c == 'X') {
    diag().println(F("Clearing BLE bonds and rebooting"));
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
      diag().print(F("CORRUPTED slot "));
      diag().print(configStore.activeSlot());
      diag().println(ok ? F(" (takes effect at next boot)") : F(" FAILED"));
    } else {
      diag().println(F("CORRUPT: nothing stored"));
    }
  } else if (c == 'R') {
    diag().println(F("Rebooting"));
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
      diag().print(F("Pedal "));
      diag().print(i + 1);
      diag().println((t.pressedMask & bit) ? F(" pressed") : F(" released"));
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

void DeviceProtocolHooks::fillStatus(DeviceStatusInfo& info) {
  info.activeTransport = static_cast<uint8_t>(connection.active());
  info.usbMounted = usbTransport.hostMounted();
  info.bleConnected = bleTransport.connected();
  info.bleSecured = bleTransport.hostReady();
  info.bleBonded = bleTransport.bonded();
  info.pedalsPressed = pedals.pressedMask();
#if FOOTPEDAL_DIAGNOSTICS
  info.pedalsPressed |= g_simPressed;
#endif
  info.batteryPercent = 0xFF;  // Milestone 9
  info.uptimeMs = millis();
  info.pairingSecondsLeft = bleTransport.pairingSecondsLeft(millis());
  info.testMode = testMode();
  info.bluetoothSwitchOff = !power.switchOn();
}

void DeviceProtocolHooks::setTestMode(const void* who, bool on) {
  const uint8_t bit = (who == &bleProtocol) ? 2 : 1;
  testModeOwners_ = on ? (testModeOwners_ | bit) : (testModeOwners_ & ~bit);
  output.setSuppressed(testModeOwners_ != 0);
}

// Feed received bytes to the protocol channel and handle a closed connection.
static void serviceConfigChannel(bool serialConnected, bool protocolActive) {
  static bool wasConnected = false;
  if (wasConnected && !serialConnected) serialConfig.reset();
  wasConnected = serialConnected;
  if (!serialConnected || !protocolActive) return;
  // Bounded per loop so pedal handling never waits long on a busy channel.
  for (int i = 0; i < 128 && Serial.available() > 0; ++i)
    serialConfig.onByte(static_cast<uint8_t>(Serial.read()), millis(), serialSink);
}

void setup() {
  // USB HID first, so the host sees keyboard + mouse at enumeration.
  usbTransport.begin();

  Serial.begin(115200);  // configuration protocol (and diagnostics, if enabled)

  // Service order defines the GATT attribute table. Hosts cache it for bonded
  // devices, so keep it stable (docs/CONFIGURATION_PROTOCOL.md, 1.2).
  bleTransport.beginStack(FOOTPEDAL_FIRMWARE_REVISION);
  bleConfig.begin();
  bleTransport.beginHid();
  bleConfig.addToScanResponse();
  bleTransport.startAdvertising();

  // Bluetooth power switch: off at power-up (or on waking from sleep with it
  // still off) means Bluetooth stays off; on battery the loop then sleeps.
  powerSwitchBegin();
  power.begin(millis(), powerSwitchOnRaw());
  if (!power.switchOn()) bleTransport.setEnabled(false);

  // Load the stored mapping: newest valid slot, else defaults. A missing or
  // corrupt store never stops the device from working as a keyboard/mouse.
  const bool storageMounted = slotIO.begin();
  const LoadResult loaded = storageMounted ? configStore.load() : LoadResult{defaultConfig(), false, kNoSlot, 0, {RecordStatus::Empty, RecordStatus::Empty}};
  mapping.setConfig(loaded.config);
  protocol.setBootSlotStatus(loaded.slotStatus[0], loaded.slotStatus[1]);
  bleProtocol.setBootSlotStatus(loaded.slotStatus[0], loaded.slotStatus[1]);
#if FOOTPEDAL_DIAGNOSTICS
  g_load = loaded;
  g_storageMounted = storageMounted;
#endif

  pedals.begin(millis());

  // Bluetooth pairing window: hold pedals 1 and 3 while powering up, or the
  // first power-up before any computer has been paired. (Pedals held at
  // power-up are ignored until released, so the gesture sends no keys.)
  if (power.switchOn() &&
      ((pedals.heldAtStartMask() & 0x5) == 0x5 || bleTransport.noBondsStored()))
    bleTransport.openPairingWindow(millis());
  if (power.switchOn()) showPowerChange(true);
}

void loop() {
#if FOOTPEDAL_DIAGNOSTICS
  static bool monitorWasConnected = false;
  const bool monitorConnected = static_cast<bool>(Serial);  // host asserted DTR
  if (!monitorConnected && monitorWasConnected) g_protocolMode = false;
  if (monitorConnected && !monitorWasConnected) printBanner();
  monitorWasConnected = monitorConnected;
  const PedalTransitions sim = readSelfTestCommand(monitorConnected);
  serviceConfigChannel(monitorConnected, g_protocolMode);
  const bool usbHostMounted = usbTransport.hostMounted() && !g_simNoUsbHost;
#else
  serviceConfigChannel(static_cast<bool>(Serial), true);  // always protocol mode
  const bool usbHostMounted = usbTransport.hostMounted();
#endif
  protocol.tick(millis());

  // BLE configuration channel: a dropped link discards its staged update.
  static bool bleWasConnected = false;
  const bool bleConnected = bleTransport.connected();
  if (bleWasConnected && !bleConnected) bleProtocol.channelClosed();
  bleWasConnected = bleConnected;
  bleTransport.service(millis());
  bleConfig.service(millis());
  bleProtocol.tick(millis());

  // Bluetooth power switch (src/power/power_policy.h).
  const PowerDecision pd = power.update(millis(), powerSwitchOnRaw(), usbPowered());
  if (pd.bluetoothAllowed != bleTransport.enabled() || pd.sleepNow) {
    // Release everything on the live Bluetooth link before it goes away.
    if (output.transport() == transportFor(ActiveTransport::Ble)) output.setTransport(nullptr);
    if (pd.sleepNow) {
      output.setTransport(nullptr);
      bleTransport.setEnabled(false);
      showPowerChange(false);
      enterSystemOff();
    }
    bleTransport.setEnabled(pd.bluetoothAllowed);
    showPowerChange(pd.bluetoothAllowed);
#if FOOTPEDAL_DIAGNOSTICS
    diag().println(pd.bluetoothAllowed ? F("POWER SWITCH: Bluetooth on") : F("POWER SWITCH: Bluetooth off"));
#endif
  }

  // Pick the single active transport. setTransport() performs the safe switch:
  // all-released reports on the old transport (if it can still take them),
  // clear every held key/button, start the new transport from neutral.
  const ActiveTransport want =
      connection.update(millis(), usbHostMounted, bleTransport.hostReady());
  HidTransport* const wantTransport = transportFor(want);
  if (wantTransport != output.transport()) {
#if FOOTPEDAL_DIAGNOSTICS
    diag().print(F("TRANSPORT -> "));
    diag().println(activeTransportName(want));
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
