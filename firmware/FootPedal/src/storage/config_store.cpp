#include "config_store.h"
#include "../config/config_defaults.h"

namespace footpedal {

bool configsEqual(const DeviceConfig& a, const DeviceConfig& b) {
  if (a.schemaVersion != b.schemaVersion) return false;
  for (uint8_t i = 0; i < kPedalCount; ++i) {
    const PedalMapping& x = a.pedals[i];
    const PedalMapping& y = b.pedals[i];
    if (x.enabled != y.enabled || x.action.type != y.action.type ||
        x.action.modifiers != y.action.modifiers || x.action.key != y.action.key ||
        x.action.mouseButton != y.action.mouseButton ||
        x.action.scrollVertical != y.action.scrollVertical ||
        x.action.scrollHorizontal != y.action.scrollHorizontal)
      return false;
  }
  return true;
}

const char* saveStatusName(SaveStatus s) {
  switch (s) {
    case SaveStatus::Saved: return "SAVED";
    case SaveStatus::Unchanged: return "UNCHANGED";
    case SaveStatus::InvalidConfig: return "INVALID_CONFIG";
    case SaveStatus::WriteFailed: return "WRITE_FAILED";
    case SaveStatus::VerifyFailed: return "VERIFY_FAILED";
  }
  return "UNKNOWN";
}

LoadResult ConfigStore::load() {
  LoadResult r;
  r.config = defaultConfig();
  r.fromStorage = false;
  r.slot = kNoSlot;
  r.sequence = 0;

  uint8_t buf[kRecordSize + 1];  // +1 so an oversized slot reads as BAD_LENGTH
  for (uint8_t s = 0; s < kSlotCount; ++s) {
    DeviceConfig c;
    uint32_t seq = 0;
    const uint32_t n = io_.read(s, buf, sizeof(buf));
    r.slotStatus[s] = decodeConfigRecord(buf, n, c, seq);
    if (r.slotStatus[s] != RecordStatus::Ok) continue;
    if (!r.fromStorage || sequenceNewer(seq, r.sequence)) {
      r.config = c;
      r.fromStorage = true;
      r.slot = s;
      r.sequence = seq;
    }
  }

  active_ = r.config;
  activeSlot_ = r.slot;
  activeSequence_ = r.sequence;
  loaded_ = true;
  return r;
}

SaveStatus ConfigStore::save(const DeviceConfig& config, ConfigError* validationError) {
  if (!loaded_) load();

  const ValidationResult v = validateConfig(config);
  if (validationError) *validationError = v.error;
  if (!v.ok()) return SaveStatus::InvalidConfig;
  if (configsEqual(config, active_)) return SaveStatus::Unchanged;

  // Never touch the slot holding the active (last known-good) config.
  const uint8_t target = (activeSlot_ == 0) ? 1 : 0;
  const uint32_t sequence = activeFromStorage() ? activeSequence_ + 1 : 1;

  uint8_t rec[kRecordSize];
  encodeConfigRecord(config, sequence, rec);
  if (!io_.write(target, rec, kRecordSize)) return SaveStatus::WriteFailed;

  // Read back and decode: only a verified record becomes active.
  uint8_t back[kRecordSize + 1];
  const uint32_t n = io_.read(target, back, sizeof(back));
  DeviceConfig check;
  uint32_t checkSeq = 0;
  if (decodeConfigRecord(back, n, check, checkSeq) != RecordStatus::Ok ||
      checkSeq != sequence || !configsEqual(check, config))
    return SaveStatus::VerifyFailed;

  active_ = config;
  activeSlot_ = target;
  activeSequence_ = sequence;
  return SaveStatus::Saved;
}

SaveStatus ConfigStore::resetToDefaults() { return save(defaultConfig()); }

}  // namespace footpedal
