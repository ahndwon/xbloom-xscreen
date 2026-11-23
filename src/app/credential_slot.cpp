#include "credential_slot.h"

#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <mbedtls/platform_util.h>
#include <string.h>

namespace creds {

namespace {
struct Slot {
  char email[kEmailMax + 1];
  char password[kPassMax + 1];
  bool full;
};
Slot s_slot = {};
SemaphoreHandle_t s_mx = nullptr;
SemaphoreHandle_t mx() {
  if (!s_mx) s_mx = xSemaphoreCreateMutex();
  return s_mx;
}
}  // namespace

void zero(void* p, size_t n) { mbedtls_platform_zeroize(p, n); }

bool put(const char* email, const char* password) {
  xSemaphoreTake(mx(), portMAX_DELAY);
  zero(&s_slot, sizeof s_slot);
  bool ok = email && password && strlen(email) <= kEmailMax && strlen(password) <= kPassMax;
  if (ok) {
    strcpy(s_slot.email, email);
    strcpy(s_slot.password, password);
    s_slot.full = true;
  }
  xSemaphoreGive(mx());
  return ok;
}

bool take(char* email, size_t emailCap, char* password, size_t passCap) {
  xSemaphoreTake(mx(), portMAX_DELAY);
  bool ok = s_slot.full && strlen(s_slot.email) < emailCap && strlen(s_slot.password) < passCap;
  if (ok) {
    strcpy(email, s_slot.email);
    strcpy(password, s_slot.password);
  }
  zero(&s_slot, sizeof s_slot);
  xSemaphoreGive(mx());
  return ok;
}

void wipe() {
  xSemaphoreTake(mx(), portMAX_DELAY);
  zero(&s_slot, sizeof s_slot);
  xSemaphoreGive(mx());
}

bool empty() {
  xSemaphoreTake(mx(), portMAX_DELAY);
  const bool e = !s_slot.full;
  xSemaphoreGive(mx());
  return e;
}

}  // namespace creds
