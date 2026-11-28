#include "ota_secret.h"

#include <Preferences.h>
#include <string.h>

namespace otasecret {

namespace {
Preferences s_p;
bool s_open = false;
char s_code[kLen + 1] = "";
}  // namespace

void make(Rng rnd, char out[kLen + 1]) {
  for (int i = 0; i < kLen; ++i) out[i] = kAlphabet[rnd() >> 27];  // the top 5 bits
  out[kLen] = 0;
}

bool valid(const char* c) {
  if (!c || strlen(c) != size_t(kLen)) return false;
  for (int i = 0; i < kLen; ++i)
    if (!strchr(kAlphabet, c[i]) || !c[i]) return false;
  return true;
}

bool normalize(const char* in, char out[kLen + 1]) {
  int n = 0;
  for (const char* p = in ? in : ""; *p; ++p) {
    if (*p == '-' || *p == ' ') continue;
    char ch = *p >= 'a' && *p <= 'z' ? char(*p - 'a' + 'A') : *p;
    if (n >= kLen) return false;
    out[n++] = ch;
  }
  out[n] = 0;
  return valid(out);
}

void format(const char* code, char out[kLen + 2]) {
  memcpy(out, code, 4);
  out[4] = '-';
  memcpy(out + 5, code + 4, kLen - 4);
  out[kLen + 1] = 0;
}

void begin(const char* ns) {
  s_open = s_p.begin(ns, false);
  s_code[0] = 0;
}

const char* get(Rng rnd) {
  if (valid(s_code)) return s_code;
  if (s_open && s_p.isKey(kKey)) {
    char b[kLen + 2] = "";
    s_p.getString(kKey, b, sizeof b);
    if (valid(b)) {
      memcpy(s_code, b, sizeof s_code);
      return s_code;
    }
  }
  return regenerate(rnd);
}

const char* regenerate(Rng rnd) {
  char c[kLen + 1];
  do make(rnd, c);
  while (!strcmp(c, s_code));  // a regenerate always changes the code
  memcpy(s_code, c, sizeof s_code);
  if (s_open) s_p.putString(kKey, s_code);
  return s_code;
}

}  // namespace otasecret
