// SlotIO on the nRF52 internal flash file system (LittleFS, "InternalFS").
// The same file system holds Bluefruit's BLE bonds; access is mutex-protected.
// Slots are /footpedal/config0.bin and /footpedal/config1.bin.
#pragma once
#include "config_store.h"

namespace footpedal {

class FlashSlotIO : public SlotIO {
 public:
  // Mounts the file system (idempotent; Bluefruit also mounts it).
  bool begin();
  uint32_t read(uint8_t slot, uint8_t* buf, uint32_t maxLen) override;
  bool write(uint8_t slot, const uint8_t* data, uint32_t len) override;
};

}  // namespace footpedal
