// lv_mem_split.h — allocation policy behind LVGL's custom heap (LV_MEM_CUSTOM), host-testable.
//
// Objects, styles and texts live in PSRAM. Small blocks that LVGL allocates *while rendering*
// (lv_mem_buf_get scratch lines, circle-mask caches) may go to internal RAM, within a budget.
//
// Every resize is done by the platform realloc of the heap that owns the block (heap_caps_realloc
// on the device), which knows the block's real requested size. There is NO in-place shortcut based
// on heap_caps_get_allocated_size(): that returns the rounded block size, larger than what was
// requested, and growing "in place" up to it overwrote the heap-poisoning tail canary
// (CORRUPT HEAP: Bad tail ... during lv_theme_default_init, 796596e).
#pragma once
#include <stddef.h>

namespace lvmem {

struct Ops {
  void* (*mallocInt)(size_t);
  void* (*mallocExt)(size_t);
  void* (*reallocInt)(void*, size_t);  // keeps or moves the block within internal RAM; NULL on failure
  void* (*reallocExt)(void*, size_t);  // result in PSRAM (moves an internal block there itself)
  void (*free)(void*);
  bool (*isInternal)(const void*);
  size_t (*blockSize)(void*);          // accounting only, never used to decide how much to write
  size_t (*internalFree)();
};

struct Limits {
  size_t maxBlock = 6 * 1024;       // larger requests stay in PSRAM
  size_t budget = 20 * 1024;        // internal bytes LVGL may hold in total
  size_t keepFree = 72 * 1024;      // never take internal RAM below this
};

class Split {
 public:
  Split(const Ops& o, const Limits& l = Limits()) : o_(o), l_(l) {}

  void setRendering(bool on) { rendering_ = on; }
  size_t internalUsed() const { return used_; }

  void* alloc(size_t n) {
    if (!n) n = 1;
    if (internalAllowed(n, 0)) {
      if (void* p = o_.mallocInt(n)) { account(p, +1); return p; }
    }
    return o_.mallocExt(n);
  }

  void release(void* p) {
    if (!p) return;
    account(p, -1);
    o_.free(p);
  }

  void* resize(void* p, size_t n) {
    if (!n) n = 1;
    if (!p) return alloc(n);
    if (!o_.isInternal(p)) return o_.reallocExt(p, n);  // PSRAM blocks stay in PSRAM
    const size_t had = o_.blockSize(p);
    if (internalAllowed(n, had)) {
      account(p, -1);
      if (void* q = o_.reallocInt(p, n)) { account(q, +1); return q; }
      account(p, +1);  // failed: p is unchanged and still ours
    }
    account(p, -1);
    void* q = o_.reallocExt(p, n);  // the platform moves it (copy + free) if it can
    if (!q) account(p, +1);         // like realloc: on failure the old block stays valid
    return q;
  }

 private:
  bool internalAllowed(size_t n, size_t releasing) const {
    if (!rendering_ || n > l_.maxBlock) return false;
    const size_t base = used_ > releasing ? used_ - releasing : 0;
    if (base + n > l_.budget) return false;
    return o_.internalFree() >= l_.keepFree + n;
  }
  void account(void* p, int sign) {
    if (!p || !o_.isInternal(p)) return;
    const size_t s = o_.blockSize(p);
    if (sign > 0) used_ += s;
    else used_ = s > used_ ? 0 : used_ - s;
  }

  Ops o_;
  Limits l_;
  bool rendering_ = false;
  size_t used_ = 0;
};

}  // namespace lvmem
