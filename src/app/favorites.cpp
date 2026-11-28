#include "favorites.h"

#include <Preferences.h>
#include <string.h>

namespace favs {

namespace {
Preferences s_p;
bool s_open = false;
uint32_t s_ids[kMax];
size_t s_n = 0;
uint32_t s_version = 1;

void save() {
  if (!s_open) return;
  if (!s_n) {  // nothing to keep: no blob at all
    if (s_p.isKey(kKey)) s_p.remove(kKey);
    return;
  }
  uint8_t b[2 + 4 * kMax];
  b[0] = kBlobVersion;
  b[1] = uint8_t(s_n);
  for (size_t i = 0; i < s_n; ++i)
    for (int k = 0; k < 4; ++k) b[2 + 4 * i + k] = uint8_t(s_ids[i] >> (8 * k));
  s_p.putBytes(kKey, b, 2 + 4 * s_n);
}

int find(uint32_t id) {
  for (size_t i = 0; i < s_n; ++i)
    if (s_ids[i] == id) return int(i);
  return -1;
}
}  // namespace

void begin(const char* ns) {
  s_open = s_p.begin(ns, false);
  s_n = 0;
  ++s_version;
  if (!s_open || !s_p.isKey(kKey)) return;
  uint8_t b[2 + 4 * kMax];
  const size_t len = s_p.getBytesLength(kKey);
  // an unknown version or a malformed length reads as "no favorites" and is left untouched in NVS
  // until the next change rewrites it
  if (len < 2 || len > sizeof b || s_p.getBytes(kKey, b, len) != len || b[0] != kBlobVersion) return;
  const size_t n = b[1];
  if (len != 2 + 4 * n || n > kMax) return;
  for (size_t i = 0; i < n; ++i) {
    uint32_t id = 0;
    for (int k = 0; k < 4; ++k) id |= uint32_t(b[2 + 4 * i + k]) << (8 * k);
    if (id && find(id) < 0) s_ids[s_n++] = id;
  }
}

bool has(uint32_t id) { return id && find(id) >= 0; }

bool set(uint32_t id, bool on) {
  if (!id) return false;
  const int i = find(id);
  if (on == (i >= 0)) return true;
  if (on) {
    if (s_n >= kMax) return false;
    memmove(s_ids + 1, s_ids, s_n * sizeof s_ids[0]);
    s_ids[0] = id;
    ++s_n;
  } else {
    memmove(s_ids + i, s_ids + i + 1, (s_n - size_t(i) - 1) * sizeof s_ids[0]);
    --s_n;
  }
  ++s_version;
  save();
  return true;
}

bool toggle(uint32_t id) {
  set(id, !has(id));
  return has(id);
}

size_t count() { return s_n; }
uint32_t at(size_t i) { return i < s_n ? s_ids[i] : 0; }
uint32_t version() { return s_version; }

size_t prune(bool (*exists)(uint32_t)) {
  size_t k = 0;
  for (size_t i = 0; i < s_n; ++i)
    if (exists(s_ids[i])) s_ids[k++] = s_ids[i];
  const size_t dropped = s_n - k;
  if (dropped) {
    s_n = k;
    ++s_version;
    save();
  }
  return dropped;
}

void clear() {
  s_n = 0;
  ++s_version;
  if (s_open && s_p.isKey(kKey)) s_p.remove(kKey);
}

}  // namespace favs
