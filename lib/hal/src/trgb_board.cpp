#include "pins.h"

#if defined(XB_BOARD_TRGB21)
#include "board.h"
#include "gt911_pointer.h"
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
uint8_t s_gtAddress = 0;
Gt911Pointer s_gtPointer;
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
bool beginTouch(Driver& driver, uint8_t address, int irqPin = XB_PIN_TP_INT) {
  driver.setGpioCallback(touchPinMode, touchPinWrite, touchPinRead);
  driver.setPins(kExpanderPin | XB_IO_TP_RST, irqPin);
  if (!driver.begin(Wire, address, XB_PIN_I2C_SDA, XB_PIN_I2C_SCL)) return false;
  s_touch = &driver;
  return true;
}

template <class Driver>
bool probeTouch(Driver& driver, uint8_t address) {
  Wire.beginTransmission(address);
  return Wire.endTransmission() == 0 && beginTouch(driver, address);
}

bool resetGt911(uint8_t address) {
  if (!s_expander.setLevel(XB_IO_TP_RST, false) || !s_expander.setMode(XB_IO_TP_RST, true)) return false;
  delay(12);
  digitalWrite(XB_PIN_TP_INT, address == GT911_SLAVE_ADDRESS_H ? HIGH : LOW);
  pinMode(XB_PIN_TP_INT, OUTPUT);
  delayMicroseconds(120);
  if (!s_expander.setLevel(XB_IO_TP_RST, true)) {
    pinMode(XB_PIN_TP_INT, INPUT);
    return false;
  }
  delay(6);
  digitalWrite(XB_PIN_TP_INT, LOW);
  delay(50);
  pinMode(XB_PIN_TP_INT, INPUT);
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
  for (const uint8_t address : {GT911_SLAVE_ADDRESS_L, GT911_SLAVE_ADDRESS_H}) {
    // Leaving IRQ unset skips SensorLib's pin reset and makes begin check this address's ID.
    if (resetGt911(address) && beginTouch(s_gt, address, SENSOR_PIN_NONE)) {
      s_gtAddress = address;
      return;
    }
  }
}

bool readGt911Register(uint16_t reg, uint8_t* data, uint8_t size) {
  Wire.beginTransmission(s_gtAddress);
  Wire.write(highByte(reg));
  Wire.write(lowByte(reg));
  if (Wire.endTransmission(false) != 0 || Wire.requestFrom(s_gtAddress, size) != size) return false;
  for (uint8_t i = 0; i < size; ++i) data[i] = uint8_t(Wire.read());
  return true;
}

Gt911Report readGt911Report(int16_t& x, int16_t& y) {
  uint8_t status;
  if (!readGt911Register(GT911_POINT_INFO, &status, 1)) return Gt911Report::Error;
  if (!GT911_GET_BUFFER_STATUS(status)) return Gt911Report::NoData;

  const uint8_t contacts = GT911_GET_POINT(status);
  if (contacts > 0 && contacts <= 5) {
    uint8_t firstPoint[5];  // track ID, little-endian X, little-endian Y
    if (!readGt911Register(GT911_POINT_1, firstPoint, sizeof firstPoint)) return Gt911Report::Error;
    x = int16_t(firstPoint[1] | (firstPoint[2] << 8));
    y = int16_t(firstPoint[3] | (firstPoint[4] << 8));
  }

  Wire.beginTransmission(s_gtAddress);
  Wire.write(highByte(GT911_POINT_INFO));
  Wire.write(lowByte(GT911_POINT_INFO));
  Wire.write(uint8_t(0));
  if (Wire.endTransmission() != 0 || contacts > 5) return Gt911Report::Error;
  return contacts ? Gt911Report::Pressed : Gt911Report::Released;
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
  status.power = s_powerOk = Wire.begin(XB_PIN_I2C_SDA, XB_PIN_I2C_SCL, kTrgbI2cHz) &&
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

PowerStatus powerStatus(bool sampleBattery) {
  PowerStatus status;
  status.present = s_powerOk;
  if (status.present && sampleBattery) {
    constexpr unsigned kSamples = 8;
    constexpr uint32_t kSampleIntervalMs = 10000;
    static uint32_t sampledAt = 0;
    static uint16_t battMv = 0;
    static bool sampled = false;
    const uint32_t now = millis();
    if (!sampled || now - sampledAt >= kSampleIntervalMs) {
      uint32_t sum = 0;
      for (unsigned i = 0; i < kSamples; ++i) sum += analogReadMilliVolts(XB_PIN_BAT_ADC);
      battMv = uint16_t(sum * 2 / kSamples);  // 1:2 divider
      sampledAt = now;
      sampled = true;
    }
    status.battMv = battMv;
  }
  return status;  // TP4065 has no VBUS or charge state telemetry
}

bool supportsBatteryDisconnect() { return false; }
bool setBatteryDisconnected(bool) { return false; }
const char* powerFailureReason(bool) { return "expander power-enable readback failed"; }

const char* touchModelName() { return s_touch ? s_touch->getModelName() : "None"; }

bool touchRead(int16_t& x, int16_t& y) {
  if (!s_touch || (s_touch == &s_ft && !s_ft.isPressed())) return false;
  int16_t firstX = 0, firstY = 0;
  if (s_touch == &s_gt) {
    const auto report = readGt911Report(firstX, firstY);
    s_gtPointer = updateGt911Pointer(s_gtPointer, report, millis(), firstX, firstY);
    if (!s_gtPointer.pressed) return false;
    firstX = s_gtPointer.x;
    firstY = s_gtPointer.y;
  } else {
    // Poll CST820 even when INT is high. Reserve space for the drivers' contact counts.
    int16_t xs[5] = {}, ys[5] = {};
    if (s_touch->getPoint(xs, ys, 1) == 0) return false;
    firstX = xs[0];
    firstY = ys[0];
  }
  const int rawX = XB_TOUCH_SWAP_XY ? firstY : firstX;
  const int rawY = XB_TOUCH_SWAP_XY ? firstX : firstY;
  x = std::clamp(XB_TOUCH_MIRROR_X ? XB_LCD_W - 1 - rawX : rawX, 0, XB_LCD_W - 1);
  y = std::clamp(XB_TOUCH_MIRROR_Y ? XB_LCD_H - 1 - rawY : rawY, 0, XB_LCD_H - 1);
  return true;
}

bool bootButtonDown() { return digitalRead(XB_PIN_BOOT) == LOW; }
bool rtcRead(struct tm&) { return false; }
bool rtcWrite(const struct tm&) { return false; }

}  // namespace hal
#endif
