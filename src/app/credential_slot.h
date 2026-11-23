// credential_slot.h — the single owner of the xBloom password while it is in RAM (PLAN.md §6).
// The portal handler and the keyboard screen write into it; the Login queue message carries no data;
// the Net task consumes it and wipes it on success, failure and every early return.
#pragma once
#include <stddef.h>

namespace creds {

constexpr size_t kEmailMax = 95;
constexpr size_t kPassMax = 127;

bool put(const char* email, const char* password);  // false if too long (slot left empty)
// Copies the email/password into caller-owned buffers and wipes the slot.
bool take(char* email, size_t emailCap, char* password, size_t passCap);
void wipe();
bool empty();

void zero(void* p, size_t n);  // mbedtls_platform_zeroize

}  // namespace creds
