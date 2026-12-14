// Board side of the Bluetooth power switch (see power_policy.h): reads the
// switch on D3 and USB power, shows changes on the LED, and enters System OFF
// with both wake sources armed. Needs Arduino / nRF; not host-tested.
#pragma once
#include <Arduino.h>

namespace footpedal {

// The switch connects D3 to ground when closed. On the prototype the switch
// is open (HIGH) in its "on" position and closed (LOW) when off (checked on
// the board 2026-12-14). That costs ~0.1-0.25 mA through the pull-up while
// asleep; a board wired closed = on would avoid it (set LOW here).
constexpr uint8_t kPowerSwitchPin = D3;
constexpr int kPowerSwitchOnLevel = HIGH;

void powerSwitchBegin();
bool powerSwitchOnRaw();
// USB power present (VBUS), whether or not a computer has enumerated us.
bool usbPowered();
// Short LED pattern: green blinks for on, red for off. Blocks under 600 ms.
void showPowerChange(bool on);
// Releases nothing itself: callers release output first. Arms wake on D3
// reaching the on level (USB power wakes System OFF by itself on the
// nRF52840), then powers down. Waking resets the chip.
[[noreturn]] void enterSystemOff();

}  // namespace footpedal
