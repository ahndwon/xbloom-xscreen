// Native home test: the real home screen (src/ui/screens_home.cpp) on a headless 480x480 LVGL
// display with a scripted touch input, built like ui_task load() (build + attachBackChevron).
// Swipe left opens Categories. The shared left-edge '<' (centre ~16 px from
// the edge, y-centred, 56x88 tap box inside the r=240 panel) goes where the left swipe goes; no
// right chevron or right tap target. A left drag from the chevron navigates once. A short tap
// on the Home body or a right swipe stays on Home.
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
static std::vector<MachineCmdType> g_cmds;  // commands Home posted to the machine task
bool postMachine(MachineCmdType t, uint32_t, bool, uint32_t, bool, bool) {
  g_cmds.push_back(t);
  return true;
}
static int refreshes() {
  int n = 0;
  for (auto c : g_cmds) n += c == MachineCmdType::Refresh;
  return n;
}

namespace ui {
otagate::Refuse otaGateNow() { return otagate::Refuse::None; }  // XS-10 (screens_ota.cpp, not built here)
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
  attachBackChevron(scr, s);  // as ui_task load(): the shared '<' after the build
  lv_scr_load(scr);
  if (g_screen) lv_obj_del(g_screen);
  g_screen = scr;
}
void replace(Scr s) { go(s); }
static int g_backs = 0;
void back() { ++g_backs; }
const ScreenOps& ops(Scr) {  // only Home is built here: backAllowed false, as screens_ops.cpp
  static const ScreenOps kHome = {homeBuild, homeUpdate, nullptr, nullptr, false};
  return kHome;
}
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

