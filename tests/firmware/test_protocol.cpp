// Host unit tests: COBS, CRC-16, frames, and the configuration protocol engine.
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <vector>
#include "test_common.h"
#include "../../firmware/FootPedal/src/protocol/config_protocol.h"
#include "../../firmware/FootPedal/src/protocol/serial_channel.h"
#include "../../firmware/FootPedal/src/config/config_defaults.h"
#include "../../firmware/FootPedal/src/actions/hid_codes.h"

using namespace footpedal;
namespace h = footpedal::hid;
typedef ProtocolCommand C;
typedef ProtocolStatus S;

// --- Framing ---------------------------------------------------------------

static void crc16_known_vector() {
  const char* v = "123456789";
  CHECK(crc16Ccitt(reinterpret_cast<const uint8_t*>(v), 9) == 0x29B1);
}

static void cobs_roundtrip_and_no_zero_bytes() {
  srand(1);
  uint8_t in[600], enc[700], dec[600];
  for (int trial = 0; trial < 500; ++trial) {
    const uint32_t len = static_cast<uint32_t>(rand() % 600);
    for (uint32_t i = 0; i < len; ++i) in[i] = (rand() % 4 == 0) ? 0 : static_cast<uint8_t>(rand());
    if (trial == 1) memset(in, 0, len);          // all zeros
    if (trial == 2) memset(in, 0xAB, len);       // no zeros: long runs
    const uint32_t n = cobsEncode(in, len, enc);
    bool zero = false;
    for (uint32_t i = 0; i < n; ++i) zero |= enc[i] == 0;
    const int32_t m = cobsDecode(enc, n, dec, sizeof(dec));
    if (zero || m != static_cast<int32_t>(len) || memcmp(in, dec, len) != 0) { CHECK(false); break; }
  }
}

static void cobs_rejects_malformed() {
  uint8_t out[16];
  const uint8_t zeroInside[] = {0x03, 0x11, 0x00};
  CHECK(cobsDecode(zeroInside, 3, out, sizeof(out)) < 0);
  const uint8_t overrun[] = {0x05, 0x11, 0x22};  // code says 4 data bytes follow
  CHECK(cobsDecode(overrun, 3, out, sizeof(out)) < 0);
  uint8_t big[40]; memset(big, 0x22, sizeof(big)); big[0] = 40;
  CHECK(cobsDecode(big, 40, out, sizeof(out)) < 0);  // exceeds outMax
}

static void frame_roundtrip_and_checks() {
  Frame f{}; f.version = 1; f.requestId = 9; f.command = 0x11; f.status = 0; f.length = 5;
  memcpy(f.payload, "hello", 5);
  uint8_t buf[kMaxFrameSize];
  const uint32_t n = buildFrame(f, buf);
  CHECK(n == 13);
  Frame g{};
  CHECK(parseFrame(buf, n, g) && g.requestId == 9 && g.command == 0x11 && g.length == 5 &&
        memcmp(g.payload, "hello", 5) == 0);
  buf[7] ^= 1;
  CHECK(!parseFrame(buf, n, g));            // CRC
  buf[7] ^= 1;
  CHECK(!parseFrame(buf, n - 1, g));        // truncated
  buf[4] = 0xFF; buf[5] = 0x01;             // length 511 > max
  CHECK(!parseFrame(buf, n, g));
}

// --- Engine fixtures -------------------------------------------------------

class FakeSlots : public SlotIO {
 public:
  std::vector<uint8_t> slot[kSlotCount];
  int writes = 0;
  bool failWrite = false;
  uint32_t read(uint8_t s, uint8_t* buf, uint32_t maxLen) override {
    const uint32_t n = slot[s].size() < maxLen ? static_cast<uint32_t>(slot[s].size()) : maxLen;
    if (n) memcpy(buf, slot[s].data(), n);
    return n;
  }
  bool write(uint8_t s, const uint8_t* d, uint32_t len) override {
    ++writes;
    if (failWrite) return false;
    slot[s].assign(d, d + len);
    return true;
  }
};

