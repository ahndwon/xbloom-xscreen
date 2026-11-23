// XL9535 port 0, using the XL9555-compatible register layout.
#pragma once
#include <stdint.h>

namespace hal {

inline constexpr uint32_t kTrgbI2cHz = 400000;

class TrgbExpander {
 public:
  bool begin();
  bool setMode(uint8_t pin, bool output);
  bool setLevel(uint8_t pin, bool high);
  bool readLevel(uint8_t pin, bool& high);
  bool enablePower();
  bool reset(uint8_t pin, unsigned lowMs, unsigned settleMs);
  bool transfer9(uint16_t word);

 private:
  bool writeOutputs(uint8_t value);
  uint8_t outputs_ = 0;
  uint8_t directions_ = 0;
};

}  // namespace hal