static void test_left_chevron_geometry() {
  freshHome();
  const auto b = edgeButtons();
  TEST_ASSERT_EQUAL(1, int(b.size()));             // left only
  TEST_ASSERT_EQUAL(1, countLines(ui::g_screen));  // no right chevron, no decorative row
  char msg[128];
  lv_area_t ba, la;
  lv_obj_get_coords(b[0], &ba);
  TEST_ASSERT_TRUE(ba.x2 < 240);  // the tap target is on the left half
  TEST_ASSERT_TRUE(lv_obj_has_flag(b[0], LV_OBJ_FLAG_CLICKABLE));
  TEST_ASSERT_TRUE(lv_obj_has_flag(b[0], LV_OBJ_FLAG_GESTURE_BUBBLE));  // swipes still reach the screen
  TEST_ASSERT_TRUE(lv_area_get_width(&ba) >= 56 && lv_area_get_height(&ba) >= 80);
  TEST_ASSERT_EQUAL_PTR(ui::g_screen, lv_obj_get_parent(b[0]));  // a screen sibling, never in a scroller
  TEST_ASSERT_EQUAL(int(lv_obj_get_child_cnt(ui::g_screen)) - 1, int(lv_obj_get_index(b[0])));  // last: on top
  TEST_ASSERT_EQUAL(240, (ba.y1 + ba.y2 + 1) / 2);  // vertically centred
  // the tap box: every corner inside the physical panel (r = 240) with a 1 px margin
  for (int x : {int(ba.x1), int(ba.x2 + 1)})
    for (int y : {int(ba.y1), int(ba.y2 + 1)}) {
      std::snprintf(msg, sizeof msg, "tap box corner %d,%d outside r=239", x, y);
      TEST_ASSERT_TRUE_MESSAGE(std::hypot(x - 240.0, y - 240.0) <= 239.0, msg);
    }
  TEST_ASSERT_EQUAL(1, int(lv_obj_get_child_cnt(b[0])));
  lv_obj_t* l = lv_obj_get_child(b[0], 0);
  TEST_ASSERT_TRUE(lv_obj_check_type(l, &lv_line_class));
  TEST_ASSERT_EQUAL(LV_OPA_TRANSP, lv_obj_get_style_bg_opa(b[0], LV_PART_MAIN));  // invisible tap area
  TEST_ASSERT_TRUE(lv_obj_get_style_line_rounded(l, LV_PART_MAIN));
  TEST_ASSERT_EQUAL(3, int(lv_obj_get_style_line_width(l, LV_PART_MAIN)));
  TEST_ASSERT_EQUAL_HEX16(theme::dim().full, lv_obj_get_style_line_color(l, LV_PART_MAIN).full);
  lv_obj_get_coords(l, &la);
  for (int x : {int(la.x1), int(la.x2 + 1)})
    for (int y : {int(la.y1), int(la.y2 + 1)}) {
      std::snprintf(msg, sizeof msg, "chevron corner %d,%d outside r=236", x, y);
      TEST_ASSERT_TRUE_MESSAGE(std::hypot(x - 240.0, y - 240.0) <= 236.0, msg);  // clear of the bezel
    }
  TEST_ASSERT_TRUE(std::abs((la.y1 + la.y2 + 1) / 2 - 240) <= 1);  // vertically centred
  // the visible '<' (points 2..11 of the line, 3 px wide) is centred 14..18 px from the left edge
  const lv_point_t* pts = reinterpret_cast<lv_line_t*>(l)->point_array;
  const double glyphCx = la.x1 + (pts[1].x + pts[0].x) / 2.0;
  std::snprintf(msg, sizeof msg, "glyph x-centre %.1f", glyphCx);
  TEST_ASSERT_TRUE_MESSAGE(glyphCx >= 14 && glyphCx <= 18, msg);
  // points left: the apex (middle point) lies left of both ends
  const lv_point_t* p = reinterpret_cast<lv_line_t*>(l)->point_array;
  TEST_ASSERT_TRUE(p[1].x < p[0].x && p[1].x < p[2].x);
  // the tap area does not cover any other control (RECIPES, settings, centre)
  for (uint32_t i = 0; i < lv_obj_get_child_cnt(ui::g_screen); ++i) {
    lv_obj_t* o = lv_obj_get_child(ui::g_screen, i);
    if (o == b[0] || !lv_obj_has_flag(o, LV_OBJ_FLAG_CLICKABLE) || lv_obj_has_flag(o, LV_OBJ_FLAG_HIDDEN)) continue;
    lv_area_t oa, x;
    lv_obj_get_coords(o, &oa);
    TEST_ASSERT_FALSE_MESSAGE(_lv_area_intersect(&x, &ba, &oa), "edge tap area overlaps another control");
  }
  // nothing clickable sits at the right edge where a chevron used to be
  for (uint32_t i = 0; i < lv_obj_get_child_cnt(ui::g_screen); ++i) {
    lv_obj_t* o = lv_obj_get_child(ui::g_screen, i);
    if (!lv_obj_has_flag(o, LV_OBJ_FLAG_CLICKABLE) || lv_obj_has_flag(o, LV_OBJ_FLAG_HIDDEN)) continue;
    lv_area_t oa;
    lv_obj_get_coords(o, &oa);
    TEST_ASSERT_FALSE_MESSAGE(oa.x2 > 420 && oa.y1 < 260 && oa.y2 > 200, "a tap target at the right edge");
  }
  // static and always visible: nothing animates, nothing changes over time
  advance(20000);
  ui::homeUpdate();
  advance(500);
  TEST_ASSERT_NULL(lv_anim_get(b[0], nullptr));
  TEST_ASSERT_NULL(lv_anim_get(l, nullptr));
  TEST_ASSERT_FALSE(lv_obj_has_flag(b[0], LV_OBJ_FLAG_HIDDEN));
  TEST_ASSERT_EQUAL(LV_OPA_COVER, lv_obj_get_style_line_opa(l, LV_PART_MAIN));
}

static void test_swipes_both_directions() {
  freshHome();
  drag(380, 100, 240);  // right -> left across the state word
  TEST_ASSERT_EQUAL(int(ui::Scr::Categories), int(ui::current()));
  TEST_ASSERT_EQUAL(2, int(navCount()));
  freshHome();
  drag(100, 380, 240);
  TEST_ASSERT_EQUAL(int(ui::Scr::Home), int(ui::current()));
  TEST_ASSERT_EQUAL(1, int(navCount()));
  TEST_ASSERT_EQUAL(0, s_seenWrites);  // home does not touch the swipe_seen NVS flag
}

static void tapAt(int x, int y) {
  press(x, y);
  release();
  advance(300);
}

