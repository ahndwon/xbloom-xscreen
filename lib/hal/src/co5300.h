// co5300.h — minimal CO5300 QSPI AMOLED driver on ESP-IDF spi_master (MIT, our own code).
//
// Written from the CO5300 datasheet (refs/lilygo-amoled/information/CO5300_V0.01.pdf); register
// values (init sequence, column offset 6) are facts observed in the LilyGO examples. No code from
// the GPL-3.0 Arduino_GFX / Arduino_DriveBus files is used (PLAN.md "Licensing").
//
// QSPI framing: every transfer is  CMD(8, 1 line) | ADDR(24, 1 line) = 00 reg 00 | data.
//   register write : CMD 0x02, data on 1 line
//   pixel write    : CMD 0x32, ADDR 00 2C 00 (RAMWR), data on 4 lines
// CS is driven by hand so one RAMWR can span many DMA chunks.
#pragma once
#include <stddef.h>
#include <stdint.h>

namespace hal {

class Co5300 {
 public:
  bool begin();
  // Pushes a rectangle (inclusive coordinates, even-aligned by the caller's rounder) of
  // big-endian RGB565 pixels (LV_COLOR_16_SWAP). Blocks until the last chunk is queued.
  // Returns false (and latches failed()) if the SPI driver rejected a transfer; never waits for
  // a transaction that was not accepted.
  bool pushPixels(int x1, int y1, int x2, int y2, const uint16_t* px);
  void setBrightness(uint8_t level);  // register 0x51, 0..255
  void sleep(bool on);                // 0x28/0x10 vs 0x11/0x29
  uint8_t brightness() const { return brightness_; }
  bool ok() const { return ok_; }
  uint32_t spiErrors() const { return spiErrors_; }

 private:
  bool writeReg(uint8_t reg, const uint8_t* data, size_t n);
  bool writeReg1(uint8_t reg, uint8_t v) { return writeReg(reg, &v, 1); }
  bool setWindow(int x1, int y1, int x2, int y2);
  uint32_t spiErrors_ = 0;
  bool ok_ = false;
  uint8_t brightness_ = 0;
};

}  // namespace hal
