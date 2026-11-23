// psram_alloc.h — PSRAM-backed allocators for std containers and ArduinoJson documents (PLAN.md §3:
// JSON docs, HTTP bodies and the recipe cache live in PSRAM; internal RAM is kept for radios/TLS).
#pragma once
#include <ArduinoJson.h>
#include <esp_heap_caps.h>

#include <cstddef>
#include <new>

template <class T>
struct PsAlloc {
  using value_type = T;
  PsAlloc() = default;
  template <class U>
  PsAlloc(const PsAlloc<U>&) {}
  T* allocate(size_t n) {
    void* p = heap_caps_malloc(n * sizeof(T), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!p) throw std::bad_alloc();
    return static_cast<T*>(p);
  }
  void deallocate(T* p, size_t) { heap_caps_free(p); }
  template <class U>
  bool operator==(const PsAlloc<U>&) const { return true; }
  template <class U>
  bool operator!=(const PsAlloc<U>&) const { return false; }
};

struct SpiRamJsonAllocator : ArduinoJson::Allocator {
  void* allocate(size_t n) override { return heap_caps_malloc(n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT); }
  void deallocate(void* p) override { heap_caps_free(p); }
  void* reallocate(void* p, size_t n) override { return heap_caps_realloc(p, n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT); }
  static SpiRamJsonAllocator* instance() {
    static SpiRamJsonAllocator a;
    return &a;
  }
};
