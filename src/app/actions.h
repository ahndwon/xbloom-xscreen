// actions.h — the production wipe / login-request handlers (PLAN.md §5.5, §6), factored out so
// the on-device tests run exactly these paths instead of re-implementing them.
#pragma once
#include <stdbool.h>

namespace actions {

// Puts the credentials into the slot and enqueues the data-less Login message. Both succeed or
// both are rolled back (slot wiped). Used by the SoftAP portal and the keyboard setup.
bool requestLogin(const char* email, const char* password);

// Logout: cloud token/member/email keys + account cache (memory and file).
void logout();

// Forget everything: credential slot, every NVS key, local + account recipes. formatFs = true in
// production (LittleFS format); the caller restarts the device.
void forgetAll(bool formatFs = true);

}  // namespace actions