class FakeHooks : public ProtocolHooks {
 public:
  int applied = 0;
  DeviceConfig lastApplied{};
  int bondsCleared = 0;
  bool switchOff = false;
  void fillStatus(DeviceStatusInfo& i) override {
    i.activeTransport = 1; i.usbMounted = true; i.bleConnected = true; i.bleSecured = true;
    i.bleBonded = true; i.pedalsPressed = 0x5; i.batteryPercent = 0xFF; i.uptimeMs = 123456;
    i.pairingSecondsLeft = 0x0177;
    i.testMode = testModeOwners != 0;
    i.bluetoothSwitchOff = switchOff;
  }
  void applyConfig(const DeviceConfig& c) override { ++applied; lastApplied = c; }
  bool clearBonds() override { ++bondsCleared; return true; }
  int pairingOpened = 0;
  uint16_t openPairingWindow() override { ++pairingOpened; return 120; }
  int testModeOwners = 0;   // bit per engine that wants test mode
  const void* firstEngine = nullptr;
  void setTestMode(const void* who, bool on) override {
    if (!firstEngine) firstEngine = who;
    const int bit = who == firstEngine ? 1 : 2;
    testModeOwners = on ? (testModeOwners | bit) : (testModeOwners & ~bit);
  }
};

struct Rig {
  FakeSlots io;
  ConfigStore store{io};
  FakeHooks hooks;
  ProtocolEngine engine;
  uint8_t nextId = 1;
  uint32_t now = 1000;
  explicit Rig(uint16_t maxPayload = 256) : engine(store, hooks, "test-rev", maxPayload, 0x3) {
    store.load();
  }
  Frame call(C cmd, const uint8_t* payload = nullptr, uint16_t len = 0, uint8_t id = 0, uint8_t version = 1) {
    Frame req{}; req.version = version; req.requestId = id ? id : nextId++;
    req.command = static_cast<uint8_t>(cmd); req.length = len;
    if (len) memcpy(req.payload, payload, len);
    Frame resp{};
    engine.handle(req, now, resp);
    return resp;
  }
  Frame call16(C cmd, uint16_t v) { uint8_t p[2] = {static_cast<uint8_t>(v), static_cast<uint8_t>(v >> 8)}; return call(cmd, p, 2); }
  Frame write(uint16_t offset, const uint8_t* data, uint16_t len) {
    uint8_t p[kMaxFramePayload];
    p[0] = static_cast<uint8_t>(offset); p[1] = static_cast<uint8_t>(offset >> 8);
    memcpy(p + 2, data, len);
    return call(C::WriteConfig, p, static_cast<uint16_t>(len + 2));
  }
  // Full upload in `chunk`-sized writes; returns the last response.
  Frame upload(const uint8_t* rec, uint16_t chunk = 40) {
    Frame r = call16(C::BeginConfig, kRecordSize);
    if (r.status) return r;
    for (uint16_t off = 0; off < kRecordSize; off = static_cast<uint16_t>(off + chunk)) {
      const uint16_t n = static_cast<uint16_t>(kRecordSize - off < chunk ? kRecordSize - off : chunk);
      r = write(off, rec + off, n);
      if (r.status) return r;
    }
    return r;
  }
};

static S st(const Frame& f) { return static_cast<S>(f.status); }
static uint16_t u16(const uint8_t* p) { return static_cast<uint16_t>(p[0] | (p[1] << 8)); }

static DeviceConfig custom() {
  DeviceConfig c = defaultConfig();
  c.pedals[0].action = keyAction(0x06 /*C*/, h::kModLeftCtrl);
  c.pedals[2] = PedalMapping{true, mouseButtonAction(h::kMouseLeft)};
  return c;
}

// --- Engine: basics --------------------------------------------------------

