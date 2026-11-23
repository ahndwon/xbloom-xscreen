// Board-independent display, power, touch and clock interfaces.
#pragma once
#include <stdint.h>
#include <time.h>

namespace hal {

class Display {
 public:
  bool begin();                          // bus and board power are initialized by boardBegin
  void setBrightness(uint8_t level);     // 0..255
  void sleep(bool on);
  // Inclusive coordinates, with RGB565 byte order selected in lv_conf.h.
  bool pushPixels(int x1, int y1, int x2, int y2, const uint16_t* pixels, bool last);
};

enum class ChargeState : uint8_t { None, Precharge, Fast, Done, Unknown };

struct PowerStatus {
  bool present = false;    // board power controller answered
  bool vbusKnown = false;
  bool vbus = false;
  uint16_t battMv = 0;     // 0 when no reading
  ChargeState chargeState = ChargeState::Unknown;
};

struct BoardStatus {
  bool psram = false;
  bool power = false;
  bool display = false;
  bool touch = false;
};

BoardStatus boardBegin(bool noBattery);
Display& display();
// Pass false to skip an on-demand battery ADC sample on boards without VBUS telemetry.
PowerStatus powerStatus(bool sampleBattery = true);
bool supportsBatteryDisconnect();
bool setBatteryDisconnected(bool disconnected);
const char* powerFailureReason(bool noBattery);
const char* touchModelName();
// Coordinates are mapped to the selected panel. Returns true while pressed.
bool touchRead(int16_t& x, int16_t& y);
bool bootButtonDown();
// Board clock for TLS time holdover. Returns false when unavailable.
bool rtcRead(struct tm& t);
bool rtcWrite(const struct tm& t);

}  // namespace hal
