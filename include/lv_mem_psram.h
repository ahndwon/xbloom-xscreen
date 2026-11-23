// LVGL heap in PSRAM (LV_MEM_CUSTOM). Implemented in src/ui/lv_mem_psram.cpp.
#pragma once
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif
void* xb_lv_malloc(size_t n);
void xb_lv_free(void* p);
void* xb_lv_realloc(void* p, size_t n);
#ifdef __cplusplus
}
#endif