static void device_info_and_status() {
  Rig r;
  Frame f = r.call(C::GetDeviceInfo);
  CHECK(st(f) == S::Ok && f.length == 26 && f.payload[0] == 1);
  CHECK(memcmp(f.payload + 1, "test-rev", 8) == 0 && f.payload[9] == 0);
  CHECK(f.payload[17] == 3 && f.payload[18] == 1 && f.payload[19] == 1 && u16(f.payload + 20) == 256 &&
        u16(f.payload + 22) == 0x3);
  r.engine.setBootSlotStatus(RecordStatus::Empty, RecordStatus::BadCrc);
  f = r.call(C::GetStatus);
  CHECK(st(f) == S::Ok && f.length == 24);
  CHECK(f.payload[20] == 0x77 && f.payload[21] == 0x01);  // pairing window seconds left
  CHECK(f.payload[22] == 0);                               // test mode off
  CHECK(f.payload[23] == 0);                               // Bluetooth switch on
  r.hooks.switchOff = true;
  f = r.call(C::GetStatus);
  CHECK(f.length == 24 && f.payload[23] == 1);             // Bluetooth switch off
  r.hooks.switchOff = false;
  f = r.call(C::GetStatus);
  CHECK(f.payload[0] == 1 && f.payload[1] == 1 && f.payload[3] == 1 && f.payload[5] == 0 &&
        f.payload[6] == kNoSlot && f.payload[11] == static_cast<uint8_t>(RecordStatus::Empty) &&
        f.payload[12] == static_cast<uint8_t>(RecordStatus::BadCrc) && f.payload[13] == 0 &&
        f.payload[14] == 0x5 && f.payload[15] == 0xFF);
}

static void request_and_response_header() {
  Rig r;
  Frame f = r.call(C::GetStatus, nullptr, 0, 77);
  CHECK(f.version == 1 && f.requestId == 77 && f.command == static_cast<uint8_t>(C::GetStatus));
}

static void protocol_errors() {
  Rig r;
  CHECK(st(r.call(static_cast<C>(0x7E))) == S::UnknownCommand);
  CHECK(st(r.call(C::GetStatus, nullptr, 0, 0, 2)) == S::BadVersion);
  CHECK(st(r.call(C::GetConfig)) == S::BadLength);          // offset missing
  uint8_t junk[3] = {1, 2, 3};
  CHECK(st(r.call(C::GetDeviceInfo, junk, 3)) == S::BadLength);
  Frame bad{};
  ProtocolEngine::badFrameResponse(bad);
  CHECK(bad.status == static_cast<uint8_t>(S::BadFrame) && bad.requestId == 0 && bad.command == 0);
}

static void get_config_returns_active_record_in_chunks() {
  Rig r(16);  // small transport: forces chunking
  std::vector<uint8_t> rec;
  uint16_t total = 0;
  for (uint16_t off = 0;;) {
    Frame f = r.call16(C::GetConfig, off);
    CHECK(st(f) == S::Ok && f.length >= 4 && f.length <= 16);
    total = u16(f.payload);
    CHECK(u16(f.payload + 2) == off);
    rec.insert(rec.end(), f.payload + 4, f.payload + f.length);
    off = static_cast<uint16_t>(off + f.length - 4);
    if (off >= total) break;
  }
  DeviceConfig c; uint32_t seq = 99;
  CHECK(total == kRecordSize && rec.size() == kRecordSize);
  CHECK(decodeConfigRecord(rec.data(), kRecordSize, c, seq) == RecordStatus::Ok);
  CHECK(configsEqual(c, defaultConfig()) && seq == 0);
  CHECK(st(r.call16(C::GetConfig, 41)) == S::BadOffset);
}

static void open_pairing_window_command() {
  Rig r;
  Frame f = r.call(C::OpenPairingWindow);
  CHECK(st(f) == S::Ok && f.length == 2 && f.payload[0] == 120 && f.payload[1] == 0 && r.hooks.pairingOpened == 1);
  uint8_t junk = 1;
  CHECK(st(r.call(C::OpenPairingWindow, &junk, 1)) == S::BadLength && r.hooks.pairingOpened == 1);
}

