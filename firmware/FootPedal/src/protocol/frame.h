// Configuration protocol framing: COBS byte stuffing, CRC-16, frame layout.
// Arduino-free. See docs/CONFIGURATION_PROTOCOL.md.
#pragma once
#include <stdint.h>

namespace footpedal {

constexpr uint8_t kProtocolVersion = 1;
constexpr uint16_t kMaxFramePayload = 256;
constexpr uint16_t kFrameOverhead = 8;  // 6-byte header + 2-byte CRC
constexpr uint16_t kMaxFrameSize = kFrameOverhead + kMaxFramePayload;
// COBS adds at most 1 byte per 254, plus 1.
constexpr uint16_t kMaxEncodedFrameSize = kMaxFrameSize + kMaxFrameSize / 254 + 2;

struct Frame {
  uint8_t version;
  uint8_t requestId;
  uint8_t command;
  uint8_t status;
  uint16_t length;
  uint8_t payload[kMaxFramePayload];
};

uint16_t crc16Ccitt(const uint8_t* data, uint32_t len);

// COBS-encode `len` bytes into `out` (no trailing 0x00). Returns encoded size.
uint32_t cobsEncode(const uint8_t* in, uint32_t len, uint8_t* out);
// COBS-decode (input excludes the 0x00 delimiter). Returns decoded size, or
// -1 if the input is malformed or would exceed `outMax`.
int32_t cobsDecode(const uint8_t* in, uint32_t len, uint8_t* out, uint32_t outMax);

// Serialise a frame (header, payload, CRC). Returns byte count.
uint32_t buildFrame(const Frame& f, uint8_t* out);
// Parse and check a decoded frame. False on size or CRC error.
bool parseFrame(const uint8_t* data, uint32_t len, Frame& f);

}  // namespace footpedal
