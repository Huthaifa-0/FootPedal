// Host unit tests: which bonded computers need a GATT Service Changed indication.
#include <cstdint>
#include <cstring>
#include "test_common.h"
#include "../../firmware/FootPedal/src/transports/gatt_peers.h"

using namespace footpedal;

static void addr(uint8_t out[7], uint8_t n) { for (int i = 0; i < 7; ++i) out[i] = static_cast<uint8_t>(n + i); }

static void unknown_peer_needs_notify_until_recorded() {
  GattPeerTable t;
  uint8_t a[7]; addr(a, 1);
  CHECK(t.needsServiceChanged(a, 2));
  t.record(a, 2);
  CHECK(!t.needsServiceChanged(a, 2));
  CHECK(t.needsServiceChanged(a, 3));   // after a firmware update that changes the layout
}

static void table_is_bounded_and_evicts_the_oldest() {
  GattPeerTable t;
  uint8_t a[7];
  for (uint8_t i = 0; i < kGattPeerSlots + 2; ++i) { addr(a, static_cast<uint8_t>(10 * i)); t.record(a, 2); }
  CHECK(t.count() == kGattPeerSlots);
  addr(a, 0);  CHECK(t.needsServiceChanged(a, 2));   // first two evicted
  addr(a, 10); CHECK(t.needsServiceChanged(a, 2));
  addr(a, 90); CHECK(!t.needsServiceChanged(a, 2));
}

static void re_recording_refreshes_without_duplicating() {
  GattPeerTable t;
  uint8_t a[7]; addr(a, 5);
  t.record(a, 1); t.record(a, 2);
  CHECK(t.count() == 1 && !t.needsServiceChanged(a, 2));
}

static void encode_decode_roundtrip_and_rejects_garbage() {
  GattPeerTable t, u;
  uint8_t a[7];
  for (uint8_t i = 0; i < 3; ++i) { addr(a, static_cast<uint8_t>(i * 20)); t.record(a, static_cast<uint8_t>(i + 1)); }
  uint8_t buf[kGattPeerTableMaxBytes];
  const uint16_t n = t.encode(buf);
  CHECK(u.decode(buf, n) && u.count() == 3);
  addr(a, 40); CHECK(!u.needsServiceChanged(a, 3) && u.needsServiceChanged(a, 4));
  GattPeerTable v;
  buf[0] ^= 0xFF;
  CHECK(!v.decode(buf, n) && v.count() == 0);         // bad magic: start empty (everyone gets notified)
  CHECK(!v.decode(buf, 1));
}

int main() {
  RUN(unknown_peer_needs_notify_until_recorded);
  RUN(table_is_bounded_and_evicts_the_oldest);
  RUN(re_recording_refreshes_without_duplicating);
  RUN(encode_decode_roundtrip_and_rejects_garbage);
  FINISH("gatt-peers");
}
