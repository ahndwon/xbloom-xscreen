#include "wifi_scan.h"

#include <Arduino.h>
#include <WiFi.h>
#include <esp_wifi_types.h>
#include <freertos/FreeRTOS.h>

#include "app/radio_arbiter.h"

namespace wscan {

namespace {
// Active scan, short dwell: in AP+STA mode the SoftAP leaves its channel while scanning (the driver
// returns to the home channel between channels), so keep the whole sweep around 1.5-2 s. The
// Arduino core uses min 100 ms and a completion timeout of 20 x max, hence 150 rather than 120.
constexpr uint32_t kMsPerChan = 150;

portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
List s_list;              // guarded by s_mux
State s_state = State::Idle;
uint32_t s_takenAt = 0;   // millis() when s_list was filled
uint32_t s_version = 0;
bool s_poweredOn = false;  // we switched Wi-Fi on for this scan (no portal): switch it off again
bool s_holdRadio = false;  // we took the radio arbiter for this scan

void setState(State st) {
  portENTER_CRITICAL(&s_mux);
  s_state = st;
  ++s_version;
  portEXIT_CRITICAL(&s_mux);
}

void finishRadio() {
  if (s_poweredOn && WiFi.status() != WL_CONNECTED && !radio::portalUp()) {
    WiFi.mode(WIFI_OFF);
  }
  s_poweredOn = false;
  if (s_holdRadio) radio::release(radio::Owner::Net);
  s_holdRadio = false;
}

bool begin() {
  const int16_t r = WiFi.scanNetworks(true, false, false, kMsPerChan);
  return r == WIFI_SCAN_RUNNING;
}

bool stationOnAp() { return (WiFi.getMode() & WIFI_MODE_AP) && WiFi.softAPgetStationNum() > 0; }

// Collects the driver's results (n >= 0) into the cache and frees them.
void collect(int16_t n) {
  static List fresh;  // ~800 B: keep it off the Net task stack
  fresh.clear();
  char own[33] = "";
  if (WiFi.getMode() & WIFI_MODE_AP) strlcpy(own, WiFi.softAPSSID().c_str(), sizeof own);
  for (int16_t i = 0; i < n; ++i) {
    const auto* ap = static_cast<const wifi_ap_record_t*>(WiFi.getScanInfoByIndex(i));
    if (!ap) continue;
    fresh.add(ap->ssid, sizeof ap->ssid, ap->rssi, ap->authmode != WIFI_AUTH_OPEN, own, ap->primary);
  }
  WiFi.scanDelete();
  Serial.printf("[scan] %d BSS -> %u networks\n", int(n), unsigned(fresh.n));
  portENTER_CRITICAL(&s_mux);
  s_list = fresh;
  s_takenAt = millis();
  s_state = State::Done;
  ++s_version;
  portEXIT_CRITICAL(&s_mux);
}
}  // namespace

State scanBeforeAp() {
  if (s_state == State::Scanning) { WiFi.scanDelete(); finishRadio(); }
  if (!(WiFi.getMode() & WIFI_MODE_STA)) WiFi.mode(WIFI_STA);
  const int16_t n = WiFi.scanNetworks(false, false, false, kMsPerChan);
  Serial.printf("[scan] before AP -> %d\n", int(n));
  if (n < 0) {
    WiFi.scanDelete();
    setState(State::Failed);
  } else {
    collect(n);
  }
  return s_state;
}

uint8_t channelOf(const char* ssid) {
  portENTER_CRITICAL(&s_mux);
  const uint8_t c = s_list.channelOf(ssid);
  portEXIT_CRITICAL(&s_mux);
  return c;
}

uint8_t strongestChannel() {
  portENTER_CRITICAL(&s_mux);
  const uint8_t c = s_list.n ? s_list.v[0].channel : 0;
  portEXIT_CRITICAL(&s_mux);
  return c;
}

State request(bool force, bool* refused) {
  if (refused) *refused = false;
  if (s_state == State::Scanning) return s_state;
  if (stationOnAp()) {  // scanning would hop channels and drop the phone
    if (refused) *refused = true;
    return s_state;
  }
  if (!force && s_state == State::Done && millis() - s_takenAt < kCacheMs) return s_state;
  if (WiFi.getMode() == WIFI_OFF) {
    // On-device picker (no portal): Wi-Fi is normally off; borrow the radio briefly.
    if (!radio::tryAcquire(radio::Owner::Net)) { setState(State::Failed); return s_state; }
    s_holdRadio = true;
    WiFi.mode(WIFI_STA);
    WiFi.setSleep(true);  // BLE coexistence (setSleep(false) is not allowed with BT on)
    s_poweredOn = true;
  }
  bool ok = begin();
  if (!ok && WiFi.status() != WL_CONNECTED) {
    // A station that keeps retrying a wrong/absent network refuses scans ("STA connecting"):
    // stop that attempt (the AP stays up) and try once more.
    WiFi.disconnect(false, false);
    delay(20);
    ok = begin();
  }
  Serial.printf("[scan] start -> %d\n", int(ok));
  if (!ok) {
    finishRadio();
    setState(State::Failed);
    return s_state;
  }
  setState(State::Scanning);
  return s_state;
}

void poll() {
  if (s_state != State::Scanning) return;
  const int16_t n = WiFi.scanComplete();
  if (n == WIFI_SCAN_RUNNING) return;
  if (n < 0) {
    Serial.println("[scan] failed");
    WiFi.scanDelete();
    finishRadio();
    setState(State::Failed);
    return;
  }
  collect(n);
  finishRadio();
}

void reset() {
  if (s_state == State::Scanning) WiFi.scanDelete();
  finishRadio();
  portENTER_CRITICAL(&s_mux);
  s_list.clear();
  s_state = State::Idle;
  ++s_version;
  portEXIT_CRITICAL(&s_mux);
}

State snapshot(List& out, uint32_t& ageMs, uint32_t& version) {
  portENTER_CRITICAL(&s_mux);
  out = s_list;
  ageMs = millis() - s_takenAt;
  version = s_version;
  const State st = s_state;
  portEXIT_CRITICAL(&s_mux);
  return st;
}

}  // namespace wscan
