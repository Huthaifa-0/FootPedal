// Two-slot, verified, power-loss-tolerant configuration storage. Arduino-free.
//
// Two slots hold complete records. A save always writes the slot that does
// NOT hold the active config, reads it back, and decodes it before treating it
// as active, so the last known-good config is never touched. On load, the
// newest valid slot wins; a torn or corrupted slot is simply skipped. If no
// slot is valid, the defaults are used (and nothing is written, to avoid
// needless flash wear).
#pragma once
#include <stdint.h>
#include "config_codec.h"
#include "../config/config_types.h"
#include "../config/config_validation.h"

namespace footpedal {

// Raw slot access. Implemented on flash for the device, in memory for tests.
class SlotIO {
 public:
  virtual ~SlotIO() {}
  // Returns bytes read (0 if the slot is empty or missing).
  virtual uint32_t read(uint8_t slot, uint8_t* buf, uint32_t maxLen) = 0;
  // Replaces the slot's whole contents. Returns false on failure.
  virtual bool write(uint8_t slot, const uint8_t* data, uint32_t len) = 0;
};

constexpr uint8_t kSlotCount = 2;
constexpr uint8_t kNoSlot = 0xFF;

struct LoadResult {
  DeviceConfig config;
  bool fromStorage;                     // false: defaults in use
  uint8_t slot;                         // kNoSlot when using defaults
  uint32_t sequence;
  RecordStatus slotStatus[kSlotCount];  // why each slot was accepted/skipped
};

enum class SaveStatus : uint8_t {
  Saved = 0,
  Unchanged,      // identical to the active config: nothing written
  InvalidConfig,  // rejected before writing
  WriteFailed,    // active config unchanged
  VerifyFailed,   // read-back did not match; active config unchanged
};

const char* saveStatusName(SaveStatus s);

class ConfigStore {
 public:
  explicit ConfigStore(SlotIO& io) : io_(io) {}

  LoadResult load();
  // Validates, writes the inactive slot, verifies, then activates.
  SaveStatus save(const DeviceConfig& config, ConfigError* validationError = nullptr);
  SaveStatus resetToDefaults();

  const DeviceConfig& active() const { return active_; }
  bool activeFromStorage() const { return activeSlot_ != kNoSlot; }
  uint8_t activeSlot() const { return activeSlot_; }
  uint32_t activeSequence() const { return activeSequence_; }

 private:
  SlotIO& io_;
  bool loaded_ = false;
  DeviceConfig active_{};
  uint8_t activeSlot_ = kNoSlot;
  uint32_t activeSequence_ = 0;
};

bool configsEqual(const DeviceConfig& a, const DeviceConfig& b);

}  // namespace footpedal
