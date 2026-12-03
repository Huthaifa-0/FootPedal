// Configuration protocol over a byte stream (the USB CDC serial port):
// COBS frames delimited by 0x00. Arduino-free; the sketch feeds it bytes and
// gives it a sink to write responses to.
#pragma once
#include <stdint.h>
#include "config_protocol.h"

namespace footpedal {

class ByteSink {
 public:
  virtual ~ByteSink() {}
  virtual void writeBytes(const uint8_t* data, uint32_t len) = 0;
};

class SerialConfigChannel {
 public:
  explicit SerialConfigChannel(ProtocolEngine& engine) : engine_(engine) {}

  // Feed one received byte. When it completes a frame, the frame is handled
  // and the response (COBS-encoded, 0x00-terminated) is written to `out`.
  // Empty frames (e.g. the 0x00 that enters protocol mode) are ignored; an
  // over-long frame is discarded up to the next 0x00.
  void onByte(uint8_t b, uint32_t nowMs, ByteSink& out);
  // The connection closed: drop partial input and staging.
  void reset();

 private:
  ProtocolEngine& engine_;
  uint8_t buf_[kMaxEncodedFrameSize];
  uint16_t len_ = 0;
  bool overflow_ = false;
};

}  // namespace footpedal
