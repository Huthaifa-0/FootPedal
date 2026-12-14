#include "power_hw.h"
#include <nrf_gpio.h>
#include <nrf_soc.h>
#include <nrf_sdm.h>

namespace footpedal {

static bool softDeviceEnabled() {
  uint8_t en = 0;
  (void)sd_softdevice_is_enabled(&en);
  return en != 0;
}

void powerSwitchBegin() { pinMode(kPowerSwitchPin, INPUT_PULLUP); }

bool powerSwitchOnRaw() { return digitalRead(kPowerSwitchPin) == kPowerSwitchOnLevel; }

bool usbPowered() {
  uint32_t status = 0;
  if (softDeviceEnabled()) {
    (void)sd_power_usbregstatus_get(&status);
  } else {
    status = NRF_POWER->USBREGSTATUS;
  }
  return (status & POWER_USBREGSTATUS_VBUSDETECT_Msk) != 0;
}

static void ledsOff() {
  static const uint8_t kLeds[] = {LED_RED, LED_GREEN, LED_BLUE};
  for (uint8_t pin : kLeds) {
    pinMode(pin, OUTPUT);
    digitalWrite(pin, !LED_STATE_ON);
  }
}

void showPowerChange(bool on) {
  ledsOff();
  const uint8_t pin = on ? LED_GREEN : LED_RED;
  for (int i = 0; i < 3; ++i) {
    digitalWrite(pin, LED_STATE_ON);
    delay(100);
    digitalWrite(pin, !LED_STATE_ON);
    delay(80);
  }
}

void enterSystemOff() {
  ledsOff();
  nrf_gpio_cfg_sense_input(g_ADigitalPinMap[kPowerSwitchPin], NRF_GPIO_PIN_PULLUP,
                           kPowerSwitchOnLevel == LOW ? NRF_GPIO_PIN_SENSE_LOW
                                                      : NRF_GPIO_PIN_SENSE_HIGH);
  if (softDeviceEnabled()) {
    sd_power_system_off();
  } else {
    NRF_POWER->SYSTEMOFF = 1;
  }
  for (;;) {}  // System OFF takes effect at once; never returns
}

}  // namespace footpedal
