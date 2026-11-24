// Native home test: the real home screen (src/ui/screens_home.cpp) on a headless 480x480 LVGL
// display. Swipe hint: two rows (left / right) of one large + three small chevrons inside the safe
// circle; the shimmer is a light wave sweeping outward (inner chevron lights first, opacity only,
// nothing moves); the first real swipe sets swipe_seen, stops every wave and leaves a faint static row.
#include <unity.h>

#include <cstdarg>
#include <cstdio>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "Arduino.h"
#include "app/settings.h"
#define XB_BOARD_TRGB21 1
#include "ui/i18n.h"
#include "lvgl_port.h"
#include "board.h"
#include "machine/machine_task.h"
#include "net/recipe_store.h"
#include "ui/ui.h"

// ---------------------------------------------------------------- shims
static uint32_t s_ms = 0;
uint32_t millis() { return s_ms; }
XbSerialShim Serial;
int XbSerialShim::printf(const char* f, ...) {
  va_list ap;
  va_start(ap, f);
  std::vprintf(f, ap);
  va_end(ap);
  return 0;
}
static uint32_t s_lastInput = 0;
namespace hal {
lv_indev_t* lvglTouchIndev() { return nullptr; }
uint32_t lastInputMs() { return s_lastInput; }
void markInputActivity() {}
}  // namespace hal

static i18n::Lang g_lang = i18n::Lang::Ko;
namespace i18n {
Lang lang() { return g_lang; }
const char* tr(const char* en) { return translate(g_lang, en); }
static bool hasGlyph(uint32_t cp, void* ctx) {
  lv_font_glyph_dsc_t d;
  return lv_font_get_glyph_dsc(static_cast<const lv_font_t*>(ctx), &d, cp, 0) && !d.is_placeholder;
}
const char* display(const char* txt, const lv_font_t* font, char* buf, size_t cap) {
  sanitize(tr(txt ? txt : ""), buf, cap, hasGlyph, const_cast<lv_font_t*>(font));
  return buf;
}
}  // namespace i18n

static bool s_seen = false;
static int s_seenWrites = 0;
namespace settings {
Ui ui() { return Ui(); }
bool swipeSeen() { return s_seen; }
void setSwipeSeen() { if (!s_seen) ++s_seenWrites; s_seen = true; }
}  // namespace settings

namespace settings {
void setUi(const Ui&) {}
}  // namespace settings
namespace hal {
void Display::setBrightness(uint8_t) {}
Display& display() { static Display d; return d; }
PowerStatus powerStatus(bool) { return PowerStatus(); }
bool supportsBatteryDisconnect() { return false; }
bool setBatteryDisconnected(bool) { return false; }
const char* touchModelName() { return "native"; }
}  // namespace hal
namespace i18n {
Pref pref() { return Pref(0); }
void setPref(Pref) {}
bool reevaluate(const char*) { return false; }
}  // namespace i18n
namespace machine {
size_t txLog(TxLogEntry*, size_t) { return 0; }
size_t rxLog(RxLogEntry*, size_t) { return 0; }
}  // namespace machine

bool postNet(NetCmdType, const char*) { return true; }
bool postMachine(MachineCmdType, uint32_t, bool, uint32_t, bool) { return true; }

namespace ui {
State g;
void homeBuild(lv_obj_t*);
void homeUpdate();
static std::vector<Scr> g_nav;
lv_obj_t* g_screen = nullptr;
void go(Scr s) {
  g_nav.push_back(s);
  if (s != Scr::Home) return;
  lv_obj_t* scr = screenBase();
  homeBuild(scr);
  lv_scr_load(scr);
  if (g_screen) lv_obj_del(g_screen);
  g_screen = scr;
}
void replace(Scr s) { go(s); }
void back() {}
Scr current() { return g_nav.empty() ? Scr::Home : g_nav.back(); }
void toast(const char*) {}
const char* stateWord() { return "READY"; }
void applyDisplay() {}
void logDisplay(const char*) {}
void relanguage() {}
}  // namespace ui

