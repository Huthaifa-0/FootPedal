// Which bonded computers have seen the current GATT layout. Arduino-free.
//
// Hosts cache a bonded device's GATT table. When a firmware update changes the
// services (kGattLayoutVersion goes up), each bonded computer must be sent a
// Service Changed indication once, or it keeps using the stale table (macOS
// then refuses the new characteristics). This table remembers, per peer
// identity address, the layout version that computer last saw. It is small
// and bounded; a computer that drops out of it simply gets notified again,
// which is harmless.
#pragma once
#include <stdint.h>

namespace footpedal {

// Bump when services/characteristics are added, removed or reordered.
// 1 = HID + Device Information (Milestones 5-6); 2 = + configuration service.
constexpr uint8_t kGattLayoutVersion = 2;
constexpr uint8_t kGattPeerSlots = 8;
constexpr uint8_t kGattAddrSize = 7;  // address type + 6 address bytes
constexpr uint16_t kGattPeerTableMaxBytes = 2 + kGattPeerSlots * (kGattAddrSize + 1);

class GattPeerTable {
 public:
  bool needsServiceChanged(const uint8_t addr[kGattAddrSize], uint8_t layoutVersion) const;
  void record(const uint8_t addr[kGattAddrSize], uint8_t layoutVersion);
  uint8_t count() const { return count_; }

  uint16_t encode(uint8_t* out) const;  // at most kGattPeerTableMaxBytes
  // False (and an empty table) if the data is not a valid table.
  bool decode(const uint8_t* in, uint16_t len);

 private:
  struct Entry {
    uint8_t addr[kGattAddrSize];
    uint8_t version;
  };
  int find(const uint8_t addr[kGattAddrSize]) const;
  Entry entries_[kGattPeerSlots] = {};  // oldest first
  uint8_t count_ = 0;
};

}  // namespace footpedal
