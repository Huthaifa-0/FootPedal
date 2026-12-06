#include "ble_config.h"
#include <Arduino.h>
#include <bluefruit.h>
#include <string.h>

namespace footpedal {

namespace {

// UUIDs, least-significant byte first (Bluefruit order).
const uint8_t kServiceUuid[16] = {0x9D, 0xEC, 0x80, 0x23, 0xA6, 0x94, 0xAF, 0xA5,
                                  0x49, 0x4B, 0x40, 0xF6, 0x01, 0x00, 0x50, 0x29};
const uint8_t kRequestUuid[16] = {0x9D, 0xEC, 0x80, 0x23, 0xA6, 0x94, 0xAF, 0xA5,
                                  0x49, 0x4B, 0x40, 0xF6, 0x02, 0x00, 0x50, 0x29};
const uint8_t kResponseUuid[16] = {0x9D, 0xEC, 0x80, 0x23, 0xA6, 0x94, 0xAF, 0xA5,
                                   0x49, 0x4B, 0x40, 0xF6, 0x03, 0x00, 0x50, 0x29};

BLEService configService(kServiceUuid);
BLECharacteristic requestChr(kRequestUuid);
BLECharacteristic responseChr(kResponseUuid);

// One-request mailbox. Written from Bluefruit's callback task, consumed by
// the Arduino loop. A host waits for each response before sending the next
// request; one that arrives while the mailbox is full is dropped and the host
// resends it after its timeout (the retry cache makes that safe).
volatile bool g_pending = false;
uint8_t g_request[kBleConfigMaxFrame];
uint16_t g_requestLen = 0;
uint16_t g_requestConn = BLE_CONN_HANDLE_INVALID;

void onRequestWrite(uint16_t conn, BLECharacteristic* chr, uint8_t* data, uint16_t len) {
  (void)chr;
  if (g_pending || len > sizeof(g_request)) return;
  BLEConnection* c = Bluefruit.Connection(conn);
  if (!c || !c->secured()) return;  // the stack already enforces this; belt and braces
  memcpy(g_request, data, len);
  g_requestLen = len;
  g_requestConn = conn;
  g_pending = true;
}

}  // namespace

void BleConfigService::begin() {
  configService.begin();

  requestChr.setProperties(CHR_PROPS_WRITE);
  requestChr.setPermission(SECMODE_NO_ACCESS, SECMODE_ENC_NO_MITM);
  requestChr.setMaxLen(kBleConfigMaxFrame);
  requestChr.setWriteCallback(onRequestWrite);
  requestChr.begin();

  responseChr.setProperties(CHR_PROPS_NOTIFY);
  responseChr.setPermission(SECMODE_ENC_NO_MITM, SECMODE_NO_ACCESS);
  responseChr.setMaxLen(kBleConfigMaxFrame);
  responseChr.begin();
}

void BleConfigService::addToScanResponse() { Bluefruit.ScanResponse.addService(configService); }

void BleConfigService::service(uint32_t nowMs) {
  if (!g_pending) return;
  if (!link_.trusted()) {  // encrypted is not enough: the computer must be approved
    g_pending = false;
    return;
  }
  static Frame request, response;
  if (!parseFrame(g_request, g_requestLen, request))
    ProtocolEngine::badFrameResponse(response);
  else
    engine_.handle(request, nowMs, response);

  uint8_t raw[kMaxFrameSize];
  uint32_t n = buildFrame(response, raw);
  BLEConnection* c = Bluefruit.Connection(g_requestConn);
  if (c && c->connected()) {
    const uint16_t room = c->getMtu() > 3 ? static_cast<uint16_t>(c->getMtu() - 3) : 0;
    if (n > room) {  // link MTU too small for this response: say so in a short frame
      Frame tooBig = response;
      tooBig.status = static_cast<uint8_t>(ProtocolStatus::Unsupported);
      tooBig.length = 0;
      n = buildFrame(tooBig, raw);
    }
    if (n <= room) responseChr.notify(g_requestConn, raw, static_cast<uint16_t>(n));
  }
  g_pending = false;
}

}  // namespace footpedal
