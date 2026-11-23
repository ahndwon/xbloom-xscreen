// board.h — board bring-up order and input devices (PLAN.md §1): I2C + power first (before any
// radio), then LCD_EN + panel, then touch. Pure facade over the HAL parts.
#pragma once
#include <stdint.h>
#include <time.h>

#include "co5300.h"
#include "sy6970.h"

namespace hal {

struct BoardStatus {
  bool psram = false;
  bool power = false;
  bool display = false;
  bool touch = false;
};

BoardStatus boardBegin(bool noBattery);
Co5300& display();
Sy6970& power();
// Touch, mapped as 465 - raw on both axes and clamped to 0..465. Returns true while pressed.
bool touchRead(int16_t& x, int16_t& y);
bool bootButtonDown();
// PCF8563 holdover clock (TLS needs wall-clock time; SNTP first, RTC as fallback). RTC interrupts
// stay disabled because TP_INT is shared with PCF8563_INT.
bool rtcRead(struct tm& t);
bool rtcWrite(const struct tm& t);

}  // namespace hal
