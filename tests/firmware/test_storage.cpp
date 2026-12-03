// Host unit tests: config record codec and two-slot ConfigStore.
#include <cstdint>
#include <cstring>
#include <vector>
#include "test_common.h"
#include "../../firmware/FootPedal/src/storage/config_store.h"
#include "../../firmware/FootPedal/src/config/config_defaults.h"
#include "../../firmware/FootPedal/src/actions/hid_codes.h"

using namespace footpedal;
namespace h = footpedal::hid;
static const uint8_t kKeyB = 0x05, kKeyC = 0x06;  // HID usages for B and C

class FakeSlots : public SlotIO {
 public:
  std::vector<uint8_t> slot[kSlotCount];
  int writes = 0;
  bool failWrite = false;
  int tearWriteAt = -1;  // keep only the first N bytes of the next write

  uint32_t read(uint8_t s, uint8_t* buf, uint32_t maxLen) override {
    const uint32_t n = slot[s].size() < maxLen ? static_cast<uint32_t>(slot[s].size()) : maxLen;
    if (n) memcpy(buf, slot[s].data(), n);
    return n;
  }
  bool write(uint8_t s, const uint8_t* data, uint32_t len) override {
    ++writes;
    if (failWrite) return false;
    slot[s].assign(data, data + len);
    if (tearWriteAt >= 0) { slot[s].resize(static_cast<size_t>(tearWriteAt)); tearWriteAt = -1; }
    return true;  // a torn write still "succeeds" from the driver's view
  }
};

static DeviceConfig sample(uint8_t key) {
  DeviceConfig c = defaultConfig();
  c.pedals[0].action = keyAction(key, h::kModLeftCtrl);
  c.pedals[1] = PedalMapping{false, mouseButtonAction(h::kMouseRight)};
  c.pedals[2].action = scrollAction(-7, 3);
  return c;
}

// --- Codec ---------------------------------------------------------------

static void codec_roundtrip() {
  const DeviceConfig configs[] = {defaultConfig(), hardwareTestConfig(), sample(h::kKeyF24)};
  for (const DeviceConfig& c : configs) {
    uint8_t rec[kRecordSize];
    encodeConfigRecord(c, 0x12345678u, rec);
    DeviceConfig out; uint32_t seq = 0;
    CHECK(decodeConfigRecord(rec, kRecordSize, out, seq) == RecordStatus::Ok);
    CHECK(seq == 0x12345678u && configsEqual(out, c));
  }
  CHECK(kRecordSize == 40);
}

static void codec_rejects_damage() {
  uint8_t rec[kRecordSize];
  encodeConfigRecord(sample(h::kKeyA), 7, rec);
  DeviceConfig out; uint32_t seq;

  CHECK(decodeConfigRecord(rec, 0, out, seq) == RecordStatus::Empty);
  CHECK(decodeConfigRecord(rec, kRecordSize - 1, out, seq) == RecordStatus::BadLength);

  uint8_t bad[kRecordSize];
  memcpy(bad, rec, kRecordSize); bad[0] = 'X';
  CHECK(decodeConfigRecord(bad, kRecordSize, out, seq) == RecordStatus::BadMagic);
  memcpy(bad, rec, kRecordSize); bad[4] = 2;
  CHECK(decodeConfigRecord(bad, kRecordSize, out, seq) == RecordStatus::UnsupportedFormat);
  memcpy(bad, rec, kRecordSize); bad[6] = 23;
  CHECK(decodeConfigRecord(bad, kRecordSize, out, seq) == RecordStatus::BadLength);

  // Every single-bit flip after the magic/version/length fields is caught.
  int missed = 0;
  for (uint32_t i = 8; i < kRecordSize; ++i) {
    for (int b = 0; b < 8; ++b) {
      memcpy(bad, rec, kRecordSize);
      bad[i] ^= static_cast<uint8_t>(1u << b);
      if (decodeConfigRecord(bad, kRecordSize, out, seq) != RecordStatus::BadCrc) ++missed;
    }
  }
  CHECK(missed == 0);
}

