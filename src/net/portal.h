// portal.h — SoftAP captive portal (primary credential route) and the STA "web setup" page
// (no credentials: share import + recipe JSON + status, guarded by a 6-digit PIN). PLAN.md §6.
#pragma once
#include <stdint.h>

namespace portal {

enum class Mode : uint8_t { Off, SoftAp, StaWebSetup };

bool start(Mode m);
void stop();
Mode mode();
void loop();                 // call often from the Net task
uint32_t idleMs();           // since the last deliberate setup action (status polls excluded)
uint32_t ageMs();            // since start(): hard session expiry, independent of activity
bool staExpired();           // hard setup expiry, session expiry or PIN lockout
const char* pin();           // "" once exchanged for a client-bound session (STA)
void setStatus(const char* msg);

}  // namespace portal
