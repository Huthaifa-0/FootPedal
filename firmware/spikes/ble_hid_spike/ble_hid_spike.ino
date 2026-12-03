// Milestone 4 compatibility spike: BLE HID (HOGP) keyboard + mouse on the
// bundled Bluefruit52Lib, running alongside USB HID + USB serial (TinyUSB).
// Not product firmware. Driven over USB serial; see the command table below.
//
// Proves: advertise, pair/bond (Just Works), BLE keyboard/mouse reports,
// reconnect after disconnect/reboot, bond clearing, and USB HID coexistence.

#include <Adafruit_TinyUSB.h>
#include <bluefruit.h>

// ---- USB HID (keyboard only; enough to test coexistence) ----
static const uint8_t kUsbDesc[] = {TUD_HID_REPORT_DESC_KEYBOARD(HID_REPORT_ID(1))};
static Adafruit_USBD_HID usbHid;

// ---- BLE ----
static BLEDis bledis;
static BLEHidAdafruit blehid;

static volatile bool g_bleConnected = false;
static volatile uint16_t g_connHandle = BLE_CONN_HANDLE_INVALID;
static volatile uint32_t g_connectedAtMs = 0;
static volatile uint32_t g_securedAtMs = 0;
static uint32_t g_bootMs = 0;

static bool g_bleShift = false, g_bleButton = false, g_usbShift = false;

static void printStatus() {
  Serial.print(F("STATUS uptime_ms="));
  Serial.print(millis());
  Serial.print(F(" usb_mounted="));
  Serial.print(TinyUSBDevice.mounted() ? 1 : 0);
  Serial.print(F(" ble_connected="));
  Serial.print(g_bleConnected ? 1 : 0);
  BLEConnection* c = g_bleConnected ? Bluefruit.Connection(g_connHandle) : nullptr;
  Serial.print(F(" bonded="));
  Serial.print(c && c->bonded() ? 1 : 0);
  Serial.print(F(" secured="));
  Serial.print(c && c->secured() ? 1 : 0);
  if (c) {
    char peer[32] = {0};
    c->getPeerName(peer, sizeof(peer) - 1);
    Serial.print(F(" interval_x1.25ms="));
    Serial.print(c->getConnectionInterval());
    Serial.print(F(" peer=\""));
    Serial.print(peer);
    Serial.print('"');
  }
  Serial.println();
}

static void onConnect(uint16_t conn) {
  g_connHandle = conn;
  g_bleConnected = true;
  g_connectedAtMs = millis();
  g_securedAtMs = 0;
  Serial.print(F("EVENT ble_connected ms_since_boot="));
  Serial.println(g_connectedAtMs - g_bootMs);
}

static void onSecured(uint16_t conn) {
  (void)conn;
  g_securedAtMs = millis();
  Serial.print(F("EVENT ble_secured ms_since_boot="));
  Serial.println(g_securedAtMs - g_bootMs);
}

static void onDisconnect(uint16_t conn, uint8_t reason) {
  (void)conn;
  g_bleConnected = false;
  g_connHandle = BLE_CONN_HANDLE_INVALID;
  g_bleShift = g_bleButton = false;  // logical state cleared on disconnect
  Serial.print(F("EVENT ble_disconnected reason=0x"));
  Serial.println(reason, HEX);
}

static bool bleReady() {
  if (!g_bleConnected) return false;
  BLEConnection* c = Bluefruit.Connection(g_connHandle);
  return c && c->secured();
}

static void bleSendKeyboard() {
  uint8_t keys[6] = {0};
  const bool ok = bleReady() && blehid.keyboardReport(g_connHandle, g_bleShift ? 0x02 : 0x00, keys);
  Serial.print(F("BLE keyboard mods=0x0"));
  Serial.print(g_bleShift ? 2 : 0);
  Serial.println(ok ? F(" sent") : F(" NOT sent"));
}

static void bleSendMouse(int8_t wheel) {
  const bool ok = bleReady() && blehid.mouseReport(g_connHandle, g_bleButton ? 0x01 : 0x00, 0, 0, wheel, 0);
  Serial.print(F("BLE mouse buttons=0x0"));
  Serial.print(g_bleButton ? 1 : 0);
  Serial.print(F(" wheel="));
  Serial.print(wheel);
  Serial.println(ok ? F(" sent") : F(" NOT sent"));
}

