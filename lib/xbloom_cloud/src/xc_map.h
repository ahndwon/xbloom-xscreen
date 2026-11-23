// xc_map.h — recipeVo -> Recipe mapping, list/detail envelopes, partition walk, the manual
// recipe schema and the recipe cache codec (PLAN.md §5.3–§5.5).
//
// Mapping is implemented from the documented field semantics (xbloom-ble cloud.py
// recipe_from_cloud, MIT, plus the behaviour documented in XBRW docs — not its source).
#pragma once
#include <ArduinoJson.h>

#include <cstdint>
#include <string>
#include <vector>

#include "xb_recipe.h"
#include "xc_forms.h"

namespace xc {

constexpr uint32_t kCoffeeAccents[8] = {0x9FC3F0, 0xF0B98E, 0xF0A0AB, 0xB4D6A8,
                                        0x97D8C4, 0xBDB2E8, 0xA6D6E8, 0xE7A9C9};
int snapAccent(const char* hex);  // nearest palette accent index, -1 if unparseable

struct MapIssues {
  bool unreadable = false;  // not an object / no name: counted, not listed
};

// Bare recipeVo object (list rows are bare; detail is unwrapped by parseDetail).
// `defaultModel` applies when the row carries no adaptedModel (the partition it came from).
bool mapRecipeVo(JsonVariantConst vo, xb::Recipe& out, MapIssues& issues, int defaultModel = 1,
                 const xb::ValidateOptions& opt = xb::ValidateOptions());

// Filters that keep only the fields we map (rows carry large podsVo objects).
void makeListFilter(JsonDocument& filter);
void makeDetailFilter(JsonDocument& filter);

// One list page. rows==-1 means the "list" key was missing.
struct PageResult {
  Envelope env;
  int rows = 0;
  int mapped = 0;
  int unreadable = 0;
};
using RecipeSink = void (*)(void* ctx, const xb::Recipe& r);
PageResult parseListPage(int httpStatus, bool jsonOk, JsonVariantConst root, int adaptedModel,
                         RecipeSink sink, void* ctx, const xb::ValidateOptions& opt = xb::ValidateOptions(),
                         bool (*cancelled)() = nullptr);

// Public detail envelope {result, recipeVo:{...}, shareMemberName, ...}.
Envelope parseDetail(int httpStatus, bool jsonOk, JsonVariantConst root, xb::Recipe& out,
                     const xb::ValidateOptions& opt = xb::ValidateOptions());

// Paging rules for one adaptedModel partition.
class PartitionWalk {
 public:
  explicit PartitionWalk(int adaptedModel) : model_(adaptedModel) {}
  enum class Next : uint8_t { Fetch, Done, Error };
  int model() const { return model_; }
  int page() const { return page_; }
  int collected() const { return collected_; }
  CloudErr error() const { return err_; }
  // Feed the outcome of fetching page(); tells whether to fetch the next page.
  Next onPage(const PageResult& r);

 private:
  int model_;
  int page_ = 1;
  int collected_ = 0;
  CloudErr err_ = CloudErr::None;
  bool finished_ = false;
};

// Both-partition sync walk (PLAN.md §5.3): models 1 then 2, page by page. ok only if both
// partitions completed; the caller commits the collection only then.
using PageFetch = PageResult (*)(void* ctx, int adaptedModel, int page);
struct SyncOutcome {
  bool ok = false;
  CloudErr err = CloudErr::None;
  int failedModel = 0;
  int unreadable = 0;
};
SyncOutcome walkPartitions(PageFetch fetch, void* ctx);

// Manual recipe schema (portal upload, built-in samples, tools/yaml2recipe.py):
// {"name":"…","dose_g":16,"grind":62 (0 = grinder off),"rpm":100,"cup":"omni|xpod|other",
//  "pours":[{"ml":45,"temp_c":93,"pattern":"spiral|ring|center","agitate":"none|before|after|both",
//            "pause_s":40,"flow":3.0}]}
bool parseManualRecipe(JsonVariantConst v, uint32_t id, xb::Source src, xb::Recipe& out,
                       const xb::ValidateOptions& opt = xb::ValidateOptions());

// Cache: {v, member, synced_at, items:[…], complete} in our own compact schema.
// Streaming encoder: one record at a time through `write`; false on any write or encode failure
// (a per-record overflow is reported, never serialised as partial JSON).
using CacheWriteFn = bool (*)(void* ctx, const char* data, size_t n);
bool encodeCacheStream(uint32_t member, uint32_t syncedAt, const xb::Recipe* items, size_t n, CacheWriteFn write,
                       void* ctx);
bool encodeCache(uint32_t member, uint32_t syncedAt, const std::vector<xb::Recipe>& items, std::string& out);
std::string encodeCache(uint32_t member, uint32_t syncedAt, const std::vector<xb::Recipe>& items);  // "" on failure
// Returns false (and leaves `items` empty) if the cache is unreadable, incomplete or bound to
// another member — the caller then deletes it. Malformed records are rejected whole (counted).
bool decodeCache(const char* json, size_t n, uint32_t expectMember, std::vector<xb::Recipe>& items,
                 uint32_t* syncedAt = nullptr, const xb::ValidateOptions& opt = xb::ValidateOptions(),
                 size_t* rejected = nullptr);

// Keeps the first recipe of each id, drops later duplicates; returns how many were dropped.
size_t dedupeIds(std::vector<xb::Recipe>& items);

}  // namespace xc
