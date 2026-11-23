// wifi_scan.h — Wi-Fi scan owned by the Net task, results cached and copied out under a lock.
// A scan takes the radio off-channel, which drops a phone associated with our SoftAP (seen on an
// iPhone), so: the portal scans ONCE before the SoftAP starts (scanBeforeAp) and /api/scan serves that
// cache; request() refuses while any station is associated with the SoftAP. The on-device picker
// (no portal) uses the asynchronous request()/poll() pair.
#pragma once
#include <stdint.h>

#include "wifi_scan_list.h"

namespace wscan {

enum class State : uint8_t { Idle, Scanning, Done, Failed };

constexpr uint32_t kCacheMs = 15000;

// Net task only. Starts an async scan unless one is running, the cache is fresh (force ignores the
// cache) or a station is on the SoftAP (*refused = true; the cache is kept).
State request(bool force, bool* refused = nullptr);
// Net task only: synchronous scan in STA mode, before the SoftAP is brought up (~2 s).
State scanBeforeAp();
// Net task only: call every loop iteration; finishes a running scan.
void poll();
// Net task only: drop a running scan / results (portal stop).
void reset();
// Channel of `ssid` in the cache, or 0.
uint8_t channelOf(const char* ssid);
// Channel of the strongest cached network, or 0.
uint8_t strongestChannel();

// Any task: copy of the latest results. ageMs is time since the results were taken.
State snapshot(List& out, uint32_t& ageMs, uint32_t& version);

}  // namespace wscan
