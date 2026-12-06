#include "gatt_peers.h"
#include <string.h>

namespace footpedal {

namespace {
const uint8_t kMagic = 0x47;  // 'G'
}

int GattPeerTable::find(const uint8_t addr[kGattAddrSize]) const {
  for (uint8_t i = 0; i < count_; ++i)
    if (memcmp(entries_[i].addr, addr, kGattAddrSize) == 0) return i;
  return -1;
}

bool GattPeerTable::needsServiceChanged(const uint8_t addr[kGattAddrSize], uint8_t layoutVersion) const {
  const int i = find(addr);
  return i < 0 || entries_[i].version < layoutVersion;
}

void GattPeerTable::record(const uint8_t addr[kGattAddrSize], uint8_t layoutVersion) {
  int i = find(addr);
  if (i >= 0) {
    // Move to the newest position.
    const Entry e = entries_[i];
    memmove(&entries_[i], &entries_[i + 1], (count_ - i - 1) * sizeof(Entry));
    entries_[count_ - 1] = e;
    entries_[count_ - 1].version = layoutVersion;
    return;
  }
  if (count_ == kGattPeerSlots) {  // evict the oldest
    memmove(&entries_[0], &entries_[1], (kGattPeerSlots - 1) * sizeof(Entry));
    --count_;
  }
  memcpy(entries_[count_].addr, addr, kGattAddrSize);
  entries_[count_].version = layoutVersion;
  ++count_;
}

uint16_t GattPeerTable::encode(uint8_t* out) const {
  out[0] = kMagic;
  out[1] = count_;
  uint16_t n = 2;
  for (uint8_t i = 0; i < count_; ++i) {
    memcpy(out + n, entries_[i].addr, kGattAddrSize);
    out[n + kGattAddrSize] = entries_[i].version;
    n = static_cast<uint16_t>(n + kGattAddrSize + 1);
  }
  return n;
}

bool GattPeerTable::decode(const uint8_t* in, uint16_t len) {
  count_ = 0;
  if (len < 2 || in[0] != kMagic || in[1] > kGattPeerSlots) return false;
  if (len != 2 + in[1] * (kGattAddrSize + 1)) return false;
  for (uint8_t i = 0; i < in[1]; ++i) {
    const uint8_t* e = in + 2 + i * (kGattAddrSize + 1);
    memcpy(entries_[i].addr, e, kGattAddrSize);
    entries_[i].version = e[kGattAddrSize];
  }
  count_ = in[1];
  return true;
}

}  // namespace footpedal
