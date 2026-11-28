// ST7701S panel init via 9-bit SPI, then native RGB565 over the ESP32-S3 RGB peripheral.
#pragma once
#include <stdint.h>
#include <esp_lcd_panel_ops.h>

namespace hal {

class TrgbExpander;

class St7701Rgb {
 public:
  static bool vsyncAvailable();
  static bool waitForVsync();
  bool begin(TrgbExpander& io, bool use28InchPanel);
  void setBrightness(uint8_t level);
  void sleep(bool on);
  bool pushPixels(int x1, int y1, int x2, int y2, const uint16_t* pixels, bool last);

 private:
  void applyBacklight();
  esp_lcd_panel_handle_t panel_ = nullptr;
  uint8_t brightness_ = 0;
  uint8_t steps_ = 0;
  bool sleeping_ = false;
};

}  // namespace hal
