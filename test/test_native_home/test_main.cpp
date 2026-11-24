// Native home test: the real home screen (src/ui/screens_home.cpp) on a headless 480x480 LVGL
// display with a scripted touch input. Swipe left -> Categories, swipe right -> Status; one static
// chevron per edge inside the safe circle, each a >= 64 px tap target going where that swipe goes;
// a drag that starts on a chevron navigates once (the swipe), not twice.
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

static std::vector<lv_obj_t*> edgeButtons() {  // creation order: left, right
  std::vector<lv_obj_t*> v;
  for (uint32_t i = 0; i < lv_obj_get_child_cnt(ui::g_screen); ++i) {
    lv_obj_t* c = lv_obj_get_child(ui::g_screen, i);
    if (reinterpret_cast<uintptr_t>(lv_obj_get_user_data(c)) == 0xED6E) v.push_back(c);
  }
  return v;
}
static int countLines(lv_obj_t* o) {
  int n = lv_obj_check_type(o, &lv_line_class) ? 1 : 0;
  for (uint32_t i = 0; i < lv_obj_get_child_cnt(o); ++i) n += countLines(lv_obj_get_child(o, i));
  return n;
}
static void press(int x, int y) {
  lv_indev_data_t d{};
  d.point = {lv_coord_t(x), lv_coord_t(y)};
  d.state = LV_INDEV_STATE_PRESSED;
  s_touch.push_back(d);
}
static void release() { s_touch.push_back(lv_indev_data_t{}); }
static void drag(int x0, int x1, int y) {  // 20 px per read
  for (int x = x0; x0 < x1 ? x <= x1 : x >= x1; x += x0 < x1 ? 20 : -20) press(x, y);
  release();
  advance(800);
}
static void freshHome() {
  ui::g_nav.clear();
  ui::go(ui::Scr::Home);
  lv_refr_now(nullptr);
}
static size_t navCount() { return ui::g_nav.size(); }

void setUp() { s_touch.clear(); }
void tearDown() {}

static void test_edge_chevrons_geometry() {
  freshHome();
  const auto b = edgeButtons();
  TEST_ASSERT_EQUAL(2, int(b.size()));
  TEST_ASSERT_EQUAL(2, countLines(ui::g_screen));  // one chevron per edge, no decorative row
  char msg[128];
  for (int side = 0; side < 2; ++side) {
    lv_area_t ba, la;
    lv_obj_get_coords(b[side], &ba);
    TEST_ASSERT_TRUE(lv_obj_has_flag(b[side], LV_OBJ_FLAG_CLICKABLE));
    TEST_ASSERT_TRUE(lv_obj_has_flag(b[side], LV_OBJ_FLAG_GESTURE_BUBBLE));  // swipes still reach the screen
    TEST_ASSERT_TRUE(lv_area_get_width(&ba) >= theme::kMinTouch && lv_area_get_height(&ba) >= theme::kMinTouch);
    TEST_ASSERT_EQUAL(1, int(lv_obj_get_child_cnt(b[side])));
    lv_obj_t* l = lv_obj_get_child(b[side], 0);
    TEST_ASSERT_TRUE(lv_obj_check_type(l, &lv_line_class));
    TEST_ASSERT_EQUAL(LV_OPA_TRANSP, lv_obj_get_style_bg_opa(b[side], LV_PART_MAIN));  // invisible tap area
    TEST_ASSERT_TRUE(lv_obj_get_style_line_rounded(l, LV_PART_MAIN));
    TEST_ASSERT_EQUAL_HEX16(theme::dim().full, lv_obj_get_style_line_color(l, LV_PART_MAIN).full);
    lv_obj_get_coords(l, &la);
    for (int x : {int(la.x1), int(la.x2 + 1)})
      for (int y : {int(la.y1), int(la.y2 + 1)}) {
        std::snprintf(msg, sizeof msg, "side %d chevron corner %d,%d outside r=220", side, x, y);
        TEST_ASSERT_TRUE_MESSAGE(std::hypot(x - 240.0, y - 240.0) <= 220.0, msg);
      }
    TEST_ASSERT_TRUE(std::abs((la.y1 + la.y2) / 2 - 230) <= 4);  // mid-height
    TEST_ASSERT_TRUE(side == 0 ? la.x2 < 60 : la.x1 > 420);       // at its edge
    // points at its edge: the apex (middle point) lies on the edge side of both ends
    const lv_point_t* p = reinterpret_cast<lv_line_t*>(l)->point_array;
    TEST_ASSERT_TRUE(side == 0 ? p[1].x < p[0].x && p[1].x < p[2].x : p[1].x > p[0].x && p[1].x > p[2].x);
    // the tap area does not cover any other control (RECIPES, status, settings, centre)
    for (uint32_t i = 0; i < lv_obj_get_child_cnt(ui::g_screen); ++i) {
      lv_obj_t* o = lv_obj_get_child(ui::g_screen, i);
      if (o == b[side] || !lv_obj_has_flag(o, LV_OBJ_FLAG_CLICKABLE) || lv_obj_has_flag(o, LV_OBJ_FLAG_HIDDEN)) continue;
      lv_area_t oa, x;
      lv_obj_get_coords(o, &oa);
      TEST_ASSERT_FALSE_MESSAGE(_lv_area_intersect(&x, &ba, &oa), "edge tap area overlaps another control");
    }
  }
  // static: nothing animates, nothing changes over time
  advance(20000);
  ui::homeUpdate();
  advance(500);
  for (lv_obj_t* o : b) {
    TEST_ASSERT_NULL(lv_anim_get(o, nullptr));
    TEST_ASSERT_NULL(lv_anim_get(lv_obj_get_child(o, 0), nullptr));
    TEST_ASSERT_EQUAL(LV_OPA_COVER, lv_obj_get_style_line_opa(lv_obj_get_child(o, 0), LV_PART_MAIN));
  }
  dump("home_ko");
}

