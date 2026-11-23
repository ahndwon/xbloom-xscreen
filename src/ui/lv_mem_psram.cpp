// LVGL heap in PSRAM (LV_MEM_CUSTOM, PLAN.md §3).
#include <esp_heap_caps.h>

#include "lv_mem_psram.h"

extern "C" {
void* xb_lv_malloc(size_t n) { return heap_caps_malloc(n ? n : 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT); }
void xb_lv_free(void* p) { heap_caps_free(p); }
void* xb_lv_realloc(void* p, size_t n) { return heap_caps_realloc(p, n ? n : 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT); }
}
