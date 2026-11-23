#include "pins.h"

#if defined(XB_BOARD_TRGB21)
#include "board.h"
#include "st7701_rgb.h"
#include "trgb_expander.h"

#include <Arduino.h>
#include <TouchDrvCSTXXX.hpp>
#include <TouchDrvFT6X36.hpp>
#include <TouchDrvGT911.hpp>
#include <Wire.h>
#include <algorithm>
#include <esp_heap_caps.h>

namespace hal {
namespace {
constexpr uint32_t kExpanderPin = 0x80;
TrgbExpander s_expander;
St7701Rgb s_panel;
Display s_display;
TouchDrvCSTXXX s_cst;
TouchDrvFT6X36 s_ft;
TouchDrvGT911 s_gt;
TouchDrvInterface* s_touch = nullptr;
bool s_powerOk = false;

void touchPinMode(uint32_t pin, uint8_t mode) {
  if (pin & kExpanderPin) s_expander.setMode(pin & 0x7F, mode == OUTPUT);
  else pinMode(pin, mode);
}

void touchPinWrite(uint32_t pin, uint8_t level) {
  if (pin & kExpanderPin) s_expander.setLevel(pin & 0x7F, level == HIGH);
  else digitalWrite(pin, level);
}

int touchPinRead(uint32_t pin) {
  if (!(pin & kExpanderPin)) return digitalRead(pin);
  bool high;
  if (!s_expander.readLevel(pin & 0x7F, high)) return -1;
  return high ? HIGH : LOW;
}

template <class Driver>
bool probeTouch(Driver& driver, uint8_t address) {
  Wire.beginTransmission(address);
  if (Wire.endTransmission() != 0) return false;
  driver.setGpioCallback(touchPinMode, touchPinWrite, touchPinRead);
  driver.setPins(kExpanderPin | XB_IO_TP_RST, XB_PIN_TP_INT);
  if (!driver.begin(Wire, address, XB_PIN_I2C_SDA, XB_PIN_I2C_SCL)) return false;
  s_touch = &driver;
  return true;
}

void initTouch() {
  pinMode(XB_PIN_TP_INT, INPUT);
  if (!s_expander.reset(XB_IO_TP_RST, 30, 160)) {
    Serial.println("[boot] touch reset failed");
    return;
  }
  if (probeTouch(s_cst, CST816_SLAVE_ADDRESS)) return;
  if (probeTouch(s_ft, FT3267_SLAVE_ADDRESS)) {
    s_ft.interruptTrigger();
    return;
  }
  if (!probeTouch(s_gt, GT911_SLAVE_ADDRESS_L)) probeTouch(s_gt, GT911_SLAVE_ADDRESS_H);
}
}  // namespace

Display& display() { return s_display; }
bool Display::begin() { return s_powerOk && s_panel.begin(s_expander, s_touch == &s_gt); }
void Display::setBrightness(uint8_t level) { s_panel.setBrightness(level); }
void Display::sleep(bool on) { s_panel.sleep(on); }
bool Display::pushPixels(int x1, int y1, int x2, int y2, const uint16_t* pixels, bool last) {
  return s_panel.pushPixels(x1, y1, x2, y2, pixels, last);
}

BoardStatus boardBegin(bool) {
  BoardStatus status;
  status.psram = psramFound() && heap_caps_get_total_size(MALLOC_CAP_SPIRAM) > 0;
  pinMode(XB_PIN_BOOT, INPUT_PULLUP);
  status.power = s_powerOk = Wire.begin(XB_PIN_I2C_SDA, XB_PIN_I2C_SCL, 400000) &&
                             s_expander.begin() && s_expander.enablePower();
  if (s_powerOk) {
    analogSetPinAttenuation(XB_PIN_BAT_ADC, ADC_11db);
    initTouch();
    status.touch = s_touch != nullptr;
    status.display = status.psram && display().begin();
  }
  Serial.printf("[boot] touch controller: %s\n", touchModelName());
  return status;
}

PowerStatus powerStatus() {
  PowerStatus status;
  status.present = s_powerOk;
  if (status.present) {
    constexpr unsigned kSamples = 8;
    uint32_t sum = 0;
    for (unsigned i = 0; i < kSamples; ++i) sum += analogReadMilliVolts(XB_PIN_BAT_ADC);
    status.battMv = uint16_t(sum * 2 / kSamples);  // 1:2 divider
  }
  return status;  // TP4065 has no VBUS or charge state telemetry
}

bool supportsBatteryDisconnect() { return false; }
bool setBatteryDisconnected(bool) { return false; }
const char* powerFailureReason(bool) { return "expander power-enable readback failed"; }

const char* touchModelName() { return s_touch ? s_touch->getModelName() : "None"; }

bool touchRead(int16_t& x, int16_t& y) {
  if (!s_touch || (s_touch == &s_ft && !s_ft.isPressed())) return false;
  // Poll CST820 even when INT is high. Reserve space for each driver's maximum contact count.
  int16_t xs[5] = {}, ys[5] = {};
  if (s_touch->getPoint(xs, ys, 1) == 0) return false;
  const int rawX = XB_TOUCH_SWAP_XY ? ys[0] : xs[0];
  const int rawY = XB_TOUCH_SWAP_XY ? xs[0] : ys[0];
  x = std::clamp(XB_TOUCH_MIRROR_X ? XB_LCD_W - 1 - rawX : rawX, 0, XB_LCD_W - 1);
  y = std::clamp(XB_TOUCH_MIRROR_Y ? XB_LCD_H - 1 - rawY : rawY, 0, XB_LCD_H - 1);
  return true;
}

bool bootButtonDown() { return digitalRead(XB_PIN_BOOT) == LOW; }
bool rtcRead(struct tm&) { return false; }
bool rtcWrite(const struct tm&) { return false; }

}  // namespace hal
#endif
