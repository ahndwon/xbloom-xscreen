#include "radio_arbiter.h"

#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

#include <atomic>

namespace radio {

namespace {
SemaphoreHandle_t s_mx = nullptr;
// Read across cores without the mutex: atomics, not volatile.
std::atomic<Owner> s_owner{Owner::Idle};
std::atomic<bool> s_tls{false};
std::atomic<bool> s_portal{false};
}  // namespace

void begin() { s_mx = xSemaphoreCreateMutex(); }

bool tryAcquire(Owner o) {
  xSemaphoreTake(s_mx, portMAX_DELAY);
  const bool ok = s_owner == Owner::Idle || s_owner == o;
  if (ok) s_owner = o;
  xSemaphoreGive(s_mx);
  return ok;
}

void noteMachineActivity() {
  xSemaphoreTake(s_mx, portMAX_DELAY);
  s_owner = Owner::Machine;
  xSemaphoreGive(s_mx);
}

void release(Owner o) {
  xSemaphoreTake(s_mx, portMAX_DELAY);
  if (s_owner == o) s_owner = Owner::Idle;
  xSemaphoreGive(s_mx);
}

Owner owner() { return s_owner; }
void setTlsActive(bool on) { s_tls = on; }
bool tlsActive() { return s_tls; }
void setPortalUp(bool on) {
  xSemaphoreTake(s_mx, portMAX_DELAY);
  s_portal = on;
  xSemaphoreGive(s_mx);
}
bool portalUp() { return s_portal; }

bool tryStartPortal() {
  xSemaphoreTake(s_mx, portMAX_DELAY);
  const bool ok = s_owner != Owner::Machine;
  if (ok) s_portal = true;
  xSemaphoreGive(s_mx);
  return ok;
}

bool tryAcquireForLoad() {
  xSemaphoreTake(s_mx, portMAX_DELAY);
  const bool ok = !s_portal && (s_owner == Owner::Idle || s_owner == Owner::Machine);
  if (ok) s_owner = Owner::Machine;
  xSemaphoreGive(s_mx);
  return ok;
}

}  // namespace radio