static void test_swipes_both_directions() {
  freshHome();
  drag(380, 100, 240);  // right -> left across the state word
  TEST_ASSERT_EQUAL(int(ui::Scr::Categories), int(ui::current()));
  TEST_ASSERT_EQUAL(2, int(navCount()));
  freshHome();
  drag(100, 380, 240);
  TEST_ASSERT_EQUAL(int(ui::Scr::Status), int(ui::current()));
  TEST_ASSERT_EQUAL(2, int(navCount()));
  TEST_ASSERT_EQUAL(0, s_seenWrites);  // home no longer touches the swipe_seen NVS flag
}

static void test_chevron_taps() {
  for (int side = 0; side < 2; ++side) {
    freshHome();
    lv_area_t la;
    lv_obj_get_coords(lv_obj_get_child(edgeButtons()[side], 0), &la);
    press((la.x1 + la.x2) / 2, (la.y1 + la.y2) / 2);
    release();
    advance(300);
    TEST_ASSERT_EQUAL(int(side ? ui::Scr::Status : ui::Scr::Categories), int(ui::current()));
    TEST_ASSERT_EQUAL(2, int(navCount()));
    // the generous tap area: 20 px inward of the chevron still hits it
    freshHome();
    press(side ? la.x1 - 20 : la.x2 + 20, (la.y1 + la.y2) / 2 + 25);
    release();
    advance(300);
    TEST_ASSERT_EQUAL(int(side ? ui::Scr::Status : ui::Scr::Categories), int(ui::current()));
  }
}

// A swipe that starts on a chevron: the gesture navigates, the release is not also a tap.
static void test_drag_from_chevron_navigates_once() {
  freshHome();
  lv_area_t la;
  lv_obj_get_coords(lv_obj_get_child(edgeButtons()[0], 0), &la);
  drag((la.x1 + la.x2) / 2, 400, (la.y1 + la.y2) / 2);  // starts on the LEFT chevron, swipes right
  TEST_ASSERT_EQUAL(int(ui::Scr::Status), int(ui::current()));
  TEST_ASSERT_EQUAL(2, int(navCount()));  // Home, Status - no extra Categories from a tap
  freshHome();
  lv_obj_get_coords(lv_obj_get_child(edgeButtons()[1], 0), &la);
  drag((la.x1 + la.x2) / 2, 80, (la.y1 + la.y2) / 2);
  TEST_ASSERT_EQUAL(int(ui::Scr::Categories), int(ui::current()));
  TEST_ASSERT_EQUAL(2, int(navCount()));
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
  RUN_TEST(test_edge_chevrons_geometry);
  RUN_TEST(test_swipes_both_directions);
  RUN_TEST(test_chevron_taps);
  RUN_TEST(test_drag_from_chevron_navigates_once);
  return UNITY_END();
}