static void usbSendKeyboard() {
  uint8_t keys[6] = {0};
  bool ok = false;
  for (int i = 0; i < 20 && !ok; ++i) {  // endpoint may be busy for one interval
    if (TinyUSBDevice.mounted() && usbHid.ready()) ok = usbHid.keyboardReport(1, g_usbShift ? 0x02 : 0x00, keys);
    else delay(1);
  }
  Serial.print(F("USB keyboard mods=0x0"));
  Serial.print(g_usbShift ? 2 : 0);
  Serial.println(ok ? F(" sent") : F(" NOT sent"));
}

static void releaseAll() {
  if (g_bleShift) { g_bleShift = false; bleSendKeyboard(); }
  if (g_bleButton) { g_bleButton = false; bleSendMouse(0); }
  if (g_usbShift) { g_usbShift = false; usbSendKeyboard(); }
}

static void startAdvertising() {
  Bluefruit.Advertising.addFlags(BLE_GAP_ADV_FLAGS_LE_ONLY_GENERAL_DISC_MODE);
  Bluefruit.Advertising.addTxPower();
  Bluefruit.Advertising.addAppearance(BLE_APPEARANCE_HID_KEYBOARD);
  Bluefruit.Advertising.addService(blehid);
  Bluefruit.Advertising.addName();
  Bluefruit.Advertising.restartOnDisconnect(true);
  Bluefruit.Advertising.setInterval(32, 244);  // 20 ms fast, 152.5 ms slow
  Bluefruit.Advertising.setFastTimeout(30);
  Bluefruit.Advertising.start(0);
}

void setup() {
  g_bootMs = millis();
  TinyUSBDevice.setProductDescriptor("FootPedal BLE spike");
  usbHid.setPollInterval(1);
  usbHid.setReportDescriptor(kUsbDesc, sizeof(kUsbDesc));
  usbHid.begin();
  if (TinyUSBDevice.mounted()) {
    TinyUSBDevice.detach();
    delay(10);
    TinyUSBDevice.attach();
  }
  Serial.begin(115200);

  Bluefruit.begin();
  Bluefruit.setTxPower(4);
  Bluefruit.setName("FootPedal");
  Bluefruit.Periph.setConnectCallback(onConnect);
  Bluefruit.Periph.setDisconnectCallback(onDisconnect);
  Bluefruit.Security.setSecuredCallback(onSecured);

  bledis.setManufacturer("FootPedal Project");
  bledis.setModel("XIAO nRF52840");
  bledis.setFirmwareRev("ble-spike-1");
  bledis.begin();
  blehid.begin();  // also requests a 11.25-15 ms connection interval

  startAdvertising();
}

// Commands (one byte each):
//   k / K  BLE Shift down / up        m / M  BLE left button down / up
//   w      BLE scroll down 1          u / U  USB Shift down / up
//   s      status                     x      clear BLE bonds (then reboot)
//   r      reboot                     ?      help
// Serial disconnect releases everything this spike holds.
void loop() {
  static bool wasConnected = false;
  const bool connected = static_cast<bool>(Serial);
  if (connected && !wasConnected) {
    Serial.println(F("FootPedal BLE spike (Bluefruit52Lib 0.21.0, TinyUSB 1.7.0)"));
    printStatus();
  }
  if (!connected && wasConnected) releaseAll();
  wasConnected = connected;

  if (connected && Serial.available() > 0) {
    switch (Serial.read()) {
      case 'k': g_bleShift = true;  bleSendKeyboard(); break;
      case 'K': g_bleShift = false; bleSendKeyboard(); break;
      case 'm': g_bleButton = true;  bleSendMouse(0); break;
      case 'M': g_bleButton = false; bleSendMouse(0); break;
      case 'w': bleSendMouse(-1); break;
      case 'u': g_usbShift = true;  usbSendKeyboard(); break;
      case 'U': g_usbShift = false; usbSendKeyboard(); break;
      case 's': printStatus(); break;
      case 'x':
        Serial.println(F("Clearing bonds and rebooting"));
        Serial.flush();
        Bluefruit.Periph.clearBonds();
        delay(100);
        NVIC_SystemReset();
        break;
      case 'r':
        releaseAll();
        Serial.println(F("Rebooting"));
        Serial.flush();
        delay(100);
        NVIC_SystemReset();
        break;
      case '?':
        Serial.println(F("k/K ble shift, m/M ble button, w ble scroll, u/U usb shift, s status, x clear bonds, r reboot"));
        break;
      default: break;
    }
  }
  yield();
}
