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
uint32_t idleMs();           // since the last request
const char* pin();
void setStatus(const char* msg);

}  // namespace portal
