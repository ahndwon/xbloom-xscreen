#include "board.h"

#include <Arduino.h>
#include <SensorPCF8563.hpp>
#include <TouchDrvCST92xx.h>
#include <Wire.h>
#include <esp_heap_caps.h>

#include "pins.h"

namespace hal {

namespace {
Co5300 s_display;
Sy6970 s_power;
TouchDrvCST92xx s_touch;
bool s_touchOk = false;
SensorPCF8563 s_rtc;
bool s_rtcOk = false;

int16_t mapAxis(int16_t raw) {
  int v = (XB_LCD_W - 1) - raw;  // 465 - raw: raw 0 stays on the panel (PLAN.md §1)
  if (v < 0) v = 0;
  if (v > XB_LCD_W - 1) v = XB_LCD_W - 1;
  return int16_t(v);
}
}  // namespace

Co5300& display() { return s_display; }
Sy6970& power() { return s_power; }

BoardStatus boardBegin(bool noBattery) {
  BoardStatus st;
  st.psram = psramFound() && heap_caps_get_total_size(MALLOC_CAP_SPIRAM) > 0;
  pinMode(XB_PIN_BOOT, INPUT_PULLUP);
  Wire.begin(XB_PIN_I2C_SDA, XB_PIN_I2C_SCL, 400000);
  st.power = s_power.begin(Wire, noBattery);  // before the radios start
  st.display = s_display.begin();
  s_touch.jumpCheck();
  s_touch.setPins(-1, XB_PIN_TP_INT);
  s_touchOk = s_touch.begin(Wire, XB_I2C_TOUCH, XB_PIN_I2C_SDA, XB_PIN_I2C_SCL);
  st.touch = s_touchOk;
  s_rtcOk = s_rtc.init(Wire, XB_PIN_I2C_SDA, XB_PIN_I2C_SCL);
  return st;
}

bool touchRead(int16_t& x, int16_t& y) {
  if (!s_touchOk) return false;
  int16_t xs[2], ys[2];
  const uint8_t n = s_touch.getPoint(xs, ys, 1);
  if (n == 0) return false;
  x = mapAxis(xs[0]);
  y = mapAxis(ys[0]);
  return true;
}

bool bootButtonDown() { return digitalRead(XB_PIN_BOOT) == LOW; }

bool rtcRead(struct tm& t) {
  if (!s_rtcOk) return false;
  s_rtc.getDateTime(&t);
  return t.tm_year + 1900 >= 2024 && t.tm_year + 1900 < 2100;
}

bool rtcWrite(const struct tm& t) {
  if (!s_rtcOk) return false;
  s_rtc.setDateTime(uint16_t(t.tm_year + 1900), uint8_t(t.tm_mon + 1), uint8_t(t.tm_mday), uint8_t(t.tm_hour),
                    uint8_t(t.tm_min), uint8_t(t.tm_sec));
  return true;
}

}  // namespace hal
