// recipe_store.h — owner of all recipes (PLAN.md §3, §5.5). Net task writes on sync; UI and
// Machine read through a mutex-guarded copy-out API. Recipe is a fixed-size POD.
#pragma once
#include <stdint.h>

#include <vector>

#include "psram_alloc.h"
#include "xb_recipe.h"

namespace store {

using RecipeVec = std::vector<xb::Recipe, PsAlloc<xb::Recipe>>;

void begin(uint32_t member, const char* root = "");  // root: path prefix (tests use their own)          // mount LittleFS, load caches (account cache bound to member)
uint32_t version();                   // bumps on every change
size_t count(bool includeOriginal);
bool at(size_t index, bool includeOriginal, xb::Recipe& out);
bool byId(uint32_t id, xb::Recipe& out);
uint32_t lastSync();

constexpr size_t kMaxAccountRecipes = 2000;  // bound on a synced collection (PSRAM, ~0.5 MB)

// Replaces the account cache (only called after BOTH partitions completed). The new file is
// streamed to a temporary, read back and verified, then renamed over the old one; only after
// that is the in-memory collection swapped with items. claimCommit runs immediately before the
// rename and refuses it if cancellation won. false = the prior collection is kept.
bool replaceAccount(RecipeVec& items, uint32_t member, uint32_t syncedAt,
                    bool (*cancelled)(), bool (*claimCommit)());
// share import / manual JSON (kept across logout); false = not stored, collection unchanged.
bool addLocal(xb::Recipe r);
uint32_t nextLocalId();
void clearAccount();                  // logout: account recipes + /recipes.json
void clearAll(bool formatFs = true);   // forget everything: + local recipes, LittleFS format
bool fileExists(const char* name);    // "recipes.json" etc. under the store root (tests)
bool accountCacheExists();

}  // namespace store