static void test_mode_command_timeout_and_close() {
  Rig r;
  uint8_t on = 1, off = 0, bad = 2;
  Frame f = r.call(C::SetTestMode, &on, 1);
  CHECK(st(f) == S::Ok && f.length == 2 && f.payload[0] == 1 && f.payload[1] == 30 && r.hooks.testModeOwners == 1);
  CHECK(r.call(C::GetStatus).payload[22] == 1);
  CHECK(st(r.call(C::SetTestMode, &bad, 1)) == S::Unsupported);
  CHECK(st(r.call(C::SetTestMode)) == S::BadLength);
  // Expires unless renewed within 30 s.
  r.now += kTestModeTimeoutMs - 1; r.engine.tick(r.now);
  CHECK(r.hooks.testModeOwners == 1);
  f = r.call(C::SetTestMode, &on, 1);                     // renew
  r.now += kTestModeTimeoutMs - 1; r.engine.tick(r.now);
  CHECK(r.hooks.testModeOwners == 1);
  r.now += 2; r.engine.tick(r.now);
  CHECK(r.hooks.testModeOwners == 0);
  // Off by command, and off when the channel closes.
  r.call(C::SetTestMode, &on, 1);
  f = r.call(C::SetTestMode, &off, 1);
  CHECK(st(f) == S::Ok && f.payload[0] == 0 && r.hooks.testModeOwners == 0);
  r.call(C::SetTestMode, &on, 1);
  r.engine.channelClosed();
  CHECK(r.hooks.testModeOwners == 0);
}

// --- Engine: update flow ---------------------------------------------------

static void full_update_commits_persists_and_applies() {
  Rig r;
  uint8_t rec[kRecordSize];
  encodeConfigRecord(custom(), 0xDEAD, rec);  // sequence is ignored by the device
  CHECK(st(r.upload(rec, 7)) == S::Ok);        // 7-byte chunks
  CHECK(st(r.call(C::ValidateConfig)) == S::Ok);
  Frame f = r.call(C::CommitConfig);
  CHECK(st(f) == S::Ok && f.length == 6 && f.payload[0] == static_cast<uint8_t>(SaveStatus::Saved));
  CHECK(f.payload[1] == 0 && f.payload[2] == 1);  // slot 0, sequence 1
  CHECK(r.hooks.applied == 1 && configsEqual(r.hooks.lastApplied, custom()));
  CHECK(r.engine.stagingState() == StagingState::Idle);
  ConfigStore after(r.io);
  CHECK(configsEqual(after.load().config, custom()));
  // GET_CONFIG now reflects it.
  Frame g = r.call16(C::GetConfig, 0);
  DeviceConfig c; uint32_t seq;
  CHECK(decodeConfigRecord(g.payload + 4, kRecordSize, c, seq) == RecordStatus::Ok && configsEqual(c, custom()) && seq == 1);
}

static void staging_rules() {
  Rig r;
  uint8_t rec[kRecordSize];
  encodeConfigRecord(custom(), 0, rec);
  CHECK(st(r.write(0, rec, 10)) == S::BadState);         // no BEGIN
  CHECK(st(r.call(C::ValidateConfig)) == S::BadState);
  CHECK(st(r.call(C::CommitConfig)) == S::BadState);
  CHECK(st(r.call16(C::BeginConfig, 41)) == S::Unsupported);
  CHECK(st(r.call(C::BeginConfig)) == S::BadLength);
  CHECK(st(r.call16(C::BeginConfig, kRecordSize)) == S::Ok);
  CHECK(st(r.write(0, rec, 10)) == S::Ok);
  CHECK(st(r.write(20, rec + 20, 10)) == S::BadOffset);  // gap
  CHECK(st(r.write(0, rec, 10)) == S::BadOffset);        // overlap
  CHECK(st(r.call(C::ValidateConfig)) == S::BadState);   // incomplete
  CHECK(st(r.write(10, rec + 10, 30)) == S::Ok);         // staged bytes were kept
  CHECK(st(r.write(40, rec, 1)) == S::BadOffset);        // past total
  CHECK(st(r.call(C::CommitConfig)) == S::BadState);     // not validated
  CHECK(st(r.call(C::ValidateConfig)) == S::Ok);
  CHECK(st(r.write(40, rec, 0)) == S::Ok);               // a write after validate...
  CHECK(st(r.call(C::CommitConfig)) == S::BadState);     // ...requires validating again
  CHECK(r.io.writes == 0 && r.hooks.applied == 0);
}

