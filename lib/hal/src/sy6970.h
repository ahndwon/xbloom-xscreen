// sy6970.h — own minimal SY6970 charger register code (MIT). Register map per
// refs/lilygo-amoled/information/AN_SY6970.pdf (BQ25890-compatible layout). Replaces the GPL-3.0
// Arduino_DriveBus driver: we only need the watchdog off, ADC on, BATFET_DIS and a status read.
// Runs BEFORE the radios start (PLAN.md §1 item 5). Every write is read back.
#pragma once
#include <Wire.h>
#include <stdint.h>

namespace hal {

struct PowerStatus {
  bool present = false;     // chip answered on I2C
  bool vbus = false;        // power good
  uint8_t chargeState = 0;  // 0 none, 1 pre, 2 fast, 3 done
  uint16_t battMv = 0;      // 0 when no reading
  bool batfetDisabled = false;
};

class Sy6970 {
 public:
  // noBattery: set REG09 bit 5 BATFET_DIS (board README: unstable output without a battery otherwise).
  bool begin(TwoWire& w, bool noBattery);
  bool setBatfetDisabled(bool dis);
  PowerStatus status();

 private:
  bool rd(uint8_t reg, uint8_t& v);
  bool wr(uint8_t reg, uint8_t v);
  bool update(uint8_t reg, uint8_t mask, uint8_t value);
  TwoWire* w_ = nullptr;
  bool present_ = false;
};

}  // namespace hal
