// lvmem::Split against a fake two-heap allocator that behaves like ESP-IDF with heap poisoning:
// blockSize() reports the rounded block size (larger than requested) and a canary sits right after
// the requested bytes. Writing up to blockSize() instead of the requested size (the 796596e boot
// crash) trips the canary check.
#include <unity.h>

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include <map>

#include "../../src/ui/lv_mem_split.h"

namespace {
constexpr uint32_t kCanary = 0xBAAD5678;
struct Block {
  size_t req;
  bool internal;
};
std::map<uint8_t*, Block> g_blocks;
size_t g_intFree = 200 * 1024;

size_t rounded(size_t n) { return (n + 15) & ~size_t(15); }

void* fakeMalloc(size_t n, bool internal) {
  if (internal && g_intFree < rounded(n)) return nullptr;
  uint8_t* p = static_cast<uint8_t*>(malloc(rounded(n) + 4));
  memset(p, 0xEE, rounded(n));
  memcpy(p + n, &kCanary, 4);
  g_blocks[p] = {n, internal};
  if (internal) g_intFree -= rounded(n);
  return p;
}
void fakeFree(void* v) {
  if (!v) return;
  auto it = g_blocks.find(static_cast<uint8_t*>(v));
  TEST_ASSERT_TRUE_MESSAGE(it != g_blocks.end(), "free of a pointer we never returned");
  uint32_t c;
  memcpy(&c, it->first + it->second.req, 4);
  TEST_ASSERT_EQUAL_HEX32_MESSAGE(kCanary, c, "tail canary overwritten");
  if (it->second.internal) g_intFree += rounded(it->second.req);
  free(it->first);
  g_blocks.erase(it);
}
void* fakeRealloc(void* p, size_t n, bool internal) {
  void* q = fakeMalloc(n, internal);
  if (!q) return nullptr;
  const size_t old = g_blocks[static_cast<uint8_t*>(p)].req;
  memcpy(q, p, old < n ? old : n);
  fakeFree(p);
  return q;
}
const lvmem::Ops kOps = {
    [](size_t n) { return fakeMalloc(n, true); },
    [](size_t n) { return fakeMalloc(n, false); },
    [](void* p, size_t n) { return fakeRealloc(p, n, true); },
    [](void* p, size_t n) { return fakeRealloc(p, n, false); },
    fakeFree,
    [](const void* p) {
      auto it = g_blocks.find(const_cast<uint8_t*>(static_cast<const uint8_t*>(p)));
      return it != g_blocks.end() && it->second.internal;
    },
    [](void* p) { return rounded(g_blocks[static_cast<uint8_t*>(p)].req); },
    []() { return g_intFree; },
};

void checkAll() {
  for (auto& b : g_blocks) {
    uint32_t c;
    memcpy(&c, b.first + b.second.req, 4);
    TEST_ASSERT_EQUAL_HEX32_MESSAGE(kCanary, c, "tail canary overwritten");
  }
}
}  // namespace

void setUp() {}
void tearDown() {}

// The exact boot pattern: lv_style_set_prop grows a values array by a few bytes at a time.
static void test_small_growth_never_writes_past_request() {
  lvmem::Split s(kOps);
  void* p = s.alloc(6);
  for (size_t n = 6; n <= 90; n += 6) {
    p = s.resize(p, n);
    TEST_ASSERT_NOT_NULL(p);
    memset(p, 0x10, n);  // LVGL fills the whole new size
    checkAll();
  }
  s.release(p);
  TEST_ASSERT_EQUAL(0, (int)g_blocks.size());
}

static void test_content_preserved_across_heaps() {
  lvmem::Split s(kOps);
  s.setRendering(true);
  uint8_t* p = static_cast<uint8_t*>(s.alloc(100));  // internal
  TEST_ASSERT_TRUE(kOps.isInternal(p));
  for (int i = 0; i < 100; ++i) p[i] = uint8_t(i);
  s.setRendering(false);
  p = static_cast<uint8_t*>(s.resize(p, 300));  // not rendering: moves to PSRAM
  TEST_ASSERT_FALSE(kOps.isInternal(p));
  for (int i = 0; i < 100; ++i) TEST_ASSERT_EQUAL_UINT8(i, p[i]);
  TEST_ASSERT_EQUAL(0, (int)s.internalUsed());
  s.release(p);
  checkAll();
}

static void test_budget_and_reserve() {
  lvmem::Limits l;
  l.budget = 4096;
  lvmem::Split s(kOps, l);
  s.setRendering(true);
  void* a = s.alloc(3000);
  void* b = s.alloc(3000);  // over budget -> PSRAM
  TEST_ASSERT_TRUE(kOps.isInternal(a));
  TEST_ASSERT_FALSE(kOps.isInternal(b));
  void* big = s.alloc(10000);  // over maxBlock -> PSRAM
  TEST_ASSERT_FALSE(kOps.isInternal(big));
  TEST_ASSERT_TRUE(s.internalUsed() <= l.budget);
  const size_t save = g_intFree;
  g_intFree = 60 * 1024;  // below the reserve
  s.release(a);
  void* c = s.alloc(100);
  TEST_ASSERT_FALSE(kOps.isInternal(c));
  g_intFree = save + rounded(3000);
  s.release(b);
  s.release(big);
  s.release(c);
  TEST_ASSERT_EQUAL(0, (int)s.internalUsed());
  TEST_ASSERT_EQUAL(0, (int)g_blocks.size());
}

static void test_random_mix() {
  lvmem::Split s(kOps);
  srand(1234);
  struct Live { uint8_t* p; size_t n; uint8_t tag; } live[64] = {};
  for (int step = 0; step < 20000; ++step) {
    s.setRendering((step / 50) % 2 == 0);
    Live& L = live[rand() % 64];
    const int op = rand() % 3;
    if (!L.p || op == 0) {
      if (L.p) s.release(L.p);
      L.n = 1 + size_t(rand() % 9000);
      L.p = static_cast<uint8_t*>(s.alloc(L.n));
      L.tag = uint8_t(rand());
      memset(L.p, L.tag, L.n);
    } else if (op == 1) {
      const size_t n = 1 + size_t(rand() % 9000);
      L.p = static_cast<uint8_t*>(s.resize(L.p, n));
      for (size_t i = 0; i < (n < L.n ? n : L.n); ++i) TEST_ASSERT_EQUAL_UINT8(L.tag, L.p[i]);
      L.n = n;
      memset(L.p, L.tag, L.n);
    } else {
      s.release(L.p);
      L.p = nullptr;
    }
    TEST_ASSERT_TRUE(s.internalUsed() <= lvmem::Limits().budget);
  }
  checkAll();
  for (auto& L : live) s.release(L.p);
  TEST_ASSERT_EQUAL(0, (int)s.internalUsed());
  TEST_ASSERT_EQUAL(0, (int)g_blocks.size());
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_small_growth_never_writes_past_request);
  RUN_TEST(test_content_preserved_across_heaps);
  RUN_TEST(test_budget_and_reserve);
  RUN_TEST(test_random_mix);
  return UNITY_END();
}
