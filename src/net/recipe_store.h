// recipe_store.h — owner of all recipes (PLAN.md §3, §5.5). Net task writes on sync; UI and
// Machine read through a mutex-guarded copy-out API. Recipe is a fixed-size POD.
#pragma once
#include <stdint.h>

#include <vector>

#include "psram_alloc.h"
#include "xb_recipe.h"

namespace store {

using RecipeVec = std::vector<xb::Recipe, PsAlloc<xb::Recipe>>;

void begin(uint32_t member);          // mount LittleFS, load caches (account cache bound to member)
uint32_t version();                   // bumps on every change
size_t count(bool includeOriginal);
bool at(size_t index, bool includeOriginal, xb::Recipe& out);
bool byId(uint32_t id, xb::Recipe& out);
uint32_t lastSync();

// Replaces the account cache atomically (only called after BOTH partitions completed).
bool replaceAccount(const RecipeVec& items, uint32_t member, uint32_t syncedAt);
bool addLocal(xb::Recipe r);          // share import / manual JSON (kept across logout)
uint32_t nextLocalId();
void clearAccount();                  // logout: account recipes + /recipes.json
void clearAll();                      // forget everything: + local recipes, LittleFS format
bool accountCacheExists();

}  // namespace store