static void test_taps() {
  // the left chevron: same as swiping left
  freshHome();
  lv_area_t la;
  lv_obj_get_coords(lv_obj_get_child(edgeButtons()[0], 0), &la);
  const int backs0 = ui::g_backs;
  tapAt((la.x1 + la.x2) / 2, (la.y1 + la.y2) / 2);
  TEST_ASSERT_EQUAL(int(ui::Scr::Categories), int(ui::current()));
  TEST_ASSERT_EQUAL(2, int(navCount()));
  TEST_ASSERT_EQUAL(backs0, ui::g_backs);  // Home's '<' opens Categories, it is not back()
  // the generous tap area: 20 px inward and 25 px below the chevron still hits it
  freshHome();
  tapAt(la.x2 + 20, (la.y1 + la.y2) / 2 + 25);
  TEST_ASSERT_EQUAL(int(ui::Scr::Categories), int(ui::current()));
  // the mirrored spot at the right edge is not a tap target any more
  freshHome();
  tapAt(480 - 1 - (la.x1 + la.x2) / 2, (la.y1 + la.y2) / 2);
  TEST_ASSERT_EQUAL(int(ui::Scr::Home), int(ui::current()));
  TEST_ASSERT_EQUAL(1, int(navCount()));
  // a short tap on the home body (state word) navigates nowhere (it only has a long-press)
  freshHome();
  tapAt(240, 200);
  TEST_ASSERT_EQUAL(int(ui::Scr::Home), int(ui::current()));
  TEST_ASSERT_EQUAL(1, int(navCount()));
}

static void test_bottom_buttons() {
  freshHome();
  tapAt(200, 430);  // former info button
  TEST_ASSERT_EQUAL(int(ui::Scr::Home), int(ui::current()));
  tapAt(280, 430);  // former Settings position
  TEST_ASSERT_EQUAL(int(ui::Scr::Home), int(ui::current()));
  tapAt(240, 425);
  TEST_ASSERT_EQUAL(int(ui::Scr::Settings), int(ui::current()));
  freshHome();
  tapAt(240, 350);
  TEST_ASSERT_EQUAL(int(ui::Scr::Categories), int(ui::current()));
}

static lv_obj_t* findLabel(lv_obj_t* o, const char* text) {
  if (lv_obj_check_type(o, &lv_label_class) && std::strcmp(lv_label_get_text(o), text) == 0) return o;
  for (uint32_t i = 0; i < lv_obj_get_child_cnt(o); ++i)
    if (auto* found = findLabel(lv_obj_get_child(o, i), text)) return found;
  return nullptr;
}

static void test_low_water_indicator() {
  g_cmds.clear();
  for (auto lang : {i18n::Lang::Ko, i18n::Lang::En}) {
    g_lang = lang;
    const bool ko = lang == i18n::Lang::Ko;
    ui::g.m = {};
    ui::g.m.link = LinkUi::Ready;
    ui::g.m.info.valid = true;
    ui::g.m.info.mode = xb::Mode::Easy;
    ui::g.n.wifi = WifiUi::Up;
    ui::g.n.loggedIn = true;
    freshHome();
    auto* warning = findLabel(ui::g_screen, ko ? "물부족" : "LOW WATER");
    TEST_ASSERT_NOT_NULL(warning);
    auto* badge = lv_obj_get_parent(warning);
    TEST_ASSERT_TRUE(lv_obj_has_flag(badge, LV_OBJ_FLAG_HIDDEN));
    for (uint8_t idle : {uint8_t(0x41), uint8_t(0x01)}) {
      ui::g.m.state = 0x0C;
      ui::homeUpdate();
      TEST_ASSERT_TRUE(lv_obj_has_flag(badge, LV_OBJ_FLAG_HIDDEN));  // unknown state
      ui::g.m.stateKnown = true;
      ui::homeUpdate();
      TEST_ASSERT_FALSE(lv_obj_has_flag(badge, LV_OBJ_FLAG_HIDDEN));
      dump(ko ? "home_low_water_ko" : "home_low_water_en");
      ui::g.m.state = idle;
      ui::homeUpdate();
      TEST_ASSERT_TRUE(lv_obj_has_flag(badge, LV_OBJ_FLAG_HIDDEN));
      dump(ko ? "home_ko" : "home_en");
      ui::g.m.stateKnown = false;
    }
    ui::g.m.waterLowReported = true;
    ui::homeUpdate();
    TEST_ASSERT_FALSE(lv_obj_has_flag(badge, LV_OBJ_FLAG_HIDDEN));
    ui::g.m.waterLowReported = false;
    ui::homeUpdate();
    TEST_ASSERT_TRUE(lv_obj_has_flag(badge, LV_OBJ_FLAG_HIDDEN));
  }
  TEST_ASSERT_TRUE(g_cmds.empty());
  ui::g.m = {};
  ui::g.n = {};
  g_lang = i18n::Lang::Ko;
}

