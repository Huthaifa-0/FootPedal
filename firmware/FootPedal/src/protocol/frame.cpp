#include "frame.h"
#include <string.h>

namespace footpedal {

uint16_t crc16Ccitt(const uint8_t* data, uint32_t len) {
  uint16_t crc = 0xFFFF;
  for (uint32_t i = 0; i < len; ++i) {
    crc ^= static_cast<uint16_t>(data[i]) << 8;
    for (int b = 0; b < 8; ++b)
      crc = (crc & 0x8000) ? static_cast<uint16_t>((crc << 1) ^ 0x1021) : static_cast<uint16_t>(crc << 1);
  }
  return crc;
}

uint32_t cobsEncode(const uint8_t* in, uint32_t len, uint8_t* out) {
  uint32_t codeIdx = 0, o = 1;
  uint8_t code = 1;
  for (uint32_t i = 0; i < len; ++i) {
    if (in[i] == 0) {
      out[codeIdx] = code;
      codeIdx = o++;
      code = 1;
    } else {
      out[o++] = in[i];
      if (++code == 0xFF) {
        out[codeIdx] = code;
        codeIdx = o++;
        code = 1;
      }
    }
  }
  out[codeIdx] = code;
  return o;
}

int32_t cobsDecode(const uint8_t* in, uint32_t len, uint8_t* out, uint32_t outMax) {
  uint32_t i = 0, o = 0;
  while (i < len) {
    const uint8_t code = in[i++];
    if (code == 0) return -1;
    for (uint8_t k = 1; k < code; ++k) {
      if (i >= len || in[i] == 0 || o >= outMax) return -1;
      out[o++] = in[i++];
    }
    if (code != 0xFF && i < len) {
      if (o >= outMax) return -1;
      out[o++] = 0;
    }
  }
  return static_cast<int32_t>(o);
}

uint32_t buildFrame(const Frame& f, uint8_t* out) {
  out[0] = f.version;
  out[1] = f.requestId;
  out[2] = f.command;
  out[3] = f.status;
  out[4] = static_cast<uint8_t>(f.length);
  out[5] = static_cast<uint8_t>(f.length >> 8);
  if (f.length) memcpy(out + 6, f.payload, f.length);
  const uint16_t crc = crc16Ccitt(out, 6u + f.length);
  out[6 + f.length] = static_cast<uint8_t>(crc);
  out[7 + f.length] = static_cast<uint8_t>(crc >> 8);
  return kFrameOverhead + f.length;
}

bool parseFrame(const uint8_t* data, uint32_t len, Frame& f) {
  if (len < kFrameOverhead) return false;
  const uint16_t plen = static_cast<uint16_t>(data[4] | (data[5] << 8));
  if (plen > kMaxFramePayload || len != static_cast<uint32_t>(kFrameOverhead + plen)) return false;
  const uint16_t crc = static_cast<uint16_t>(data[6 + plen] | (data[7 + plen] << 8));
  if (crc != crc16Ccitt(data, 6u + plen)) return false;
  f.version = data[0];
  f.requestId = data[1];
  f.command = data[2];
  f.status = data[3];
  f.length = plen;
  if (plen) memcpy(f.payload, data + 6, plen);
  return true;
}

}  // namespace footpedal
