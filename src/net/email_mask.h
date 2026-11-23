// email_mask.h — the account email as shown on the screen and the setup page: "ab***@example.com".
// Header-only (native-tested). UTF-8 aware: never splits a multi-byte character, and never shows
// more than two characters of the local part. Surrounding whitespace is ignored.
#pragma once
#include <stddef.h>
#include <string.h>

namespace emailmask {

inline size_t utf8Len(const char* s) {  // byte length of the code point starting at s (>= 1)
  const unsigned char c = (unsigned char)s[0];
  size_t n = c < 0x80 ? 1 : (c >> 5) == 0x6 ? 2 : (c >> 4) == 0xE ? 3 : (c >> 3) == 0x1E ? 4 : 1;
  for (size_t i = 1; i < n; ++i)
    if (((unsigned char)s[i] & 0xC0) != 0x80) return i;  // truncated sequence: stop at the break
  return n;
}

// Appends [s, s+n) to out at *o, but only whole code points that fit (out keeps a NUL).
inline void appendUtf8(char* out, size_t cap, size_t* o, const char* s, size_t n) {
  size_t i = 0;
  while (i < n) {
    const size_t k = utf8Len(s + i);
    if (i + k > n || *o + k + 1 > cap) break;
    memcpy(out + *o, s + i, k);
    *o += k;
    i += k;
  }
  out[*o] = 0;
}

inline void mask(const char* e, char* out, size_t cap) {
  if (!cap) return;
  out[0] = 0;
  if (!e) return;
  while (*e == ' ' || *e == '\t' || *e == '\r' || *e == '\n') ++e;
  size_t len = strlen(e);
  while (len && (e[len - 1] == ' ' || e[len - 1] == '\t' || e[len - 1] == '\r' || e[len - 1] == '\n')) --len;
  if (!len) return;
  const char* at = (const char*)memchr(e, '@', len);
  const size_t local = at ? size_t(at - e) : len;
  size_t o = 0;
  if (local) {
    size_t chars = 0;
    for (size_t i = 0; i < local; i += utf8Len(e + i)) ++chars;
    const size_t keep = chars > 2 ? 2 : 1;  // "ab***", or "a***" for one- and two-character names
    size_t bytes = 0;
    for (size_t k = 0; k < keep && bytes < local; ++k) bytes += utf8Len(e + bytes);
    if (bytes > local) bytes = local;
    appendUtf8(out, cap, &o, e, bytes);
  }
  appendUtf8(out, cap, &o, "***", 3);
  if (at) appendUtf8(out, cap, &o, at, len - local);  // "@domain", cut on a character boundary
}

}  // namespace emailmask
