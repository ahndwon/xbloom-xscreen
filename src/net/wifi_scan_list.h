// wifi_scan_list.h — bounded, deduplicated, RSSI-sorted list of nearby networks (pure logic, unit
// tested natively). One row per SSID (strongest BSS wins); hidden/empty SSIDs, SSIDs with control
// bytes (they could not round-trip through the "ssid\npassword" upload) and our own AP are skipped.
#pragma once
#include <stddef.h>
#include <stdint.h>
#include <string.h>

namespace wscan {

constexpr size_t kMaxNets = 20;

struct Net {
  char ssid[33];
  int8_t rssi;
  bool secured;
  uint8_t channel;  // primary channel of the strongest BSS
};

struct List {
  Net v[kMaxNets];
  uint8_t n = 0;

  void clear() {
    memset(v, 0, sizeof v);
    n = 0;
  }

  // raw: up to 32 bytes, NUL-terminated or not. Returns true if the list changed.
  bool add(const uint8_t* raw, size_t cap, int rssi, bool secured, const char* ownSsid, uint8_t channel = 0) {
    size_t len = 0;
    while (len < cap && len < 32 && raw[len]) ++len;
    if (len == 0) return false;
    for (size_t i = 0; i < len; ++i)
      if (raw[i] < 0x20 || raw[i] == 0x7f) return false;
    char s[33];
    memcpy(s, raw, len);
    s[len] = 0;
    if (ownSsid && ownSsid[0] && strcmp(s, ownSsid) == 0) return false;
    if (rssi < -127) rssi = -127;
    if (rssi > 0) rssi = 0;
    // existing row: keep the strongest
    for (uint8_t i = 0; i < n; ++i) {
      if (strcmp(v[i].ssid, s) != 0) continue;
      if (rssi <= v[i].rssi) return false;
      v[i].rssi = int8_t(rssi);
      v[i].secured = secured;
      v[i].channel = channel;
      bubbleUp(i);
      return true;
    }
    uint8_t at;
    if (n < kMaxNets) {
      at = n++;
    } else {
      if (rssi <= v[n - 1].rssi) return false;  // full: weakest goes
      at = uint8_t(n - 1);
    }
    memcpy(v[at].ssid, s, len + 1);
    v[at].rssi = int8_t(rssi);
    v[at].secured = secured;
    v[at].channel = channel;
    bubbleUp(at);
    return true;
  }

  // 0 if not listed.
  uint8_t channelOf(const char* ssid) const {
    for (uint8_t i = 0; i < n; ++i)
      if (strcmp(v[i].ssid, ssid) == 0) return v[i].channel;
    return 0;
  }

 private:
  void bubbleUp(uint8_t i) {
    while (i > 0 && v[i].rssi > v[i - 1].rssi) {
      Net t = v[i];
      v[i] = v[i - 1];
      v[i - 1] = t;
      --i;
    }
  }
};

// 0..4 signal bars from RSSI (dBm).
inline int bars(int rssi) {
  if (rssi >= -55) return 4;
  if (rssi >= -67) return 3;
  if (rssi >= -77) return 2;
  if (rssi >= -87) return 1;
  return 0;
}

}  // namespace wscan
