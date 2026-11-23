// wifi_scan.h — asynchronous Wi-Fi scan owned by the Net task (WiFi.scanNetworks(true)), so the
// portal's web server / DNS loop keeps running while the radio scans. Results are cached ~15 s and
// copied out under a lock (the UI task reads them for the on-device network picker).
#pragma once
#include <stdint.h>

#include "wifi_scan_list.h"

namespace wscan {

enum class State : uint8_t { Idle, Scanning, Done, Failed };

constexpr uint32_t kCacheMs = 15000;

// Net task only. Starts a scan unless one is running or the cache is fresh (force: ignore cache).
// Returns the state after the call.
State request(bool force);
// Net task only: call every loop iteration; finishes a running scan.
void poll();
// Net task only: drop a running scan / results (portal stop, Wi-Fi off).
void reset();

// Any task: copy of the latest results. ageMs is time since the results were taken.
State snapshot(List& out, uint32_t& ageMs, uint32_t& version);

}  // namespace wscan