// XS-19 settings cog: 15x15 cells at a 2 px pitch (30 px, centred in the 64 px button), drawn as
// full square cells. Sampled at 1:1 on concentric circles: a hollow centre, a solid ring and eight
// separate teeth.
static void test_settings_cog_shape() {
  freshHome();
  lv_obj_t* button = nullptr;
  for (uint32_t i = 0; i < lv_obj_get_child_cnt(ui::g_screen); ++i) {
    lv_obj_t* o = lv_obj_get_child(ui::g_screen, i);
    if (lv_obj_check_type(o, &lv_btn_class) && lv_obj_get_width(o) == theme::kMinTouch) button = o;
  }
  TEST_ASSERT_NOT_NULL(button);
  TEST_ASSERT_EQUAL(1, int(lv_obj_get_child_cnt(button)));
  lv_obj_t* icon = lv_obj_get_child(button, 0);
  TEST_ASSERT_EQUAL(30, int(lv_obj_get_width(icon)));
  TEST_ASSERT_EQUAL(30, int(lv_obj_get_height(icon)));
  lv_obj_invalidate(lv_scr_act());
  lv_refr_now(nullptr);
  lv_area_t a, ba;
  lv_obj_get_coords(icon, &a);
  lv_obj_get_coords(button, &ba);
  TEST_ASSERT_EQUAL(a.x1 - ba.x1, ba.x2 - a.x2);  // centred on whole pixels
  TEST_ASSERT_EQUAL(a.y1 - ba.y1, ba.y2 - a.y2);
  const uint16_t ink = theme::text().full;
  auto onAt = [&](double r, int deg) {
    const double t = deg * 3.14159265358979 / 180.0;
    const int x = int(std::floor(a.x1 + 15 + r * std::cos(t))), y = int(std::floor(a.y1 + 15 + r * std::sin(t)));
    return s_fb[y * 480 + x] == ink;
  };
  for (double r : {1.0, 3.0, 4.0})
    for (int d = 0; d < 360; ++d) TEST_ASSERT_FALSE_MESSAGE(onAt(r, d), "cog centre is not hollow");
  for (double r : {6.0, 7.5, 9.0})
    for (int d = 0; d < 360; ++d) TEST_ASSERT_TRUE_MESSAGE(onAt(r, d), "cog ring is broken");
  for (double r : {11.0, 12.0, 13.0}) {
    int teeth = 0;
    for (int d = 0; d < 360; ++d) teeth += onAt(r, d) && !onAt(r, (d + 359) % 360);
    TEST_ASSERT_EQUAL_MESSAGE(8, teeth, "cog tooth count");
  }
}

// A swipe that starts on the chevron: the gesture navigates, the release is not also a tap.
static void test_drag_from_chevron_navigates_once() {
  freshHome();
  lv_area_t la;
  lv_obj_get_coords(lv_obj_get_child(edgeButtons()[0], 0), &la);
  drag((la.x1 + la.x2) / 2, 400, (la.y1 + la.y2) / 2);  // starts on the chevron, swipes right
  TEST_ASSERT_EQUAL(int(ui::Scr::Home), int(ui::current()));
  TEST_ASSERT_EQUAL(1, int(navCount()));  // no Categories from releasing the chevron
  freshHome();
  drag(la.x2 + 34, 0, (la.y1 + la.y2) / 2);  // starts on the tap area, swipes left (> the 50 px gesture limit)
  TEST_ASSERT_EQUAL(int(ui::Scr::Categories), int(ui::current()));
  TEST_ASSERT_EQUAL(2, int(navCount()));  // the swipe only, not swipe + tap
}

// ---------------------------------------------------------------- XS-5 pull-down refresh
static void dragV(int x, int y0, int y1) {  // vertical drag, 20 px per read
  for (int y = y0; y0 < y1 ? y <= y1 : y >= y1; y += y0 < y1 ? 20 : -20) {
    lv_indev_data_t d{};
    d.point = {lv_coord_t(x), lv_coord_t(y)};
    d.state = LV_INDEV_STATE_PRESSED;
    s_touch.push_back(d);
  }
  s_touch.push_back(lv_indev_data_t{});
  advance(800);
}
static lv_obj_t* spinner() {
  for (uint32_t i = 0; i < lv_obj_get_child_cnt(ui::g_screen); ++i) {
    lv_obj_t* o = lv_obj_get_child(ui::g_screen, i);
    if (lv_obj_check_type(o, &lv_spinner_class)) return o;
  }
  return nullptr;
}

