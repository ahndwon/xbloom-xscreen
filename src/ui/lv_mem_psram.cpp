// LVGL heap (LV_MEM_CUSTOM, PLAN.md §3). Policy in lv_mem_split.h (native-tested); this file only
// binds it to ESP-IDF's heap_caps_* functions. LVGL calls these from the UI task only.
#include <esp_heap_caps.h>
#include <soc/soc_memory_types.h>

#include "lv_mem_psram.h"
#include "lv_mem_split.h"

namespace {
constexpr uint32_t kInt = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;
constexpr uint32_t kExt = MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT;

const lvmem::Ops kOps = {
    [](size_t n) { return heap_caps_malloc(n, kInt); },
    [](size_t n) { return heap_caps_malloc(n, kExt); },
    [](void* p, size_t n) { return heap_caps_realloc(p, n, kInt); },
    [](void* p, size_t n) { return heap_caps_realloc(p, n, kExt); },
    [](void* p) { heap_caps_free(p); },
    [](const void* p) { return p != nullptr && esp_ptr_internal(p); },
    [](void* p) { return heap_caps_get_allocated_size(p); },
    []() { return heap_caps_get_free_size(MALLOC_CAP_INTERNAL); },
};

lvmem::Split& split() {
  static lvmem::Split s(kOps);  // constructed on first use (lv_init), not during static init
  return s;
}
}  // namespace

extern "C" {
void xb_lv_render_begin(void) { split().setRendering(true); }
void xb_lv_render_end(void) { split().setRendering(false); }
size_t xb_lv_internal_used(void) { return split().internalUsed(); }
void* xb_lv_malloc(size_t n) { return split().alloc(n); }
void xb_lv_free(void* p) { split().release(p); }
void* xb_lv_realloc(void* p, size_t n) { return split().resize(p, n); }
}