static void codec_rejects_valid_crc_but_invalid_config() {
  DeviceConfig c = defaultConfig();
  c.pedals[1].action = keyAction(0x99);  // unsupported key
  uint8_t rec[kRecordSize];
  encodeConfigRecord(c, 1, rec);
  DeviceConfig out; uint32_t seq;
  CHECK(decodeConfigRecord(rec, kRecordSize, out, seq) == RecordStatus::InvalidConfig);

  DeviceConfig future = defaultConfig();
  future.schemaVersion = kConfigSchemaVersion + 1;
  encodeConfigRecord(future, 1, rec);
  CHECK(decodeConfigRecord(rec, kRecordSize, out, seq) == RecordStatus::UnsupportedFormat);
}

static void sequence_comparison_wraps() {
  CHECK(sequenceNewer(2, 1) && !sequenceNewer(1, 2) && !sequenceNewer(5, 5));
  CHECK(sequenceNewer(0, 0xFFFFFFFFu) && !sequenceNewer(0xFFFFFFFFu, 0));
}

// --- Store ---------------------------------------------------------------

static void empty_storage_uses_defaults_without_writing() {
  FakeSlots io; ConfigStore s(io);
  LoadResult r = s.load();
  CHECK(!r.fromStorage && r.slot == kNoSlot && configsEqual(r.config, defaultConfig()));
  CHECK(r.slotStatus[0] == RecordStatus::Empty && r.slotStatus[1] == RecordStatus::Empty);
  CHECK(io.writes == 0);
}

static void save_persists_across_reboot() {
  FakeSlots io;
  { ConfigStore s(io); s.load(); CHECK(s.save(sample(kKeyB)) == SaveStatus::Saved); }
  ConfigStore after(io);  // "reboot"
  LoadResult r = after.load();
  CHECK(r.fromStorage && r.slot == 0 && r.sequence == 1 && configsEqual(r.config, sample(kKeyB)));
}

static void saves_alternate_slots_and_keep_last_known_good() {
  FakeSlots io; ConfigStore s(io); s.load();
  CHECK(s.save(sample(h::kKeyA)) == SaveStatus::Saved && s.activeSlot() == 0);
  CHECK(s.save(sample(kKeyB)) == SaveStatus::Saved && s.activeSlot() == 1 && s.activeSequence() == 2);
  CHECK(s.save(sample(kKeyC)) == SaveStatus::Saved && s.activeSlot() == 0 && s.activeSequence() == 3);
  // The other slot still holds the previous good config.
  DeviceConfig prev; uint32_t seq;
  CHECK(decodeConfigRecord(io.slot[1].data(), static_cast<uint32_t>(io.slot[1].size()), prev, seq) == RecordStatus::Ok);
  CHECK(seq == 2 && configsEqual(prev, sample(kKeyB)));
  ConfigStore after(io);
  CHECK(configsEqual(after.load().config, sample(kKeyC)));
}

static void invalid_config_is_not_written() {
  FakeSlots io; ConfigStore s(io); s.load();
  s.save(sample(h::kKeyA));
  const int writes = io.writes;
  DeviceConfig bad = sample(h::kKeyA);
  bad.pedals[2].action = scrollAction(50);
  ConfigError err = ConfigError::Ok;
  CHECK(s.save(bad, &err) == SaveStatus::InvalidConfig && err == ConfigError::BadScroll);
  CHECK(io.writes == writes && configsEqual(s.active(), sample(h::kKeyA)));
}

static void unchanged_config_is_not_rewritten() {
  FakeSlots io; ConfigStore s(io); s.load();
  CHECK(s.save(defaultConfig()) == SaveStatus::Unchanged);  // defaults already active
  CHECK(io.writes == 0);
  s.save(sample(h::kKeyA));
  CHECK(s.save(sample(h::kKeyA)) == SaveStatus::Unchanged && io.writes == 1);
}

static void torn_write_keeps_previous_config() {
  FakeSlots io; ConfigStore s(io); s.load();
  s.save(sample(h::kKeyA));
  io.tearWriteAt = 20;  // power lost part-way through the next write
  CHECK(s.save(sample(kKeyB)) == SaveStatus::VerifyFailed);
  CHECK(configsEqual(s.active(), sample(h::kKeyA)) && s.activeSlot() == 0);
  ConfigStore after(io);
  LoadResult r = after.load();
  CHECK(r.fromStorage && configsEqual(r.config, sample(h::kKeyA)));
  CHECK(r.slotStatus[1] == RecordStatus::BadLength);
}

