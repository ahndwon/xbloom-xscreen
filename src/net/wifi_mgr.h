// wifi_mgr.h — Wi-Fi is on only when needed (PLAN.md §3); STA modem sleep; SNTP + RTC holdover.
#pragma once
#include <stdint.h>

namespace wifi {

void begin();
bool staConnect(uint32_t timeoutMs);   // credentials from NVS
bool staUp();
bool syncTime(uint32_t timeoutMs);     // SNTP; on success writes the RTC; else falls back to the RTC
void restoreTimeFromRtc();
bool apStart(char* ssidOut, char* passOut);  // per-session random WPA2 passphrase; AP+STA
void apStop();
void off();                            // WiFi.disconnect(true); WIFI_OFF
const char* staIp();

}  // namespace wifi
