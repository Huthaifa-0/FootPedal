#include "serial_channel.h"

namespace footpedal {

void SerialConfigChannel::reset() {
  len_ = 0;
  overflow_ = false;
  engine_.channelClosed();
}

void SerialConfigChannel::onByte(uint8_t b, uint32_t nowMs, ByteSink& out) {
  if (b != 0) {
    if (len_ < sizeof(buf_)) buf_[len_++] = b;
    else overflow_ = true;
    return;
  }
  const bool skip = overflow_ || len_ == 0;
  const uint16_t n = len_;
  len_ = 0;
  overflow_ = false;
  if (skip) return;

  static uint8_t raw[kMaxFrameSize];
  static Frame request, response;
  const int32_t m = cobsDecode(buf_, n, raw, sizeof(raw));
  if (m < 0 || !parseFrame(raw, static_cast<uint32_t>(m), request))
    ProtocolEngine::badFrameResponse(response);
  else
    engine_.handle(request, nowMs, response);

  const uint32_t rawLen = buildFrame(response, raw);
  static uint8_t enc[kMaxEncodedFrameSize + 1];
  const uint32_t encLen = cobsEncode(raw, rawLen, enc);
  enc[encLen] = 0;
  out.writeBytes(enc, encLen + 1);
}

}  // namespace footpedal
