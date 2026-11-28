// settings.h — NVS (Preferences namespace "xb"). The xBloom password is never stored (PLAN.md §5.5, §6).
// NVS is plaintext unless flash + NVS encryption are enabled (README "Hardening").
#pragma once
#include <stdint.h>

#include "display_cfg.h"
#include "xc_forms.h"

namespace settings {

struct Ui {
  // Display (display_cfg.h). NVS "bl_act", "bl_stby", "scr_off_s" (the old "bright"/"dim_s"/"off_s"
  // keys are no longer read).
  uint8_t brightLevel = dispcfg::kDefaultActive;     // 1..5, active use
  uint8_t standbyLevel = dispcfg::kDefaultStandby;   // 1..5, dimmed while idle (<= active)
  uint16_t screenOffS = dispcfg::kDefaultTimeoutS;   // 30/60/120/300/600, 0 = never
  bool noBattery = true;      // Q1 default: USB-powered without a battery -> BATFET_DIS
  bool showOriginal = false;
  uint8_t lang = 0;           // i18n::Pref: 0 Auto (region), 1 English, 2 Korean  (NVS "lang")
};

void begin(const char* ns = "xb");  // tests pass their own namespace
Ui ui();
void setUi(const Ui& u);

// One-shot onboarding flag: the user has swiped the home screen at least once, so the swipe hint
// never plays again. NVS "swipe_seen"; read / written on its own (never through setUi()).
bool swipeSeen();
void setSwipeSeen();

bool haveWifi();
bool wifi(char* ssid, size_t ssidCap, char* pass, size_t passCap);
void setWifi(const char* ssid, const char* pass);
void forgetWifi();

bool session(xc::Session& s, char* email, size_t emailCap);
void setSession(const xc::Session& s, const char* email);
void logout();               // token, member, email

// Region code learned from the xBloom login response (e.g. "KR"); empty when the response had
// none. Used only for the "Auto (region)" UI language. NVS "region"; cleared by logout().
bool region(char* cc, size_t cap);
void setRegion(const char* cc);

bool machine(char* mac, size_t cap, uint8_t& addrType);
void setMachine(const char* mac, uint8_t addrType);
void forgetMachine();

void forgetEverything();     // nvs namespace erase
bool keyExists(const char* key);  // for wipe tests

}  // namespace settings