// A downward swipe that starts in the top band (y < 80) posts Refresh and shows the cue; it does
// not navigate. Starting lower (the state word, the RECIPES pill) it does nothing.
static void test_pull_down_from_top_refreshes() {
  freshHome();
  lv_obj_t* sp = spinner();
  TEST_ASSERT_NOT_NULL(sp);
  TEST_ASSERT_TRUE(lv_obj_has_flag(sp, LV_OBJ_FLAG_HIDDEN));
  TEST_ASSERT_FALSE(lv_obj_has_flag(sp, LV_OBJ_FLAG_CLICKABLE));
  // the cue: inside the 220 px circle, centred, above the icon row (y 55..95)
  lv_area_t a;
  lv_obj_get_coords(sp, &a);
  TEST_ASSERT_TRUE(a.y2 < 55 && std::abs((a.x1 + a.x2) / 2 - 240) <= 1);
  TEST_ASSERT_TRUE(std::hypot(240.0 - 240.0, a.y1 - 240.0) <= 220.0);
  TEST_ASSERT_EQUAL(3, int(lv_obj_get_style_arc_width(sp, LV_PART_INDICATOR)));
  g_cmds.clear();
  dragV(240, 30, 300);
  TEST_ASSERT_EQUAL(1, refreshes());
  TEST_ASSERT_EQUAL(1, int(navCount()));  // still Home
  TEST_ASSERT_FALSE(lv_obj_has_flag(sp, LV_OBJ_FLAG_HIDDEN));
  ui::homeUpdate();  // the state word is filled in; the cue stays during its minimum time
  TEST_ASSERT_FALSE(lv_obj_has_flag(sp, LV_OBJ_FLAG_HIDDEN));
  dump("home_refresh_ko");
  // the machine task reports it running, then done: the cue goes (after its minimum time)
  ui::g.m.refreshing = true;
  ui::homeUpdate();
  TEST_ASSERT_FALSE(lv_obj_has_flag(sp, LV_OBJ_FLAG_HIDDEN));
  ui::g.m.refreshing = false;
  advance(800);
  ui::homeUpdate();
  TEST_ASSERT_TRUE(lv_obj_has_flag(sp, LV_OBJ_FLAG_HIDDEN));
  // no acknowledgement at all: gone after 3 s, never stuck
  dragV(240, 30, 300);
  TEST_ASSERT_EQUAL(2, refreshes());
  advance(3200);
  ui::homeUpdate();
  TEST_ASSERT_TRUE(lv_obj_has_flag(sp, LV_OBJ_FLAG_HIDDEN));
  // down swipes that start elsewhere do nothing
  freshHome();
  g_cmds.clear();
  dragV(240, 200, 420);  // from the state word
  dragV(150, 120, 400);  // from the centre's left part
  dragV(60, 150, 420);   // from bare screen below the band (the press lands on the screen itself)
  TEST_ASSERT_EQUAL(0, refreshes());
  TEST_ASSERT_EQUAL(1, int(navCount()));
  // an up swipe from the top band does nothing either
  dragV(240, 60, 20);
  TEST_ASSERT_EQUAL(0, refreshes());
  // Horizontal swipes never refresh.
  drag(380, 100, 240);
  TEST_ASSERT_EQUAL(int(ui::Scr::Categories), int(ui::current()));
  freshHome();
  drag(100, 380, 240);
  TEST_ASSERT_EQUAL(int(ui::Scr::Home), int(ui::current()));
  TEST_ASSERT_EQUAL(0, refreshes());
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
  RUN_TEST(test_left_chevron_geometry);
  RUN_TEST(test_swipes_both_directions);
  RUN_TEST(test_taps);
  RUN_TEST(test_bottom_buttons);
  RUN_TEST(test_low_water_indicator);
  RUN_TEST(test_settings_cog_shape);
  RUN_TEST(test_drag_from_chevron_navigates_once);
  RUN_TEST(test_pull_down_from_top_refreshes);
  return UNITY_END();
}
