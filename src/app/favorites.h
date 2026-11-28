// favorites.h — recipe favorites (XS-8), keyed by the stable recipe id (cloud id, e.g. 448026, or a
// local / sample id). Persisted in their OWN NVS namespace "xbfav" (key "ids": a versioned blob),
// so nothing here can touch the settings / Wi-Fi / session keys in "xb". Owned by the UI task:
// toggled from the detail screen and the favorites list, pruned after a completed recipe sync.
// Favorites whose recipe is not in the store (logged out, not synced yet) are kept but hidden.
#pragma once
#include <stddef.h>
#include <stdint.h>

namespace favs {

constexpr size_t kMax = 100;            // ids kept (blob: 2 + 4 * 100 bytes, well under NVS limits)
constexpr const char* kNs = "xbfav";    // NVS namespace (device); tests pass their own
constexpr const char* kKey = "ids";     // [version 1][count][id u32 LE]...
constexpr uint8_t kBlobVersion = 1;

void begin(const char* ns = kNs);       // loads the list (a missing / unreadable blob = no favorites)
bool has(uint32_t id);
// Adds (newest first) / removes and persists; false only when adding to a full list. A call that
// changes nothing writes nothing.
bool set(uint32_t id, bool on);
bool toggle(uint32_t id);               // returns the new state
size_t count();
uint32_t at(size_t i);                  // newest first
uint32_t version();                     // bumps on every change (screens refresh on it)
// After a sync: drop every id for which exists(id) is false; one write when anything changed.
// Returns how many were dropped.
size_t prune(bool (*exists)(uint32_t id));
void clear();                           // forget everything: removes the key (namespace kept)

}  // namespace favs
