// ota_secret.h — the wireless-update code (XS-10): 8 symbols from a 32-symbol alphabet without
// 0 / 1 / I / O (40 bits), made from the hardware RNG on first use and kept in its OWN NVS
// namespace "xbota" (key "code"); nothing else in NVS is touched. Shown on the device's update
// screen as "ABCD-EFGH"; the Mac script takes it (env var or prompt, never stored in the repo).
// ArduinoOTA authenticates by challenge-response over MD5(code): the code never crosses the air.
#pragma once
#include <stddef.h>
#include <stdint.h>

namespace otasecret {

constexpr int kLen = 8;
constexpr const char* kNs = "xbota";
constexpr const char* kKey = "code";
constexpr const char kAlphabet[] = "23456789ABCDEFGHJKLMNPQRSTUVWXYZ";  // 32 symbols
static_assert(sizeof(kAlphabet) == 33, "32 symbols: 5 bits each, no modulo bias");

using Rng = uint32_t (*)();
void make(Rng rnd, char out[kLen + 1]);          // kLen symbols, 5 random bits each
bool valid(const char* code);                    // exactly kLen alphabet symbols
// User input -> canonical code: uppercase, '-' / ' ' dropped; false if it is not a valid code.
bool normalize(const char* in, char out[kLen + 1]);
void format(const char* code, char out[kLen + 2]);  // "ABCD-EFGH"

void begin(const char* ns = kNs);
const char* get(Rng rnd);         // the stored code; made + stored once when missing / invalid
const char* regenerate(Rng rnd);  // a new code, stored (the old one stops working)

}  // namespace otasecret