static void invalid_config_reports_detail_and_changes_nothing() {
  Rig r;
  DeviceConfig bad = custom();
  bad.pedals[1].action = keyAction(0x99);
  uint8_t rec[kRecordSize];
  encodeConfigRecord(bad, 0, rec);
  r.upload(rec);
  Frame f = r.call(C::ValidateConfig);
  CHECK(st(f) == S::InvalidConfig && f.length == 3);
  CHECK(f.payload[0] == static_cast<uint8_t>(RecordStatus::Ok) &&
        f.payload[1] == static_cast<uint8_t>(ConfigError::UnsupportedKey) && f.payload[2] == 1);
  CHECK(st(r.call(C::CommitConfig)) == S::BadState);

  encodeConfigRecord(custom(), 0, rec);
  rec[25] ^= 0x10;  // corrupted in transit: CRC fails
  r.upload(rec);
  f = r.call(C::ValidateConfig);
  CHECK(st(f) == S::InvalidConfig && f.payload[0] == static_cast<uint8_t>(RecordStatus::BadCrc));
  CHECK(r.io.writes == 0 && r.hooks.applied == 0 && configsEqual(r.store.active(), defaultConfig()));
}

static void abort_timeout_and_close_discard_staging() {
  Rig r;
  uint8_t rec[kRecordSize];
  encodeConfigRecord(custom(), 0, rec);
  r.upload(rec);
  CHECK(st(r.call(C::AbortConfig)) == S::Ok && r.engine.stagingState() == StagingState::Idle);
  CHECK(st(r.call(C::AbortConfig)) == S::Ok);  // idempotent
  CHECK(st(r.call(C::ValidateConfig)) == S::BadState);

  r.upload(rec);
  r.call(C::ValidateConfig);
  r.now += kStagingTimeoutMs - 1; r.engine.tick(r.now);
  CHECK(r.engine.stagingState() == StagingState::Validated);
  r.now += 2; r.engine.tick(r.now);
  CHECK(r.engine.stagingState() == StagingState::Idle);
  CHECK(st(r.call(C::CommitConfig)) == S::BadState);

  r.upload(rec);
  r.engine.channelClosed();
  CHECK(r.engine.stagingState() == StagingState::Idle);
  CHECK(r.io.writes == 0);
}

static void unchanged_and_storage_failure() {
  Rig r;
  uint8_t rec[kRecordSize];
  encodeConfigRecord(defaultConfig(), 0, rec);
  r.upload(rec); r.call(C::ValidateConfig);
  Frame f = r.call(C::CommitConfig);
  CHECK(st(f) == S::Ok && f.payload[0] == static_cast<uint8_t>(SaveStatus::Unchanged) && r.io.writes == 0);

  r.io.failWrite = true;
  encodeConfigRecord(custom(), 0, rec);
  r.upload(rec); r.call(C::ValidateConfig);
  f = r.call(C::CommitConfig);
  CHECK(st(f) == S::Storage && f.payload[0] == static_cast<uint8_t>(SaveStatus::WriteFailed));
  CHECK(configsEqual(r.store.active(), defaultConfig()) && r.hooks.applied == 0);
  // The validated staging survives a storage failure, so the host can retry.
  r.io.failWrite = false;
  f = r.call(C::CommitConfig);
  CHECK(st(f) == S::Ok && f.payload[0] == static_cast<uint8_t>(SaveStatus::Saved) && r.hooks.applied == 1);
}

