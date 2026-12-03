#include "config_codec.h"
#include "../config/config_validation.h"

namespace footpedal {

namespace {

const uint8_t kMagic[4] = {'F', 'P', 'C', 'F'};

void put16(uint8_t* p, uint16_t v) { p[0] = static_cast<uint8_t>(v); p[1] = static_cast<uint8_t>(v >> 8); }
void put32(uint8_t* p, uint32_t v) {
  for (int i = 0; i < 4; ++i) p[i] = static_cast<uint8_t>(v >> (8 * i));
}
uint16_t get16(const uint8_t* p) { return static_cast<uint16_t>(p[0] | (p[1] << 8)); }
uint32_t get32(const uint8_t* p) {
  return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) |
         (static_cast<uint32_t>(p[2]) << 16) | (static_cast<uint32_t>(p[3]) << 24);
}

uint32_t recordCrc(const uint8_t* rec) {
  const uint32_t c = crc32(rec, 12);
  return crc32(rec + kRecordHeaderSize, kRecordPayloadSize, c);
}

}  // namespace

uint32_t crc32(const uint8_t* data, uint32_t len, uint32_t crc) {
  crc = ~crc;
  for (uint32_t i = 0; i < len; ++i) {
    crc ^= data[i];
    for (int b = 0; b < 8; ++b) crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
  }
  return ~crc;
}

const char* recordStatusName(RecordStatus s) {
  switch (s) {
    case RecordStatus::Ok: return "OK";
    case RecordStatus::Empty: return "EMPTY";
    case RecordStatus::BadLength: return "BAD_LENGTH";
    case RecordStatus::BadMagic: return "BAD_MAGIC";
    case RecordStatus::UnsupportedFormat: return "UNSUPPORTED_FORMAT";
    case RecordStatus::BadCrc: return "BAD_CRC";
    case RecordStatus::InvalidConfig: return "INVALID_CONFIG";
  }
  return "UNKNOWN";
}

void encodeConfigRecord(const DeviceConfig& config, uint32_t sequence, uint8_t* out) {
  for (int i = 0; i < 4; ++i) out[i] = kMagic[i];
  out[4] = kRecordFormatVersion;
  out[5] = config.schemaVersion;
  put16(out + 6, kRecordPayloadSize);
  put32(out + 8, sequence);
  uint8_t* p = out + kRecordHeaderSize;
  for (uint8_t i = 0; i < kPedalCount; ++i, p += 8) {
    const PedalMapping& m = config.pedals[i];
    p[0] = m.enabled ? 1 : 0;
    p[1] = static_cast<uint8_t>(m.action.type);
    p[2] = m.action.modifiers;
    p[3] = m.action.key;
    p[4] = m.action.mouseButton;
    p[5] = static_cast<uint8_t>(m.action.scrollVertical);
    p[6] = static_cast<uint8_t>(m.action.scrollHorizontal);
    p[7] = 0;
  }
  put32(out + 12, recordCrc(out));
}

RecordStatus decodeConfigRecordUnvalidated(const uint8_t* data, uint32_t len,
                                           DeviceConfig& config, uint32_t& sequence) {
  if (len == 0) return RecordStatus::Empty;
  if (len != kRecordSize) return RecordStatus::BadLength;
  for (int i = 0; i < 4; ++i)
    if (data[i] != kMagic[i]) return RecordStatus::BadMagic;
  if (data[4] != kRecordFormatVersion) return RecordStatus::UnsupportedFormat;
  if (get16(data + 6) != kRecordPayloadSize) return RecordStatus::BadLength;
  if (get32(data + 12) != recordCrc(data)) return RecordStatus::BadCrc;
  if (data[5] != kConfigSchemaVersion) return RecordStatus::UnsupportedFormat;

  DeviceConfig c;
  c.schemaVersion = data[5];
  const uint8_t* p = data + kRecordHeaderSize;
  for (uint8_t i = 0; i < kPedalCount; ++i, p += 8) {
    if (p[0] > 1) return RecordStatus::InvalidConfig;
    c.pedals[i].enabled = p[0] == 1;
    c.pedals[i].action = Action{static_cast<ActionType>(p[1]), p[2], p[3], p[4],
                                static_cast<int8_t>(p[5]), static_cast<int8_t>(p[6])};
  }
  config = c;
  sequence = get32(data + 8);
  return RecordStatus::Ok;
}

RecordStatus decodeConfigRecord(const uint8_t* data, uint32_t len,
                                DeviceConfig& config, uint32_t& sequence) {
  DeviceConfig c;
  uint32_t seq = 0;
  const RecordStatus st = decodeConfigRecordUnvalidated(data, len, c, seq);
  if (st != RecordStatus::Ok) return st;
  if (!validateConfig(c).ok()) return RecordStatus::InvalidConfig;
  config = c;
  sequence = seq;
  return RecordStatus::Ok;
}

}  // namespace footpedal
