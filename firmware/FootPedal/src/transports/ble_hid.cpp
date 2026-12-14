#include "ble_hid.h"
#include <Arduino.h>
#include <bluefruit.h>
#include <InternalFileSystem.h>
#include "utility/bonding.h"
#include "gatt_peers.h"
#include "pairing_policy.h"

using namespace Adafruit_LittleFS_Namespace;

namespace footpedal {

namespace {

BLEDis bleDis;
BLEHidAdafruit bleHid;

// Written from Bluefruit's BLE task, read from the Arduino loop.
volatile uint16_t g_connHandle = BLE_CONN_HANDLE_INVALID;
volatile bool g_checkServiceChanged = false;  // a link became encrypted
volatile bool g_newPeerAccepted = false;      // a computer paired in the window

PairingPolicy g_policy;
bool g_advertisingDiscoverable = false;
bool g_enabled = true;  // power switch

GattPeerTable g_gattPeers;
const char* const kGattPeersPath = "/footpedal/gatt_peers.bin";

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

// Raw BLE events, called by Bluefruit (BLE task) after its own handling, in
// the order they happen. This is what makes the trust decision race-free.
void onBleEvent(ble_evt_t* evt) {
  const uint16_t conn = evt->evt.gap_evt.conn_handle;
  switch (evt->header.evt_id) {
    case BLE_GAP_EVT_CONNECTED:
      g_policy.onConnected();
      break;
    case BLE_GAP_EVT_SEC_PARAMS_REQUEST:  // a NEW pairing is starting
      g_policy.onPairingStarted();
      break;
    case BLE_GAP_EVT_AUTH_STATUS: {
      const ble_gap_evt_auth_status_t& st = evt->evt.gap_evt.params.auth_status;
      const PairingOutcome o =
          g_policy.onPairingFinished(st.auth_status == BLE_GAP_SEC_STATUS_SUCCESS, millis());
      BLEConnection* c = Bluefruit.Connection(conn);
      if (o == PairingOutcome::Reject && c) {
        // Paired outside the window: forget it (Bluefruit saved the keys just
        // before this callback) and drop the link.
        c->removeBondKey();
        c->disconnect();
      } else if (o == PairingOutcome::Accept) {
        g_newPeerAccepted = true;
      }
      break;
    }
    case BLE_GAP_EVT_CONN_SEC_UPDATE:
      if (evt->evt.gap_evt.params.conn_sec_update.conn_sec.sec_mode.lv >= 2) {
        g_policy.onEncrypted();
        g_checkServiceChanged = true;
      }
      break;
    case BLE_GAP_EVT_DISCONNECTED:
      g_policy.onDisconnected();
      break;
    default:
      break;
  }
}

void peerKey(BLEConnection* c, uint8_t out[kGattAddrSize]) {
  const ble_gap_addr_t a = c->getPeerAddr();  // identity address once bonded
  out[0] = a.addr_type;
  memcpy(out + 1, a.addr, 6);
}

void loadGattPeers() {
  if (!InternalFS.exists(kGattPeersPath)) return;
  File f(InternalFS);
  if (!f.open(kGattPeersPath, FILE_O_READ)) return;
  uint8_t buf[kGattPeerTableMaxBytes];
  const int n = f.read(buf, sizeof(buf));
  f.close();
  if (n > 0) g_gattPeers.decode(buf, static_cast<uint16_t>(n));
}

void saveGattPeers() {
  uint8_t buf[kGattPeerTableMaxBytes];
  const uint16_t n = g_gattPeers.encode(buf);
  InternalFS.remove(kGattPeersPath);  // FILE_O_WRITE appends in this library
  File f(InternalFS);
  if (!f.open(kGattPeersPath, FILE_O_WRITE)) return;
  f.write(reinterpret_cast<const char*>(buf), n);
  f.close();
}

void configureAdvertising(bool discoverable) {
  Bluefruit.Advertising.stop();
  Bluefruit.Advertising.clearData();
  // Discoverable (listed in computers' "Nearby devices") only while the pairing
  // window is open; otherwise still connectable so bonded computers reconnect.
  Bluefruit.Advertising.addFlags(discoverable ? BLE_GAP_ADV_FLAGS_LE_ONLY_GENERAL_DISC_MODE
                                              : BLE_GAP_ADV_FLAG_BR_EDR_NOT_SUPPORTED);
  Bluefruit.Advertising.addTxPower();
  Bluefruit.Advertising.addAppearance(BLE_APPEARANCE_HID_KEYBOARD);
  Bluefruit.Advertising.addService(bleHid);
  Bluefruit.Advertising.addName();
  g_advertisingDiscoverable = discoverable;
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
  Bluefruit.setEventCallback(onBleEvent);

  bleDis.setManufacturer("FootPedal Project");
  bleDis.setModel("XIAO nRF52840");
  bleDis.setFirmwareRev(firmwareRevision);
  bleDis.begin();
  loadGattPeers();
}

void BleHidTransport::beginHid() {
  bleHid.begin();  // also requests a 11.25-15 ms connection interval
}

void BleHidTransport::startAdvertising() {
  configureAdvertising(g_policy.windowOpen(millis()));
  Bluefruit.Advertising.restartOnDisconnect(true);
  Bluefruit.Advertising.setInterval(32, 244);  // 20 ms fast, 152.5 ms slow
  Bluefruit.Advertising.setFastTimeout(30);
  Bluefruit.Advertising.start(0);
}

void BleHidTransport::service(uint32_t nowMs) {
  // Keep discoverability in step with the pairing window.
  const bool open = g_policy.windowOpen(nowMs);
  if (open != g_advertisingDiscoverable) {
    configureAdvertising(open);
    // Off by the power switch: advertising stays stopped.
    if (g_enabled && !connected()) Bluefruit.Advertising.start(0);  // else restarts on disconnect
  }

  BLEConnection* c = currentConnection();
  if (g_newPeerAccepted && c) {
    // Fresh pairing: the computer just read the current table, no notice needed.
    g_newPeerAccepted = false;
    g_checkServiceChanged = false;
    uint8_t key[kGattAddrSize];
    peerKey(c, key);
    g_gattPeers.record(key, kGattLayoutVersion);
    saveGattPeers();
  } else if (g_checkServiceChanged && c && g_policy.trusted()) {
    g_checkServiceChanged = false;
    uint8_t key[kGattAddrSize];
    peerKey(c, key);
    if (g_gattPeers.needsServiceChanged(key, kGattLayoutVersion)) {
      // Ask the computer to rediscover all services. Fails harmlessly if it
      // never enabled Service Changed indications.
      sd_ble_gatts_service_changed(g_connHandle, 0x0001, 0xFFFF);
      g_gattPeers.record(key, kGattLayoutVersion);
      saveGattPeers();
    }
  }
}

uint16_t BleHidTransport::openPairingWindow(uint32_t nowMs) {
  g_policy.openWindow(nowMs);
  return static_cast<uint16_t>(kPairingWindowMs / 1000);
}

uint16_t BleHidTransport::pairingSecondsLeft(uint32_t nowMs) { return g_policy.secondsLeft(nowMs); }

bool BleHidTransport::noBondsStored() {
  File dir(InternalFS);
  if (!dir.open(BOND_DIR_PRPH, FILE_O_READ)) return true;
  File entry = dir.openNextFile();
  const bool empty = !entry;
  if (entry) entry.close();
  dir.close();
  return empty;
}

bool BleHidTransport::trusted() { return currentConnection() != nullptr && g_policy.trusted(); }

bool BleHidTransport::connected() { return currentConnection() != nullptr; }

void BleHidTransport::setEnabled(bool on) {
  if (on == g_enabled) return;
  g_enabled = on;
  if (on) {
    Bluefruit.Advertising.restartOnDisconnect(true);
    Bluefruit.Advertising.start(0);
  } else {
    Bluefruit.Advertising.restartOnDisconnect(false);
    Bluefruit.Advertising.stop();
    const uint16_t h = g_connHandle;
    if (h != BLE_CONN_HANDLE_INVALID) Bluefruit.disconnect(h);
  }
}

bool BleHidTransport::enabled() const { return g_enabled; }

bool BleHidTransport::bonded() {
  BLEConnection* c = currentConnection();
  return c && c->bonded();
}

bool BleHidTransport::hostReady() {
  if (!g_enabled) return false;  // switched off: never chosen for output, even while disconnecting
  BLEConnection* c = currentConnection();
  return c && c->secured() && g_policy.trusted();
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