// ---------------------------------------------------------------- harness
static lv_color_t s_buf[480 * 40];
static uint16_t s_fb[480 * 480];
static void flush(lv_disp_drv_t* d, const lv_area_t* a, lv_color_t* px) {
  for (int y = a->y1; y <= a->y2; ++y)
    for (int x = a->x1; x <= a->x2; ++x) s_fb[y * 480 + x] = (px++)->full;
  lv_disp_flush_ready(d);
}
static void dump(const char* name) {  // PPM of the panel when XB_DUMP_DIR is set
  const char* dir = std::getenv("XB_DUMP_DIR");
  if (!dir) return;
  lv_obj_invalidate(lv_scr_act());
  lv_refr_now(nullptr);
  std::string path = std::string(dir) + "/" + name + ".ppm";
  FILE* f = std::fopen(path.c_str(), "wb");
  if (!f) return;
  std::fprintf(f, "P6 480 480 255\n");
  for (int i = 0; i < 480 * 480; ++i) {
    const uint16_t c = s_fb[i];
    const int dx = i % 480 - 240, dy = i / 480 - 240;
    const bool in = dx * dx + dy * dy <= 240 * 240;
    const unsigned char rgb[3] = {in ? (unsigned char)(((c >> 11) & 31) * 255 / 31) : (unsigned char)40,
                                  in ? (unsigned char)(((c >> 5) & 63) * 255 / 63) : (unsigned char)40,
                                  in ? (unsigned char)((c & 31) * 255 / 31) : (unsigned char)40};
    std::fwrite(rgb, 1, 3, f);
  }
  std::fclose(f);
}

// scripted touch: a list of (x, y, pressed) samples, one per read
static std::vector<lv_indev_data_t> s_touch;
static void touchRead(lv_indev_drv_t*, lv_indev_data_t* d) {
  if (s_touch.empty()) { d->state = LV_INDEV_STATE_RELEASED; return; }
  *d = s_touch.front();
  s_touch.erase(s_touch.begin());
}
static void advance(uint32_t ms) {
  for (uint32_t t = 0; t < ms; t += 10) {
    s_ms += 10;
    lv_tick_inc(10);
    lv_timer_handler();
  }
}

static std::vector<lv_obj_t*> chevrons() {  // creation order: left [large, small x3], right [...]
  std::vector<lv_obj_t*> v;
  for (uint32_t i = 0; i < lv_obj_get_child_cnt(ui::g_screen); ++i)
    if (lv_obj_check_type(lv_obj_get_child(ui::g_screen, i), &lv_line_class)) v.push_back(lv_obj_get_child(ui::g_screen, i));
  return v;
}
static int opa(lv_obj_t* o) { return lv_obj_get_style_line_opa(o, LV_PART_MAIN); }
static bool anyAnim(const std::vector<lv_obj_t*>& v) {
  for (lv_obj_t* o : v)
    if (lv_anim_get(o, nullptr)) return true;
  return false;
}

void setUp() {}
void tearDown() {}

static constexpr int kRest = LV_OPA_50, kSeen = LV_OPA_30;

// First home after boot: the boot waves are scheduled (600 ms delay), rows at rest until then.
static void test_boot_waves() {
  s_seen = false;
  ui::go(ui::Scr::Home);
  for (lv_obj_t* o : chevrons()) TEST_ASSERT_EQUAL(kRest, opa(o));
  TEST_ASSERT_TRUE(anyAnim(chevrons()));
  advance(500);
  for (lv_obj_t* o : chevrons()) TEST_ASSERT_EQUAL(kRest, opa(o));  // still in the start delay
  advance(400);
  TEST_ASSERT_TRUE(opa(chevrons()[0]) > kRest);  // inner chevron lit
  advance(8000);  // four boot waves run out
  TEST_ASSERT_FALSE(anyAnim(chevrons()));
  for (lv_obj_t* o : chevrons()) TEST_ASSERT_EQUAL(kRest, opa(o));
}

