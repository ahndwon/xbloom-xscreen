#include "radio_arbiter.h"

#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

namespace radio {

namespace {
SemaphoreHandle_t s_mx = nullptr;
volatile Owner s_owner = Owner::Idle;
volatile bool s_tls = false;
volatile bool s_portal = false;
}  // namespace

void begin() { s_mx = xSemaphoreCreateMutex(); }

bool tryAcquire(Owner o) {
  xSemaphoreTake(s_mx, portMAX_DELAY);
  const bool ok = s_owner == Owner::Idle || s_owner == o;
  if (ok) s_owner = o;
  xSemaphoreGive(s_mx);
  return ok;
}

void release(Owner o) {
  xSemaphoreTake(s_mx, portMAX_DELAY);
  if (s_owner == o) s_owner = Owner::Idle;
  xSemaphoreGive(s_mx);
}

Owner owner() { return s_owner; }
void setTlsActive(bool on) { s_tls = on; }
bool tlsActive() { return s_tls; }
void setPortalUp(bool on) { s_portal = on; }
bool portalUp() { return s_portal; }

}  // namespace radio