static void reset_and_clear_bonds_need_confirmation() {
  Rig r;
  uint8_t rec[kRecordSize];
  encodeConfigRecord(custom(), 0, rec);
  r.upload(rec); r.call(C::ValidateConfig); r.call(C::CommitConfig);
  r.upload(rec);  // a staging session in progress

  CHECK(st(r.call(C::ResetConfig)) == S::NotConfirmed);
  CHECK(st(r.call(C::ResetConfig, reinterpret_cast<const uint8_t*>("RESEt"), 5)) == S::NotConfirmed);
  CHECK(configsEqual(r.store.active(), custom()));
  Frame f = r.call(C::ResetConfig, reinterpret_cast<const uint8_t*>("RESET"), 5);
  CHECK(st(f) == S::Ok && f.payload[0] == static_cast<uint8_t>(SaveStatus::Saved));
  CHECK(configsEqual(r.store.active(), defaultConfig()) && configsEqual(r.hooks.lastApplied, defaultConfig()));
  CHECK(r.engine.stagingState() == StagingState::Idle);
  CHECK(r.hooks.bondsCleared == 0);

  CHECK(st(r.call(C::ClearBonds, reinterpret_cast<const uint8_t*>("RESET"), 5)) == S::NotConfirmed);
  CHECK(st(r.call(C::ClearBonds, reinterpret_cast<const uint8_t*>("CLEAR"), 5)) == S::Ok);
  CHECK(r.hooks.bondsCleared == 1 && configsEqual(r.store.active(), defaultConfig()));
}

static void retry_with_same_id_is_not_executed_twice() {
  Rig r;
  uint8_t rec[kRecordSize];
  encodeConfigRecord(custom(), 0, rec);
  r.upload(rec); r.call(C::ValidateConfig);
  Frame a = r.call(C::CommitConfig, nullptr, 0, 200);
  const int writes = r.io.writes;
  Frame b = r.call(C::CommitConfig, nullptr, 0, 200);  // response was "lost": host resends
  CHECK(st(a) == S::Ok && st(b) == S::Ok && memcmp(a.payload, b.payload, a.length) == 0);
  CHECK(r.io.writes == writes && r.hooks.applied == 1);
  Frame c = r.call(C::CommitConfig, nullptr, 0, 201);  // a NEW request is executed
  CHECK(st(c) == S::BadState);
}

// --- Serial channel ----------------------------------------------------------

class VecSink : public ByteSink {
 public:
  std::vector<uint8_t> bytes;
  void writeBytes(const uint8_t* d, uint32_t n) override { bytes.insert(bytes.end(), d, d + n); }
};

static std::vector<uint8_t> encodeRequest(uint8_t id, C cmd) {
  Frame f{}; f.version = 1; f.requestId = id; f.command = static_cast<uint8_t>(cmd);
  uint8_t raw[kMaxFrameSize], enc[kMaxEncodedFrameSize];
  const uint32_t n = cobsEncode(raw, buildFrame(f, raw), enc);
  std::vector<uint8_t> v(enc, enc + n);
  v.push_back(0);
  return v;
}

static bool decodeResponse(const std::vector<uint8_t>& bytes, size_t& pos, Frame& f) {
  size_t end = pos;
  while (end < bytes.size() && bytes[end] != 0) ++end;
  if (end >= bytes.size()) return false;
  uint8_t raw[kMaxFrameSize];
  const int32_t m = cobsDecode(bytes.data() + pos, static_cast<uint32_t>(end - pos), raw, sizeof(raw));
  pos = end + 1;
  return m >= 0 && parseFrame(raw, static_cast<uint32_t>(m), f);
}

static void serial_channel_end_to_end() {
  Rig r;
  SerialConfigChannel ch(r.engine);
  VecSink out;
  ch.onByte(0, r.now, out);  // the mode-switch 0x00: ignored
  CHECK(out.bytes.empty());
  std::vector<uint8_t> in = encodeRequest(5, C::GetStatus);
  const std::vector<uint8_t> in2 = encodeRequest(6, C::GetDeviceInfo);
  in.insert(in.end(), in2.begin(), in2.end());  // two frames back to back
  for (uint8_t b : in) ch.onByte(b, r.now, out);
  size_t pos = 0; Frame a{}, b{};
  CHECK(decodeResponse(out.bytes, pos, a) && a.requestId == 5 && a.status == 0 && a.length == 24);
  CHECK(decodeResponse(out.bytes, pos, b) && b.requestId == 6 && b.length == 26 && pos == out.bytes.size());

  // Corrupted frame -> ERR_BAD_FRAME; the stream stays in sync afterwards.
  out.bytes.clear();
  std::vector<uint8_t> bad = encodeRequest(7, C::GetStatus);
  bad[3] ^= 0x01;
  for (uint8_t x : bad) ch.onByte(x, r.now, out);
  for (uint8_t x : encodeRequest(8, C::GetStatus)) ch.onByte(x, r.now, out);
  pos = 0;
  CHECK(decodeResponse(out.bytes, pos, a) && a.status == static_cast<uint8_t>(S::BadFrame));
  CHECK(decodeResponse(out.bytes, pos, b) && b.requestId == 8 && b.status == 0);

  // Garbage longer than any frame is discarded up to the next 0x00.
  out.bytes.clear();
  for (int i = 0; i < 1000; ++i) ch.onByte(0x41, r.now, out);
  ch.onByte(0, r.now, out);
  CHECK(out.bytes.empty());
  for (uint8_t x : encodeRequest(9, C::GetStatus)) ch.onByte(x, r.now, out);
  pos = 0;
  CHECK(decodeResponse(out.bytes, pos, a) && a.requestId == 9 && a.status == 0);
}

