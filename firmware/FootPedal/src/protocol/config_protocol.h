// Configuration protocol engine. Transport-independent and Arduino-free: a
// channel (USB serial now, BLE GATT later) hands it decoded request frames and
// sends back the response frame. See docs/CONFIGURATION_PROTOCOL.md.
#pragma once
#include <stdint.h>
#include "frame.h"
#include "../storage/config_store.h"

namespace footpedal {

enum class ProtocolCommand : uint8_t {
  GetDeviceInfo = 0x01,
  GetStatus = 0x02,
  GetConfig = 0x03,
  BeginConfig = 0x10,
  WriteConfig = 0x11,
  ValidateConfig = 0x12,
  CommitConfig = 0x13,
  AbortConfig = 0x14,
  ResetConfig = 0x20,
  ClearBonds = 0x21,
  OpenPairingWindow = 0x22,
  SetTestMode = 0x23,
};

enum class ProtocolStatus : uint8_t {
  Ok = 0,
  UnknownCommand = 1,
  BadLength = 2,
  BadVersion = 3,
  InvalidConfig = 4,
  Storage = 5,
  Busy = 6,
  NotConnected = 7,
  Unsupported = 8,
  BadState = 9,
  BadOffset = 10,
  NotConfirmed = 11,
  BadFrame = 12,
};

enum class StagingState : uint8_t { Idle = 0, Receiving = 1, Validated = 2 };

constexpr uint32_t kStagingTimeoutMs = 30000;
// Test mode switches itself off unless the host renews it within this time.
constexpr uint32_t kTestModeTimeoutMs = 30000;

// Live device facts the engine reports but does not own.
struct DeviceStatusInfo {
  uint8_t activeTransport;  // ActiveTransport value
  bool usbMounted;
  bool bleConnected;
  bool bleSecured;
  bool bleBonded;
  uint8_t pedalsPressed;
  uint8_t batteryPercent;   // 0xFF unknown
  uint32_t uptimeMs;
  uint16_t pairingSecondsLeft;  // 0 when the Bluetooth pairing window is closed
  bool testMode;                // pedals are not sending anything to the computer
  bool bluetoothSwitchOff;      // the power switch (D3) has Bluetooth off
};

class ProtocolHooks {
 public:
  virtual ~ProtocolHooks() {}
  virtual void fillStatus(DeviceStatusInfo& info) = 0;
  // A new configuration became active (commit or reset): apply it now.
  virtual void applyConfig(const DeviceConfig& config) = 0;
  virtual bool clearBonds() = 0;
  // Open the Bluetooth pairing window; returns its length in seconds.
  virtual uint16_t openPairingWindow() = 0;
  // `who` (an engine) wants test mode on or off; the device is in test mode
  // while any engine wants it.
  virtual void setTestMode(const void* who, bool on) = 0;
};

// Shared by the engines of all channels (USB serial, BLE): only one channel
// may stage an update at a time; BEGIN_CONFIG on another gets ERR_BUSY.
struct StagingLock {
  const void* owner = nullptr;
};

class ProtocolEngine {
 public:
  ProtocolEngine(ConfigStore& store, ProtocolHooks& hooks, const char* firmwareRevision,
                 uint16_t maxPayload, uint16_t capabilities, StagingLock* lock = nullptr);

  // Slot statuses found at boot, reported by GET_STATUS.
  void setBootSlotStatus(RecordStatus slot0, RecordStatus slot1);

  // Handle one decoded request. Always produces a response frame.
  void handle(const Frame& request, uint32_t nowMs, Frame& response);
  // Response for a frame that failed COBS/length/CRC checks.
  static void badFrameResponse(Frame& response);
  // Call regularly: discards an idle staging session after 30 s.
  void tick(uint32_t nowMs);
  // The channel closed: discard staging and the retry cache.
  void channelClosed();

  StagingState stagingState() const { return staging_; }

 private:
  void execute(const Frame& req, uint32_t nowMs, Frame& resp);
  void abortStaging();
  void commitResult(SaveStatus st, Frame& resp);
  void setTestMode(bool on, uint32_t nowMs);

  ConfigStore& store_;
  ProtocolHooks& hooks_;
  const char* firmwareRevision_;
  uint16_t maxPayload_;
  uint16_t capabilities_;
  StagingLock* lock_;
  RecordStatus bootSlot_[kSlotCount] = {RecordStatus::Empty, RecordStatus::Empty};

  StagingState staging_ = StagingState::Idle;
  uint8_t staged_[kRecordSize] = {};
  uint16_t stagedReceived_ = 0;
  uint32_t lastStagingMs_ = 0;

  bool testMode_ = false;
  uint32_t testModeSinceMs_ = 0;

  bool haveLast_ = false;
  uint8_t lastId_ = 0;
  uint8_t lastCommand_ = 0;
  Frame lastResponse_{};
};

}  // namespace footpedal
