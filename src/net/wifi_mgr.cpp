#include <Preferences.h>
#include "wifi_mgr.h"

#include <WiFi.h>
#include <esp_wifi.h>
#include <esp_random.h>
#include <string.h>
#include <sys/time.h>
#include <time.h>

#include "app/credential_slot.h"
#include "app/settings.h"
#include "board.h"

namespace wifi {

namespace {
bool s_ap = false;
char s_ip[16] = "";
}  // namespace

void begin() {
  WiFi.persistent(false);  // the core keeps no copy of the STA credentials; ours in NVS is the only one
  WiFi.mode(WIFI_OFF);
}

bool staConnect(uint32_t timeoutMs, bool (*cancelled)()) {
  if (cancelled && cancelled()) return false;
  char ssid[33] = {0}, pass[65] = {0};
  if (!settings::wifi(ssid, sizeof ssid, pass, sizeof pass)) return false;
  WiFi.mode(s_ap ? WIFI_AP_STA : WIFI_STA);
  WiFi.setSleep(true);  // modem sleep: BLE coexistence
  WiFi.begin(ssid, pass);
  creds::zero(pass, sizeof pass);
  const uint32_t t0 = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - t0 < timeoutMs) {
    if (cancelled && cancelled()) return false;
    delay(50);
  }
  if (cancelled && cancelled()) return false;
  const bool ok = WiFi.status() == WL_CONNECTED;
  if (ok) strlcpy(s_ip, WiFi.localIP().toString().c_str(), sizeof s_ip);
  return ok;
}

bool staUp() { return WiFi.status() == WL_CONNECTED; }
const char* staIp() { return staUp() ? s_ip : ""; }

void restoreTimeFromRtc() {
  struct tm t = {};
  if (!hal::rtcRead(t)) return;
  setenv("TZ", "UTC0", 1);
  tzset();
  const time_t e = mktime(&t);
  struct timeval tv = {e, 0};
  settimeofday(&tv, nullptr);
}

bool syncTime(uint32_t timeoutMs, bool (*cancelled)()) {
  if (cancelled && cancelled()) return false;
  configTime(0, 0, "pool.ntp.org", "time.cloudflare.com");
  const uint32_t t0 = millis();
  while (time(nullptr) < 1700000000 && millis() - t0 < timeoutMs) {
    if (cancelled && cancelled()) return false;
    delay(50);
  }
  if (cancelled && cancelled()) return false;
  if (time(nullptr) >= 1700000000) {
    time_t now = time(nullptr);
    struct tm t;
    gmtime_r(&now, &t);
    hal::rtcWrite(t);
    return true;
  }
  restoreTimeFromRtc();
  return time(nullptr) >= 1700000000;
}

bool apStart(char* ssidOut, char* passOut, uint8_t channel) {
  if (channel < 1 || channel > 13) channel = 6;
  static const char alphabet[] = "abcdefghjkmnpqrstuvwxyz23456789";  // no look-alikes
  uint8_t mac[6];
  WiFi.macAddress(mac);
  snprintf(ssidOut, 33, "xbloom-screen-%02X%02X", mac[4], mac[5]);
  // Stable per-device passphrase (kept in NVS): phones remember the network, so a new random
  // password on every boot made them silently retry the old one and never join.
  {
    Preferences p;
    p.begin("xb_ap", false);
    String saved = p.getString("pass", "");
    if (saved.length() == 12) {
      strlcpy(passOut, saved.c_str(), 13);
    } else {
      for (int i = 0; i < 12; ++i) passOut[i] = alphabet[esp_random() % (sizeof alphabet - 1)];
      passOut[12] = 0;
      p.putString("pass", passOut);
    }
    p.end();
  }
  WiFi.mode(WIFI_AP_STA);
  static bool evts = false;
  if (!evts) {
    evts = true;
    WiFi.onEvent([](arduino_event_id_t e, arduino_event_info_t) {
      if (e == ARDUINO_EVENT_WIFI_AP_STACONNECTED) Serial.println("[wifi] AP station connected");
      if (e == ARDUINO_EVENT_WIFI_AP_STADISCONNECTED) Serial.println("[wifi] AP station left");
      if (e == ARDUINO_EVENT_WIFI_AP_STAIPASSIGNED) Serial.println("[wifi] AP gave out an IP");
    });
  }
  WiFi.softAPConfig(IPAddress(192, 168, 4, 1), IPAddress(192, 168, 4, 1), IPAddress(255, 255, 255, 0));
  // Same channel as the home network when known: the single radio follows the STA's channel, so a
  // different AP channel would hop on Save Wi-Fi / Login and drop the phone.
  s_ap = WiFi.softAP(ssidOut, passOut, channel, 0, 1);  // one station
  Serial.printf("[wifi] softAP %s ch%u -> %d\n", ssidOut, unsigned(channel), int(s_ap));
  return s_ap;
}

uint8_t apChannel() {
  wifi_config_t c = {};
  if (!s_ap || esp_wifi_get_config(WIFI_IF_AP, &c) != ESP_OK) return 0;
  return c.ap.channel;
}

void apStop() {
  if (s_ap) WiFi.softAPdisconnect(true);
  s_ap = false;
}

void off() {
  apStop();
  WiFi.disconnect(true);
  WiFi.mode(WIFI_OFF);
  s_ip[0] = 0;
}

}  // namespace wifi