// --- Cross-channel staging lock ---------------------------------------------

static void only_one_channel_can_stage_at_a_time() {
  FakeSlots io;
  ConfigStore store(io);
  store.load();
  FakeHooks hooks;
  StagingLock lock;
  ProtocolEngine usb(store, hooks, "rev", 256, 0, &lock);
  ProtocolEngine ble(store, hooks, "rev", 56, 0, &lock);
  uint8_t id = 1;
  auto call = [&](ProtocolEngine& e, C c, uint16_t v, bool withArg, uint32_t now) {
    Frame req{}; req.version = 1; req.requestId = id++; req.command = static_cast<uint8_t>(c);
    if (withArg) { req.length = 2; req.payload[0] = static_cast<uint8_t>(v); req.payload[1] = static_cast<uint8_t>(v >> 8); }
    Frame resp{}; e.handle(req, now, resp); return static_cast<S>(resp.status);
  };
  CHECK(call(usb, C::BeginConfig, 40, true, 0) == S::Ok);
  CHECK(call(ble, C::BeginConfig, 40, true, 0) == S::Busy);
  CHECK(call(usb, C::BeginConfig, 40, true, 0) == S::Ok);      // owner may restart its own session
  CHECK(call(usb, C::AbortConfig, 0, false, 0) == S::Ok);
  CHECK(call(ble, C::BeginConfig, 40, true, 0) == S::Ok);       // released by abort
  CHECK(call(usb, C::BeginConfig, 40, true, 0) == S::Busy);
  ble.channelClosed();                                           // released by disconnect
  CHECK(call(usb, C::BeginConfig, 40, true, 10) == S::Ok);
  usb.tick(10 + kStagingTimeoutMs);                              // released by timeout
  CHECK(call(ble, C::BeginConfig, 40, true, 10 + kStagingTimeoutMs) == S::Ok);
  // A reset from the other channel is allowed and does not disturb the lock owner's session.
  Frame req{}; req.version = 1; req.requestId = id++; req.command = static_cast<uint8_t>(C::ResetConfig);
  req.length = 5; memcpy(req.payload, "RESET", 5);
  Frame resp{}; usb.handle(req, 20, resp);
  CHECK(resp.status == 0 && ble.stagingState() == StagingState::Receiving);
}

int main() {
  RUN(crc16_known_vector);
  RUN(cobs_roundtrip_and_no_zero_bytes);
  RUN(cobs_rejects_malformed);
  RUN(frame_roundtrip_and_checks);
  RUN(device_info_and_status);
  RUN(request_and_response_header);
  RUN(protocol_errors);
  RUN(get_config_returns_active_record_in_chunks);
  RUN(open_pairing_window_command);
  RUN(test_mode_command_timeout_and_close);
  RUN(full_update_commits_persists_and_applies);
  RUN(staging_rules);
  RUN(invalid_config_reports_detail_and_changes_nothing);
  RUN(abort_timeout_and_close_discard_staging);
  RUN(unchanged_and_storage_failure);
  RUN(reset_and_clear_bonds_need_confirmation);
  RUN(retry_with_same_id_is_not_executed_twice);
  RUN(serial_channel_end_to_end);
  RUN(only_one_channel_can_stage_at_a_time);
  FINISH("protocol");
}