static void test_rows_geometry() {
  s_seen = false;
  ui::go(ui::Scr::Home);
  lv_refr_now(nullptr);
  const auto c = chevrons();
  TEST_ASSERT_EQUAL(8, int(c.size()));
  lv_area_t a[8];
  for (int i = 0; i < 8; ++i) lv_obj_get_coords(c[i], &a[i]);
  char msg[128];
  for (int side = 0; side < 2; ++side) {
    const lv_area_t* r = a + 4 * side;
    TEST_ASSERT_TRUE(lv_area_get_height(&r[0]) > lv_area_get_height(&r[1]));  // large inner one
    for (int i = 0; i < 4; ++i) {
      const lv_area_t& b = r[i];
      // inside the safe circle (220 px) with every corner, roughly at mid-height
      for (int x : {int(b.x1), int(b.x2 + 1)})
        for (int y : {int(b.y1), int(b.y2 + 1)}) {
          std::snprintf(msg, sizeof msg, "side %d chevron %d corner %d,%d outside r=220", side, i, x, y);
          TEST_ASSERT_TRUE_MESSAGE(std::hypot(x - 240.0, y - 240.0) <= 220.0, msg);
        }
      TEST_ASSERT_TRUE(std::abs((b.y1 + b.y2) / 2 - 230) <= 4);
      if (i > 0) {  // each smaller one steps out towards the edge, no overlap
        if (side == 0) TEST_ASSERT_TRUE(b.x2 < r[i - 1].x1);
        else TEST_ASSERT_TRUE(b.x1 > r[i - 1].x2);
      }
    }
    // pointing outward: the apex (middle point) lies on the edge side of both ends
    for (int i = 0; i < 4; ++i) {
      const lv_point_t* p = reinterpret_cast<lv_line_t*>(c[4 * side + i])->point_array;
      TEST_ASSERT_TRUE(side == 0 ? p[1].x < p[0].x && p[1].x < p[2].x : p[1].x > p[0].x && p[1].x > p[2].x);
    }
  }
  for (int i = 0; i < 4; ++i) TEST_ASSERT_TRUE(a[i].x2 < 240 && a[4 + i].x1 > 240);
}

// The wave: opacity only, inner first, then outward; nothing translates.
static void test_shimmer_sweeps_outward() {
  s_seen = false;
  ui::go(ui::Scr::Home);  // not the first home of this "boot" in this process: replay explicitly
  lv_refr_now(nullptr);  // laid out
  const auto c = chevrons();
  lv_area_t before[8];
  for (int i = 0; i < 8; ++i) lv_obj_get_coords(c[i], &before[i]);
  // idle replay: no input for 8 s and 8 s since the last waves, display on
  s_lastInput = s_ms;
  advance(7000);
  ui::homeUpdate();
  TEST_ASSERT_FALSE(anyAnim(c));  // still too early
  advance(1500);
  ui::homeUpdate();
  TEST_ASSERT_TRUE(anyAnim(c));
  // inner lit first: 300 ms in, opacity falls off monotonically towards the edge
  advance(300);
  for (int side = 0; side < 2; ++side) {
    const int o0 = opa(c[4 * side]), o1 = opa(c[4 * side + 1]), o2 = opa(c[4 * side + 2]), o3 = opa(c[4 * side + 3]);
    char msg[96];
    std::snprintf(msg, sizeof msg, "side %d opa %d %d %d %d", side, o0, o1, o2, o3);
    TEST_ASSERT_TRUE_MESSAGE(o0 >= o1 && o1 >= o2 && o2 >= o3, msg);
    TEST_ASSERT_TRUE_MESSAGE(o0 > kRest + 80 && o3 == kRest, msg);
  }
  // 100 ms later the crest has moved out: the second one is now the brightest
  advance(100);
  {
    char msg[96];
    std::snprintf(msg, sizeof msg, "opa %d %d %d %d", opa(c[0]), opa(c[1]), opa(c[2]), opa(c[3]));
    TEST_ASSERT_TRUE_MESSAGE(opa(c[1]) > opa(c[0]) && opa(c[1]) > opa(c[3]), msg);
  }
  dump("home_ko");  // mid-shimmer
  for (int i = 0; i < 8; ++i) {
    lv_area_t now;
    lv_obj_get_coords(c[i], &now);
    TEST_ASSERT_TRUE(_lv_area_is_equal(&now, &before[i]));  // the light moves, not the shapes
    TEST_ASSERT_EQUAL(0, int(lv_obj_get_style_translate_x(c[i], LV_PART_MAIN)));
  }
  // all three waves end back at rest
  advance(6000);
  TEST_ASSERT_FALSE(anyAnim(c));
  for (lv_obj_t* o : c) TEST_ASSERT_EQUAL(kRest, opa(o));
}

