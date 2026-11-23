// radio_arbiter.h — single 2.4 GHz radio, software TDM (PLAN.md §3 "Radio arbiter").
// Taken by both sides before they start; Wi-Fi only on when needed.
#pragma once
#include <stdint.h>

namespace radio {

enum class Owner : uint8_t { Idle, Net, Machine };

void begin();
bool tryAcquire(Owner o);   // false if the other side holds it
void release(Owner o);
Owner owner();
// TLS handshake in progress: the Machine task does not start a BLE scan meanwhile.
void setTlsActive(bool on);
bool tlsActive();
// Portal up: loads are disabled (§3).
void setPortalUp(bool on);
bool portalUp();

}  // namespace radio
