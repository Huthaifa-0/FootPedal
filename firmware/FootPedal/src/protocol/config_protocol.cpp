#include "config_protocol.h"
#include <string.h>

namespace footpedal {

namespace {

void put16(uint8_t* p, uint16_t v) { p[0] = static_cast<uint8_t>(v); p[1] = static_cast<uint8_t>(v >> 8); }
void put32(uint8_t* p, uint32_t v) {
  for (int i = 0; i < 4; ++i) p[i] = static_cast<uint8_t>(v >> (8 * i));
}
uint16_t get16(const uint8_t* p) { return static_cast<uint16_t>(p[0] | (p[1] << 8)); }

bool payloadIs(const Frame& f, const char* word) {
  const size_t n = strlen(word);
  return f.length == n && memcmp(f.payload, word, n) == 0;
}

}  // namespace

ProtocolEngine::ProtocolEngine(ConfigStore& store, ProtocolHooks& hooks, const char* firmwareRevision,
                               uint16_t maxPayload, uint16_t capabilities, StagingLock* lock)
    : store_(store), hooks_(hooks), firmwareRevision_(firmwareRevision),
      maxPayload_(maxPayload > kMaxFramePayload ? kMaxFramePayload : maxPayload),
      capabilities_(capabilities), lock_(lock) {}

void ProtocolEngine::setBootSlotStatus(RecordStatus slot0, RecordStatus slot1) {
  bootSlot_[0] = slot0;
  bootSlot_[1] = slot1;
}

void ProtocolEngine::badFrameResponse(Frame& resp) {
  memset(&resp, 0, sizeof(resp));
  resp.version = kProtocolVersion;
  resp.status = static_cast<uint8_t>(ProtocolStatus::BadFrame);
}

void ProtocolEngine::abortStaging() {
  if (lock_ && lock_->owner == this) lock_->owner = nullptr;
  staging_ = StagingState::Idle;
  stagedReceived_ = 0;
  memset(staged_, 0, sizeof(staged_));
}

void ProtocolEngine::setTestMode(bool on, uint32_t nowMs) {
  testMode_ = on;
  testModeSinceMs_ = nowMs;
  hooks_.setTestMode(this, on);
}

void ProtocolEngine::tick(uint32_t nowMs) {
  if (testMode_ && static_cast<uint32_t>(nowMs - testModeSinceMs_) >= kTestModeTimeoutMs)
    setTestMode(false, nowMs);
  if (staging_ != StagingState::Idle &&
      static_cast<uint32_t>(nowMs - lastStagingMs_) >= kStagingTimeoutMs)
    abortStaging();
}

void ProtocolEngine::channelClosed() {
  abortStaging();
  if (testMode_) setTestMode(false, testModeSinceMs_);
  haveLast_ = false;
}

void ProtocolEngine::handle(const Frame& req, uint32_t nowMs, Frame& resp) {
  tick(nowMs);
  // A resent request (same id and command as the last one) gets the stored
  // response again, without running the command a second time.
  if (haveLast_ && req.requestId == lastId_ && req.command == lastCommand_) {
    resp = lastResponse_;
    return;
  }
  memset(&resp, 0, sizeof(resp));
  resp.version = kProtocolVersion;
  resp.requestId = req.requestId;
  resp.command = req.command;
  execute(req, nowMs, resp);
  haveLast_ = true;
  lastId_ = req.requestId;
  lastCommand_ = req.command;
  lastResponse_ = resp;
}

void ProtocolEngine::commitResult(SaveStatus st, Frame& resp) {
  resp.length = 6;
  resp.payload[0] = static_cast<uint8_t>(st);
  resp.payload[1] = store_.activeSlot();
  put32(resp.payload + 2, store_.activeSequence());
  if (st == SaveStatus::Saved) hooks_.applyConfig(store_.active());
  resp.status = static_cast<uint8_t>(
      (st == SaveStatus::Saved || st == SaveStatus::Unchanged) ? ProtocolStatus::Ok : ProtocolStatus::Storage);
}

void ProtocolEngine::execute(const Frame& req, uint32_t nowMs, Frame& resp) {
  ProtocolStatus status = ProtocolStatus::Ok;
  if (req.version != kProtocolVersion) {
    resp.status = static_cast<uint8_t>(ProtocolStatus::BadVersion);
    return;
  }

  switch (static_cast<ProtocolCommand>(req.command)) {
    case ProtocolCommand::GetDeviceInfo: {
      if (req.length != 0) { status = ProtocolStatus::BadLength; break; }
      uint8_t* p = resp.payload;
      memset(p, 0, 26);
      p[0] = kProtocolVersion;
      strncpy(reinterpret_cast<char*>(p + 1), firmwareRevision_, 16);
      p[17] = kPedalCount;
      p[18] = kRecordFormatVersion;
      p[19] = kConfigSchemaVersion;
      put16(p + 20, maxPayload_);
      put16(p + 22, capabilities_);
      resp.length = 26;
      break;
    }

    case ProtocolCommand::GetStatus: {
      if (req.length != 0) { status = ProtocolStatus::BadLength; break; }
      DeviceStatusInfo info;
      memset(&info, 0, sizeof(info));
      hooks_.fillStatus(info);
      uint8_t* p = resp.payload;
      p[0] = info.activeTransport;
      p[1] = info.usbMounted;
      p[2] = info.bleConnected;
      p[3] = info.bleSecured;
      p[4] = info.bleBonded;
      p[5] = store_.activeFromStorage();
      p[6] = store_.activeSlot();
      put32(p + 7, store_.activeSequence());
      p[11] = static_cast<uint8_t>(bootSlot_[0]);
      p[12] = static_cast<uint8_t>(bootSlot_[1]);
      p[13] = static_cast<uint8_t>(staging_);
      p[14] = info.pedalsPressed;
      p[15] = info.batteryPercent;
      put32(p + 16, info.uptimeMs);
      put16(p + 20, info.pairingSecondsLeft);  // added in firmware m8; older hosts read 20 bytes
      p[22] = info.testMode ? 1 : 0;           // added in firmware m8
      p[23] = info.bluetoothSwitchOff ? 1 : 0; // added in firmware m9 (power switch)
      resp.length = 24;
      break;
    }

    case ProtocolCommand::GetConfig: {
      if (req.length != 2) { status = ProtocolStatus::BadLength; break; }
      const uint16_t offset = get16(req.payload);
      if (offset > kRecordSize) { status = ProtocolStatus::BadOffset; break; }
      uint8_t rec[kRecordSize];
      encodeConfigRecord(store_.active(), store_.activeFromStorage() ? store_.activeSequence() : 0, rec);
      uint16_t n = static_cast<uint16_t>(kRecordSize - offset);
      if (n > maxPayload_ - 4) n = static_cast<uint16_t>(maxPayload_ - 4);
      put16(resp.payload, kRecordSize);
      put16(resp.payload + 2, offset);
      memcpy(resp.payload + 4, rec + offset, n);
      resp.length = static_cast<uint16_t>(4 + n);
      break;
    }

    case ProtocolCommand::BeginConfig: {
      if (req.length != 2) { status = ProtocolStatus::BadLength; break; }
      if (get16(req.payload) != kRecordSize) { status = ProtocolStatus::Unsupported; break; }
      if (lock_ && lock_->owner && lock_->owner != this) { status = ProtocolStatus::Busy; break; }
      abortStaging();
      staging_ = StagingState::Receiving;
      if (lock_) lock_->owner = this;
      lastStagingMs_ = nowMs;
      break;
    }

    case ProtocolCommand::WriteConfig: {
      if (staging_ == StagingState::Idle) { status = ProtocolStatus::BadState; break; }
      if (req.length < 2) { status = ProtocolStatus::BadLength; break; }
      const uint16_t offset = get16(req.payload);
      const uint16_t n = static_cast<uint16_t>(req.length - 2);
      if (offset != stagedReceived_ || offset + n > kRecordSize) { status = ProtocolStatus::BadOffset; break; }
      memcpy(staged_ + offset, req.payload + 2, n);
      stagedReceived_ = static_cast<uint16_t>(stagedReceived_ + n);
      staging_ = StagingState::Receiving;  // any write requires validating again
      lastStagingMs_ = nowMs;
      put16(resp.payload, stagedReceived_);
      resp.length = 2;
      break;
    }

    case ProtocolCommand::ValidateConfig: {
      if (req.length != 0) { status = ProtocolStatus::BadLength; break; }
      if (staging_ == StagingState::Idle || stagedReceived_ != kRecordSize) {
        status = ProtocolStatus::BadState;
        break;
      }
      lastStagingMs_ = nowMs;
      DeviceConfig c;
      uint32_t seq = 0;
      const RecordStatus rs = decodeConfigRecordUnvalidated(staged_, kRecordSize, c, seq);
      ValidationResult vr{ConfigError::Ok, 0};
      if (rs == RecordStatus::Ok) vr = validateConfig(c);
      if (rs != RecordStatus::Ok || !vr.ok()) {
        staging_ = StagingState::Receiving;
        resp.payload[0] = static_cast<uint8_t>(rs);
        resp.payload[1] = static_cast<uint8_t>(vr.error);
        resp.payload[2] = vr.pedalIndex;
        resp.length = 3;
        status = ProtocolStatus::InvalidConfig;
        break;
      }
      staging_ = StagingState::Validated;
      break;
    }

    case ProtocolCommand::CommitConfig: {
      if (req.length != 0) { status = ProtocolStatus::BadLength; break; }
      if (staging_ != StagingState::Validated) { status = ProtocolStatus::BadState; break; }
      DeviceConfig c;
      uint32_t seq = 0;
      if (decodeConfigRecord(staged_, kRecordSize, c, seq) != RecordStatus::Ok) {
        status = ProtocolStatus::BadState;  // cannot happen after a successful validate
        break;
      }
      const SaveStatus st = store_.save(c);
      commitResult(st, resp);
      // On storage failure the validated staging is kept so the host can retry.
      if (st == SaveStatus::Saved || st == SaveStatus::Unchanged) abortStaging();
      return;
    }

    case ProtocolCommand::AbortConfig:
      if (req.length != 0) { status = ProtocolStatus::BadLength; break; }
      abortStaging();
      break;

    case ProtocolCommand::ResetConfig: {
      if (!payloadIs(req, "RESET")) { status = ProtocolStatus::NotConfirmed; break; }
      abortStaging();
      commitResult(store_.resetToDefaults(), resp);
      return;
    }

    case ProtocolCommand::ClearBonds:
      if (!payloadIs(req, "CLEAR")) { status = ProtocolStatus::NotConfirmed; break; }
      if (!hooks_.clearBonds()) status = ProtocolStatus::Storage;
      break;

    case ProtocolCommand::OpenPairingWindow:
      if (req.length != 0) { status = ProtocolStatus::BadLength; break; }
      put16(resp.payload, hooks_.openPairingWindow());
      resp.length = 2;
      break;

    case ProtocolCommand::SetTestMode:
      if (req.length != 1) { status = ProtocolStatus::BadLength; break; }
      if (req.payload[0] > 1) { status = ProtocolStatus::Unsupported; break; }
      setTestMode(req.payload[0] == 1, nowMs);  // "on" again renews the 30 s lease
      resp.payload[0] = testMode_ ? 1 : 0;
      resp.payload[1] = static_cast<uint8_t>(kTestModeTimeoutMs / 1000);
      resp.length = 2;
      break;

    default:
      status = ProtocolStatus::UnknownCommand;
      break;
  }
  resp.status = static_cast<uint8_t>(status);
  if (status != ProtocolStatus::Ok && status != ProtocolStatus::InvalidConfig) resp.length = 0;
}

}  // namespace footpedal
