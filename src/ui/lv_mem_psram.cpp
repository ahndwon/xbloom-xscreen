// LVGL heap (LV_MEM_CUSTOM, PLAN.md §3): objects, styles and texts live in PSRAM.
//
// Exception for speed: small buffers that LVGL allocates *while rendering* (mask/blend line
// buffers kept by lv_mem_buf_get, circle-mask caches, glyph scratch) go to internal RAM, within a
// fixed budget and only while plenty of internal RAM is free (TLS and Wi-Fi need it). These are
// touched for every pixel row of every redraw; in PSRAM they made a full-screen redraw ~50 ms.
#include <esp_heap_caps.h>
#include <soc/soc_memory_types.h>

#include <atomic>
#include <string.h>

#include "lv_mem_psram.h"

namespace {
constexpr size_t kMaxInternalBlock = 6 * 1024;   // larger (e.g. 24 KB opa layers) stay in PSRAM
constexpr size_t kInternalBudget = 20 * 1024;    // total internal bytes LVGL may hold
constexpr size_t kKeepInternalFree = 72 * 1024;  // never take internal RAM below this
std::atomic<bool> s_rendering{false};
size_t s_internalUsed = 0;  // LVGL runs in one task: no lock needed

bool isInternal(void* p) { return p && esp_ptr_internal(p); }

void* internalTry(size_t n) {
  if (!s_rendering || n > kMaxInternalBlock || s_internalUsed + n > kInternalBudget) return nullptr;
  if (heap_caps_get_free_size(MALLOC_CAP_INTERNAL) < kKeepInternalFree + n) return nullptr;
  void* p = heap_caps_malloc(n, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
  if (p) s_internalUsed += heap_caps_get_allocated_size(p);
  return p;
}

void releaseAccounting(void* p) {
  if (isInternal(p)) {
    const size_t sz = heap_caps_get_allocated_size(p);
    s_internalUsed = sz > s_internalUsed ? 0 : s_internalUsed - sz;
  }
}
}  // namespace

extern "C" {
void xb_lv_render_begin(void) { s_rendering = true; }
void xb_lv_render_end(void) { s_rendering = false; }
size_t xb_lv_internal_used(void) { return s_internalUsed; }

void* xb_lv_malloc(size_t n) {
  if (!n) n = 1;
  if (void* p = internalTry(n)) return p;
  return heap_caps_malloc(n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
}

void xb_lv_free(void* p) {
  releaseAccounting(p);
  heap_caps_free(p);
}

void* xb_lv_realloc(void* p, size_t n) {
  if (!n) n = 1;
  if (!p) return xb_lv_malloc(n);
  const size_t old = heap_caps_get_allocated_size(p);
  if (n <= old) return p;  // shrinking or same: keep the block where it is
  void* q = internalTry(n);
  if (!q) q = heap_caps_malloc(n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (!q) return nullptr;  // like realloc: the old block stays valid
  memcpy(q, p, old < n ? old : n);
  xb_lv_free(p);
  return q;
}
}