static void corruption_after_write_falls_back_to_older_slot() {
  FakeSlots io; ConfigStore s(io); s.load();
  s.save(sample(h::kKeyA));
  s.save(sample(kKeyB));          // slot 1, newest
  io.slot[1][30] ^= 0x40;            // bit rot / interrupted erase
  ConfigStore after(io);
  LoadResult r = after.load();
  CHECK(r.slot == 0 && configsEqual(r.config, sample(h::kKeyA)));
  CHECK(r.slotStatus[1] == RecordStatus::BadCrc && r.slotStatus[0] == RecordStatus::Ok);
  // The next save overwrites the damaged slot, never the good one.
  CHECK(after.save(sample(kKeyC)) == SaveStatus::Saved && after.activeSlot() == 1);
}

static void both_slots_bad_uses_defaults() {
  FakeSlots io; ConfigStore s(io); s.load();
  s.save(sample(h::kKeyA)); s.save(sample(kKeyB));
  io.slot[0][17] ^= 1; io.slot[1].assign(5, 0xFF);
  ConfigStore after(io);
  LoadResult r = after.load();
  CHECK(!r.fromStorage && configsEqual(r.config, defaultConfig()));
  CHECK(r.slotStatus[0] == RecordStatus::BadCrc && r.slotStatus[1] == RecordStatus::BadLength);
  CHECK(after.save(sample(kKeyC)) == SaveStatus::Saved);  // recovers on next save
  ConfigStore again(io);
  CHECK(configsEqual(again.load().config, sample(kKeyC)));
}

static void newest_wins_across_sequence_wrap() {
  FakeSlots io;
  uint8_t rec[kRecordSize];
  encodeConfigRecord(sample(h::kKeyA), 0xFFFFFFFFu, rec); io.slot[0].assign(rec, rec + kRecordSize);
  encodeConfigRecord(sample(kKeyB), 0u, rec);          io.slot[1].assign(rec, rec + kRecordSize);
  ConfigStore s(io);
  LoadResult r = s.load();
  CHECK(r.slot == 1 && configsEqual(r.config, sample(kKeyB)));
}

static void write_failure_keeps_active_and_retries_same_slot() {
  FakeSlots io; ConfigStore s(io); s.load();
  s.save(sample(h::kKeyA));
  io.failWrite = true;
  CHECK(s.save(sample(kKeyB)) == SaveStatus::WriteFailed);
  CHECK(configsEqual(s.active(), sample(h::kKeyA)) && s.activeSlot() == 0);
  io.failWrite = false;
  CHECK(s.save(sample(kKeyB)) == SaveStatus::Saved && s.activeSlot() == 1);
}

static void reset_to_defaults() {
  FakeSlots io; ConfigStore s(io); s.load();
  s.save(sample(h::kKeyA));
  CHECK(s.resetToDefaults() == SaveStatus::Saved && configsEqual(s.active(), defaultConfig()));
  ConfigStore after(io);
  LoadResult r = after.load();
  CHECK(r.fromStorage && configsEqual(r.config, defaultConfig()));
}

int main() {
  RUN(codec_roundtrip);
  RUN(codec_rejects_damage);
  RUN(codec_rejects_valid_crc_but_invalid_config);
  RUN(sequence_comparison_wraps);
  RUN(empty_storage_uses_defaults_without_writing);
  RUN(save_persists_across_reboot);
  RUN(saves_alternate_slots_and_keep_last_known_good);
  RUN(invalid_config_is_not_written);
  RUN(unchanged_config_is_not_rewritten);
  RUN(torn_write_keeps_previous_config);
  RUN(corruption_after_write_falls_back_to_older_slot);
  RUN(both_slots_bad_uses_defaults);
  RUN(newest_wins_across_sequence_wrap);
  RUN(write_failure_keeps_active_and_retries_same_slot);
  RUN(reset_to_defaults);
  FINISH("storage");
}
