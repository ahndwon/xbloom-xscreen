#include "pins.h"

#if defined(XB_BOARD_TRGB21)
#include "trgb_expander.h"

#include <Arduino.h>
#include <Wire.h>

namespace hal {
namespace {
constexpr uint8_t kInputReg = 0x00;
constexpr uint8_t kOutputReg = 0x02;
constexpr uint8_t kDirectionReg = 0x06;
constexpr uint8_t kCs = 1u << XB_IO_LCD_CS;
constexpr uint8_t kMosi = 1u << XB_IO_LCD_MOSI;
constexpr uint8_t kSck = 1u << XB_IO_LCD_SCK;

bool readRegister(uint8_t reg, uint8_t& value) {
  Wire.beginTransmission(XB_I2C_EXPANDER);
  Wire.write(reg);
  if (Wire.endTransmission(false) != 0 ||
      Wire.requestFrom(uint8_t(XB_I2C_EXPANDER), uint8_t(1)) != 1) return false;
  value = uint8_t(Wire.read());
  return true;
}

bool writeRegister(uint8_t reg, uint8_t value) {
  Wire.beginTransmission(XB_I2C_EXPANDER);
  Wire.write(reg);
  Wire.write(value);
  return Wire.endTransmission() == 0;
}
}  // namespace

bool TrgbExpander::begin() {
  // Preserve the other GPIOs, including the SD chip select (IO7, input at expander power-on).
  return readRegister(kOutputReg, outputs_) && readRegister(kDirectionReg, directions_);
}

bool TrgbExpander::setMode(uint8_t pin, bool output) {
  const uint8_t mask = 1u << pin;
  const uint8_t next = output ? directions_ & ~mask : directions_ | mask;
  if (!writeRegister(kDirectionReg, next)) return false;
  directions_ = next;
  return true;
}

bool TrgbExpander::writeOutputs(uint8_t value) {
  if (!writeRegister(kOutputReg, value)) return false;
  outputs_ = value;
  return true;
}

bool TrgbExpander::setLevel(uint8_t pin, bool high) {
  const uint8_t mask = 1u << pin;
  return writeOutputs(high ? outputs_ | mask : outputs_ & ~mask);
}

bool TrgbExpander::readLevel(uint8_t pin, bool& high) {
  uint8_t inputs;
  if (!readRegister(kInputReg, inputs)) return false;
  high = (inputs & (1u << pin)) != 0;
  return true;
}

bool TrgbExpander::enablePower() {
  constexpr uint8_t mask = 1u << XB_IO_POWER_EN;
  uint8_t latch, direction;
  bool high;
  return setLevel(XB_IO_POWER_EN, true) && setMode(XB_IO_POWER_EN, true) &&
         readRegister(kOutputReg, latch) && (latch & mask) &&
         readRegister(kDirectionReg, direction) && !(direction & mask) &&
         readLevel(XB_IO_POWER_EN, high) && high;
}

bool TrgbExpander::reset(uint8_t pin, unsigned lowMs, unsigned settleMs) {
  if (!setLevel(pin, false) || !setMode(pin, true)) return false;
  delay(lowMs);
  if (!setLevel(pin, true)) return false;
  delay(settleMs);
  return true;
}

bool TrgbExpander::transfer9(uint16_t word) {
  const uint8_t base = outputs_ & ~(kCs | kSck | kMosi);
  bool ok = writeOutputs(outputs_ & ~kCs);
  for (uint16_t mask = 1u << 8; mask && ok; mask >>= 1) {
    const uint8_t data = base | (word & mask ? kMosi : 0);
    ok = writeOutputs(data) && writeOutputs(data | kSck);
  }
  // Delimit every 9-bit word, as on LilyGO's bus. Deassert CS even on failure.
  return writeOutputs(outputs_ | kCs | kSck) && ok;
}

}  // namespace hal
#endif
