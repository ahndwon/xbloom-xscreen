// settings.h — NVS (Preferences namespace "xb"). The xBloom password is never stored (PLAN.md §5.5, §6).
// NVS is plaintext unless flash + NVS encryption are enabled (README "Hardening").
#pragma once
#include <stdint.h>

#include "xc_forms.h"

namespace settings {

struct Ui {
  uint8_t brightness = 200;   // 0..255
  uint16_t dimAfterS = 30;
  uint16_t offAfterS = 300;
  bool noBattery = true;      // Q1 default: USB-powered without a battery -> BATFET_DIS
  bool showOriginal = false;
};

void begin(const char* ns = "xb");  // tests pass their own namespace
Ui ui();
void setUi(const Ui& u);

bool wifi(char* ssid, size_t ssidCap, char* pass, size_t passCap);
void setWifi(const char* ssid, const char* pass);
void forgetWifi();

bool session(xc::Session& s, char* email, size_t emailCap);
void setSession(const xc::Session& s, const char* email);
void logout();               // token, member, email

bool machine(char* mac, size_t cap, uint8_t& addrType);
void setMachine(const char* mac, uint8_t addrType);
void forgetMachine();

void forgetEverything();     // nvs namespace erase
bool keyExists(const char* key);  // for wipe tests

}  // namespace settings