// A real left swipe (scripted touch drag) sets swipe_seen once, stops every wave and leaves the
// faint static row; later homes never shimmer.
static void test_swipe_retires_shimmer() {
  s_seen = false;
  s_seenWrites = 0;
  ui::go(ui::Scr::Home);
  auto c = chevrons();
  s_lastInput = s_ms;
  advance(8000 + 8000);
  ui::homeUpdate();
  advance(200);
  TEST_ASSERT_TRUE(anyAnim(c));
  for (int x = 380; x >= 100; x -= 20) {  // drag right -> left across the state word
    lv_indev_data_t d{};
    d.point = {lv_coord_t(x), 240};
    d.state = LV_INDEV_STATE_PRESSED;
    s_touch.push_back(d);
  }
  s_touch.push_back(lv_indev_data_t{});
  advance(600);
  TEST_ASSERT_TRUE(s_seen);
  TEST_ASSERT_EQUAL(1, s_seenWrites);
  TEST_ASSERT_EQUAL(int(ui::Scr::Categories), int(ui::current()));
  TEST_ASSERT_FALSE(anyAnim(c));
  for (lv_obj_t* o : c) TEST_ASSERT_EQUAL(kSeen, opa(o));
  s_lastInput = s_ms;
  advance(20000);
  ui::homeUpdate();
  TEST_ASSERT_FALSE(anyAnim(c));
  // next home (or boot with the flag set): faint and still
  ui::go(ui::Scr::Home);
  c = chevrons();
  TEST_ASSERT_EQUAL(8, int(c.size()));
  advance(20000);
  ui::homeUpdate();
  advance(500);
  TEST_ASSERT_FALSE(anyAnim(c));
  for (lv_obj_t* o : c) TEST_ASSERT_EQUAL(kSeen, opa(o));
  dump("home_ko_seen");
}

int main(int, char**) {
  lv_init();
  static lv_disp_draw_buf_t db;
  lv_disp_draw_buf_init(&db, s_buf, nullptr, 480 * 40);
  static lv_disp_drv_t dd;
  lv_disp_drv_init(&dd);
  dd.hor_res = 480;
  dd.ver_res = 480;
  dd.flush_cb = flush;
  dd.draw_buf = &db;
  lv_disp_drv_register(&dd);
  static lv_indev_drv_t id;
  lv_indev_drv_init(&id);
  id.type = LV_INDEV_TYPE_POINTER;
  id.read_cb = touchRead;
  lv_indev_drv_register(&id);
  theme::apply();
  UNITY_BEGIN();
  RUN_TEST(test_boot_waves);  // must run first: the first home of this process is the "boot" home
  RUN_TEST(test_rows_geometry);
  RUN_TEST(test_shimmer_sweeps_outward);
  RUN_TEST(test_swipe_retires_shimmer);
  return UNITY_END();
}
