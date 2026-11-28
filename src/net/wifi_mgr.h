// wifi_mgr.h — Wi-Fi is on only when needed (PLAN.md §3); STA modem sleep; SNTP + RTC holdover.
#pragma once
#include <stdint.h>

namespace wifi {

void begin();
bool staConnect(uint32_t timeoutMs, bool (*cancelled)() = nullptr);  // credentials from NVS
bool phyReadyForUpdate();
bool staConnectForUpdate(uint32_t timeoutMs, bool (*cancelled)());
bool staUp();
bool syncTime(uint32_t timeoutMs, bool (*cancelled)() = nullptr);    // SNTP with RTC fallback
void restoreTimeFromRtc();
bool apStart(char* ssidOut, char* passOut, uint8_t channel = 6);  // stable WPA2 passphrase; AP+STA
uint8_t apChannel();
void apStop();
void off();                            // WiFi.disconnect(true); WIFI_OFF
const char* staIp();

}  // namespace wifi
