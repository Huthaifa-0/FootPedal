#include "ble_hid.h"
#include <Arduino.h>
#include <bluefruit.h>

namespace footpedal {

namespace {

BLEDis bleDis;
BLEHidAdafruit bleHid;

// Written from Bluefruit's BLE task, read from the Arduino loop.
volatile uint16_t g_connHandle = BLE_CONN_HANDLE_INVALID;

void onConnect(uint16_t conn) { g_connHandle = conn; }
void onDisconnect(uint16_t conn, uint8_t reason) {
  (void)conn;
  (void)reason;
  g_connHandle = BLE_CONN_HANDLE_INVALID;
}

BLEConnection* currentConnection() {
  const uint16_t h = g_connHandle;
  if (h == BLE_CONN_HANDLE_INVALID) return nullptr;
  BLEConnection* c = Bluefruit.Connection(h);
  return (c && c->connected()) ? c : nullptr;
}

}  // namespace

void BleHidTransport::beginStack(const char* firmwareRevision) {
  // ATT MTU up to 247 so a configuration frame fits one notification.
  Bluefruit.configPrphBandwidth(BANDWIDTH_MAX);
  Bluefruit.begin();
  Bluefruit.setTxPower(4);
  Bluefruit.setName("FootPedal");
  Bluefruit.Periph.setConnectCallback(onConnect);
  Bluefruit.Periph.setDisconnectCallback(onDisconnect);

  bleDis.setManufacturer("FootPedal Project");
  bleDis.setModel("XIAO nRF52840");
  bleDis.setFirmwareRev(firmwareRevision);
  bleDis.begin();
}

void BleHidTransport::beginHid() {
  bleHid.begin();  // also requests a 11.25-15 ms connection interval
}

void BleHidTransport::startAdvertising() {
  Bluefruit.Advertising.addFlags(BLE_GAP_ADV_FLAGS_LE_ONLY_GENERAL_DISC_MODE);
  Bluefruit.Advertising.addTxPower();
  Bluefruit.Advertising.addAppearance(BLE_APPEARANCE_HID_KEYBOARD);
  Bluefruit.Advertising.addService(bleHid);
  Bluefruit.Advertising.addName();
  Bluefruit.Advertising.restartOnDisconnect(true);
  Bluefruit.Advertising.setInterval(32, 244);  // 20 ms fast, 152.5 ms slow
  Bluefruit.Advertising.setFastTimeout(30);
  Bluefruit.Advertising.start(0);
}

bool BleHidTransport::connected() { return currentConnection() != nullptr; }

bool BleHidTransport::bonded() {
  BLEConnection* c = currentConnection();
  return c && c->bonded();
}

bool BleHidTransport::hostReady() {
  BLEConnection* c = currentConnection();
  return c && c->secured();
}

void BleHidTransport::clearBonds() { Bluefruit.Periph.clearBonds(); }

bool BleHidTransport::sendKeyboard(const KeyboardReport& report) {
  const uint16_t h = g_connHandle;
  if (h == BLE_CONN_HANDLE_INVALID) return false;
  uint8_t keys[hid::kMaxReportKeys];
  for (uint8_t i = 0; i < hid::kMaxReportKeys; ++i) keys[i] = report.keys[i];
  return bleHid.keyboardReport(h, report.modifiers, keys);
}

bool BleHidTransport::sendMouse(uint8_t buttons, int8_t wheel, int8_t pan) {
  const uint16_t h = g_connHandle;
  if (h == BLE_CONN_HANDLE_INVALID) return false;
  return bleHid.mouseReport(h, buttons, 0, 0, wheel, pan);
}

}  // namespace footpedal
