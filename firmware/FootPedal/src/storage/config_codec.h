// Binary encoding of DeviceConfig for on-device storage. Arduino-free.
//
// Record format 1 (little-endian, 40 bytes):
//   off len  field
//    0   4   magic "FPCF"
//    4   1   record format version (1)
//    5   1   config schema version (kConfigSchemaVersion)
//    6   2   payload length (24)
//    8   4   sequence number (higher = newer, wrap-safe comparison)
//   12   4   CRC-32 (IEEE) over bytes 0..11 and the payload
//   16  24   payload: 3 pedals x 8 bytes
//              enabled, type, modifiers, key, mouseButton,
//              scrollVertical (int8), scrollHorizontal (int8), reserved (0)
#pragma once
#include <stdint.h>
#include "../config/config_types.h"

namespace footpedal {

constexpr uint8_t kRecordFormatVersion = 1;
constexpr uint16_t kRecordPayloadSize = kPedalCount * 8;
constexpr uint16_t kRecordHeaderSize = 16;
constexpr uint16_t kRecordSize = kRecordHeaderSize + kRecordPayloadSize;

enum class RecordStatus : uint8_t {
  Ok = 0,
  Empty,              // no data in the slot
  BadLength,          // too short, or payload length field wrong
  BadMagic,
  UnsupportedFormat,  // record format or schema version this firmware can't read
  BadCrc,             // torn or corrupted write
  InvalidConfig,      // intact record whose contents fail validation
};

const char* recordStatusName(RecordStatus s);

uint32_t crc32(const uint8_t* data, uint32_t len, uint32_t crc = 0);

// Writes kRecordSize bytes. Does not validate (callers validate first).
void encodeConfigRecord(const DeviceConfig& config, uint32_t sequence, uint8_t* out);

// On Ok, fills `config` and `sequence`. The config has passed validateConfig().
RecordStatus decodeConfigRecord(const uint8_t* data, uint32_t len,
                                DeviceConfig& config, uint32_t& sequence);

// Structural checks only (length, magic, versions, CRC, field encoding). On Ok
// the config is filled but NOT validated, so callers can report exactly which
// rule fails (the configuration protocol's VALIDATE_CONFIG does this).
RecordStatus decodeConfigRecordUnvalidated(const uint8_t* data, uint32_t len,
                                           DeviceConfig& config, uint32_t& sequence);

// True when sequence `a` is newer than `b` (handles 32-bit wraparound).
inline bool sequenceNewer(uint32_t a, uint32_t b) {
  return static_cast<int32_t>(a - b) > 0;
}

}  // namespace footpedal
