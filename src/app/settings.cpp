#include "settings.h"

#include <Preferences.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <string.h>

namespace settings {

namespace {
Preferences s_p;
SemaphoreHandle_t s_mx = nullptr;
Ui s_ui;
bool s_uiLoaded = false;
struct Lock {
  Lock() { xSemaphoreTake(s_mx, portMAX_DELAY); }
  ~Lock() { xSemaphoreGive(s_mx); }
};
bool getStr(const char* k, char* out, size_t cap) {
  if (!s_p.isKey(k)) { if (cap) out[0] = 0; return false; }
  const size_t n = s_p.getString(k, out, cap);
  return n > 0 && out[0];
}
}  // namespace

void begin(const char* ns) {
  s_mx = xSemaphoreCreateMutex();
  s_p.begin(ns, false);
}

Ui ui() {
  Lock l;
  if (s_uiLoaded) return s_ui;
  Ui u;
  u.brightLevel = dispcfg::clampLevel(s_p.getUChar("bl_act", u.brightLevel));
  u.standbyLevel = dispcfg::clampLevel(s_p.getUChar("bl_stby", u.standbyLevel));
  u.screenOffS = s_p.getUShort("scr_off_s", u.screenOffS);
  if (!dispcfg::validTimeout(u.screenOffS)) u.screenOffS = dispcfg::kDefaultTimeoutS;
  u.noBattery = s_p.getBool("no_batt", u.noBattery);
  u.showOriginal = s_p.getBool("show_orig", u.showOriginal);
  u.lang = s_p.getUChar("lang", u.lang);
  if (u.lang > 2) u.lang = 0;
  s_ui = u;
  s_uiLoaded = true;
  return u;
}

void setUi(const Ui& u) {
  Lock l;
  s_ui = u;
  s_uiLoaded = true;
  if (s_p.getUChar("bl_act", 0) != u.brightLevel) s_p.putUChar("bl_act", u.brightLevel);
  if (s_p.getUChar("bl_stby", 0) != u.standbyLevel) s_p.putUChar("bl_stby", u.standbyLevel);
  if (s_p.getUShort("scr_off_s", 0xFFFF) != u.screenOffS) s_p.putUShort("scr_off_s", u.screenOffS);
  s_p.putBool("no_batt", u.noBattery);
  s_p.putBool("show_orig", u.showOriginal);
  s_p.putUChar("lang", u.lang);
}

bool swipeSeen() {
  Lock l;
  return s_p.getBool("swipe_seen", false);
}

void setSwipeSeen() {
  Lock l;
  if (!s_p.getBool("swipe_seen", false)) s_p.putBool("swipe_seen", true);  // one write, this key only
}

bool region(char* cc, size_t cap) {
  Lock l;
  return getStr("region", cc, cap);
}

void setRegion(const char* cc) {
  Lock l;
  if (cc && cc[0]) s_p.putString("region", cc);
  else if (s_p.isKey("region")) s_p.remove("region");
}

bool haveWifi() {
  Lock l;
  char ssid[33];
  return getStr("wifi_ssid", ssid, sizeof ssid);
}

bool wifi(char* ssid, size_t ssidCap, char* pass, size_t passCap) {
  Lock l;
  const bool ok = getStr("wifi_ssid", ssid, ssidCap);
  getStr("wifi_pass", pass, passCap);
  return ok;
}

void setWifi(const char* ssid, const char* pass) {
  Lock l;
  s_p.putString("wifi_ssid", ssid);
  s_p.putString("wifi_pass", pass ? pass : "");
}

void forgetWifi() {
  Lock l;
  s_p.remove("wifi_ssid");
  s_p.remove("wifi_pass");
}

bool session(xc::Session& s, char* email, size_t emailCap) {
  Lock l;
  s = xc::Session();
  s.memberId = s_p.getULong("cloud_member", 0);
  getStr("cloud_token", s.token, sizeof s.token);
  getStr("cloud_email", email, emailCap);
  return s.valid();
}

void setSession(const xc::Session& s, const char* email) {
  Lock l;
  s_p.putULong("cloud_member", s.memberId);
  s_p.putString("cloud_token", s.token);  // verbatim
  s_p.putString("cloud_email", email ? email : "");
}

void logout() {
  Lock l;
  s_p.remove("cloud_token");
  s_p.remove("cloud_member");
  s_p.remove("cloud_email");
  if (s_p.isKey("region")) s_p.remove("region");
}

bool machine(char* mac, size_t cap, uint8_t& addrType) {
  Lock l;
  addrType = s_p.getUChar("ble_addr_type", 0);
  return getStr("ble_mac", mac, cap);
}

void setMachine(const char* mac, uint8_t addrType) {
  Lock l;
  s_p.putString("ble_mac", mac);
  s_p.putUChar("ble_addr_type", addrType);
}

void forgetMachine() {
  Lock l;
  s_p.remove("ble_mac");
  s_p.remove("ble_addr_type");
}

void forgetEverything() {
  Lock l;
  s_p.clear();
  s_ui = Ui();
}

bool keyExists(const char* key) {
  Lock l;
  return s_p.isKey(key);
}

}  // namespace settings
