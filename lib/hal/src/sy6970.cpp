#include "pins.h"

#if defined(XB_BOARD_AMOLED175)
#include "sy6970.h"

namespace hal {

namespace {
constexpr uint8_t REG02 = 0x02;  // bit7 CONV_START, bit6 CONV_RATE (continuous ADC)
constexpr uint8_t REG07 = 0x07;  // bits 5:4 WATCHDOG (00 = disabled)
constexpr uint8_t REG09 = 0x09;  // bit5 BATFET_DIS
constexpr uint8_t REG0B = 0x0B;  // VBUS_STAT 7:5, CHRG_STAT 4:3, PG_STAT 2
constexpr uint8_t REG0E = 0x0E;  // BATV 6:0, 2304 mV + 20 mV/LSB
}  // namespace

bool Sy6970::rd(uint8_t reg, uint8_t& v) {
  w_->beginTransmission(XB_I2C_SY6970);
  w_->write(reg);
  if (w_->endTransmission(false) != 0) return false;
  if (w_->requestFrom(uint8_t(XB_I2C_SY6970), uint8_t(1)) != 1) return false;
  v = w_->read();
  return true;
}

bool Sy6970::wr(uint8_t reg, uint8_t v) {
  w_->beginTransmission(XB_I2C_SY6970);
  w_->write(reg);
  w_->write(v);
  return w_->endTransmission() == 0;
}

bool Sy6970::update(uint8_t reg, uint8_t mask, uint8_t value) {
  uint8_t v;
  if (!rd(reg, v)) return false;
  v = uint8_t((v & ~mask) | (value & mask));
  if (!wr(reg, v)) return false;
  uint8_t back;
  return rd(reg, back) && (back & mask) == (value & mask);  // read back (M0 checklist)
}

bool Sy6970::begin(TwoWire& w, bool noBattery) {
  w_ = &w;
  uint8_t v;
  present_ = rd(REG0B, v);
  if (!present_) return false;
  bool ok = update(REG07, 0x30, 0x00);   // watchdog off
  ok &= update(REG02, 0xC0, 0xC0);       // ADC continuous + start
  ok &= setBatfetDisabled(noBattery);
  return ok;
}

bool Sy6970::setBatfetDisabled(bool dis) {
  if (!present_) return false;
  return update(REG09, 0x20, dis ? 0x20 : 0x00);
}

PowerStatus Sy6970::status() {
  PowerStatus s;
  s.present = present_;
  if (!present_) return s;
  uint8_t b = 0, e = 0;
  if (rd(REG0B, b)) {
    s.vbusKnown = true;
    s.vbus = (b & 0x04) != 0;
    s.chargeState = ChargeState((b >> 3) & 0x03);
  }
  if (rd(REG0E, e) && (e & 0x7F)) s.battMv = uint16_t(2304 + 20 * (e & 0x7F));
  return s;
}

}  // namespace hal
#endif
