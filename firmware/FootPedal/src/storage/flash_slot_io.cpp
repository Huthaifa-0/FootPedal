#include "flash_slot_io.h"
#include <Arduino.h>
#include <InternalFileSystem.h>

using namespace Adafruit_LittleFS_Namespace;

namespace footpedal {

namespace {
const char* const kDir = "/footpedal";
const char* const kSlotPath[kSlotCount] = {"/footpedal/config0.bin", "/footpedal/config1.bin"};
}  // namespace

bool FlashSlotIO::begin() {
  if (!InternalFS.begin()) return false;
  if (!InternalFS.exists(kDir)) InternalFS.mkdir(kDir);
  return true;
}

uint32_t FlashSlotIO::read(uint8_t slot, uint8_t* buf, uint32_t maxLen) {
  if (slot >= kSlotCount || !InternalFS.exists(kSlotPath[slot])) return 0;
  File f(InternalFS);
  if (!f.open(kSlotPath[slot], FILE_O_READ)) return 0;
  const uint16_t want = maxLen > 0xFFFF ? 0xFFFF : static_cast<uint16_t>(maxLen);
  const int n = f.read(buf, want);
  f.close();
  return n > 0 ? static_cast<uint32_t>(n) : 0;
}

bool FlashSlotIO::write(uint8_t slot, const uint8_t* data, uint32_t len) {
  if (slot >= kSlotCount) return false;
  // FILE_O_WRITE appends in this library, so replace the file instead. Only
  // the inactive slot is ever written, so removing it first loses nothing.
  if (InternalFS.exists(kSlotPath[slot]) && !InternalFS.remove(kSlotPath[slot])) return false;
  File f(InternalFS);
  if (!f.open(kSlotPath[slot], FILE_O_WRITE)) return false;
  const size_t written = f.write(reinterpret_cast<const char*>(data), len);
  f.close();
  return written == len;
}

}  // namespace footpedal
