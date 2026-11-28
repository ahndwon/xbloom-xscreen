// Native test: the shared left-edge back chevron on EVERY screen, built the way ui_task load()
// builds them (ops(s).build + attachBackChevron) with the real screen table (screens_ops.cpp).
// Home and every backAllowed screen: exactly one '<', a screen sibling attached last (above
// scrollers, rims, arcs), glyph + 56x88 tap box inside the r=240 panel, left half, y-centred,
// pointing left; tap -> go(Categories) on Home, back() elsewhere. Boot / Brew: none.
#include <unity.h>

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "Arduino.h"
#include "app/actions.h"
#include "app/credential_slot.h"
#include "app/settings.h"
#include "net/cloud_client.h"
#include "net/wifi_scan.h"
#define XB_BOARD_TRGB21 1
#include "board.h"
#include "lvgl_port.h"
#include "machine/machine_task.h"
#include "net/recipe_store.h"
#include "ui/i18n.h"
#include "ui/ui.h"
#include "app/update_ticket.h"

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
static lv_indev_t* s_indev;
static bool s_batteryDisconnect;
namespace hal {
lv_indev_t* lvglTouchIndev() { return s_indev; }
uint32_t lastInputMs() { return 0; }
void markInputActivity() {}
void Display::setBrightness(uint8_t) {}
Display& display() { static Display d; return d; }
PowerStatus powerStatus(bool) { return PowerStatus(); }
bool supportsBatteryDisconnect() { return s_batteryDisconnect; }
bool setBatteryDisconnected(bool) { return s_batteryDisconnect; }
const char* touchModelName() { return "native"; }
}  // namespace hal

static i18n::Pref g_pref = i18n::Pref::Auto;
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
Pref pref() { return g_pref; }
void setPref(Pref p) { g_pref = p; }
bool reevaluate(const char*) { return false; }
}  // namespace i18n

namespace settings {
static Ui s_ui;
Ui ui() { return s_ui; }
void setUi(const Ui& u) { s_ui = u; }
bool swipeSeen() { return false; }
void setSwipeSeen() {}
}  // namespace settings

static std::vector<xb::Recipe> g_store;
namespace store {
uint32_t version() { return 1; }
size_t count(bool) { return g_store.size(); }
bool at(size_t i, bool, xb::Recipe& out) {
  if (i >= g_store.size()) return false;
  out = g_store[i];
  return true;
}
bool byId(uint32_t id, xb::Recipe& out) {
  for (auto& r : g_store)
    if (r.id == id) { out = r; return true; }
  return false;
}
}  // namespace store

namespace settings {
void setWifi(const char*, const char*) {}
}  // namespace settings
namespace actions {
bool requestLogin(const char*, const char*) { return false; }  // never called by a build
}  // namespace actions
namespace cloud {
void abort() {}
}  // namespace cloud
namespace creds {
void zero(void* p, size_t n) { std::memset(p, 0, n); }
}  // namespace creds
namespace wscan {
State snapshot(List&, uint32_t& ageMs, uint32_t& version) { ageMs = 0; version = 0; return State(); }
}  // namespace wscan

namespace machine {
size_t txLog(TxLogEntry*, size_t) { return 0; }
size_t rxLog(RxLogEntry*, size_t) { return 0; }
}  // namespace machine

static std::vector<std::pair<NetCmdType, std::string>> g_net;
bool postNet(NetCmdType type, const char* arg) { g_net.emplace_back(type, arg ? arg : ""); return true; }
static std::vector<MachineCmdType> g_mcmds;  // commands posted to the machine task (XS-11 checks)
bool postMachine(MachineCmdType t, uint32_t, bool, uint32_t, bool, bool) {
  g_mcmds.push_back(t);
  return true;
}

namespace ui {
State g;
lv_obj_t* g_screen = nullptr;
static std::vector<Scr> g_nav;  // go() calls (navigation requests), not builds
static int g_backs = 0;
void go(Scr s) { g_nav.push_back(s); }
void replace(Scr s) { g_nav.push_back(s); }
static Scr g_cur = Scr::Home;
void back() {
  ++g_backs;
  if (g_cur == Scr::Update) ops(g_cur).leave();
}
void home() { g_nav.push_back(Scr::Home); }
Scr current() { return g_cur; }
void toast(const char*) {}
void overlay(const char*, const char*, bool) {}
bool loadRecipe(uint32_t) { return true; }
void fmtRatio(char* out, size_t n, uint32_t ml, uint8_t dose) { snprintf(out, n, "1:%u", dose ? unsigned(ml / dose) : 0u); }
lv_color_t recipeAccent(const xb::Recipe&) { return theme::accentSoft(); }
const char* cupName(uint8_t c) { return c == 1 ? "XPOD" : c == 2 ? "OMNI" : c == 3 ? "OTHER" : c == 4 ? "TEA" : "?"; }
const char* stateWord() { return g.m.link == LinkUi::Paused ? "DISCONNECTED" : "READY"; }  // as ui_task.cpp
void fmtTime(char* out, size_t n, uint32_t ms, bool valid) {
  if (!valid) snprintf(out, n, "\xE2\x80\x93:\xE2\x80\x93\xE2\x80\x93");
  else snprintf(out, n, "%lu:%02lu", (unsigned long)(ms / 60000), (unsigned long)(ms / 1000 % 60));
}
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
static void tapAt(int x, int y) {
  lv_indev_data_t d{};
  d.point = {lv_coord_t(x), lv_coord_t(y)};
  d.state = LV_INDEV_STATE_PRESSED;
  s_touch.push_back(d);
  s_touch.push_back(d);
  s_touch.push_back(lv_indev_data_t{});
  advance(300);
}

static const char* const kNames[] = {"boot", "setup", "keyboard", "home", "recipes", "detail", "approve",
                                     "brew", "done", "status", "settings", "cats", "replace", "ota", "update",
                                     "settings_machine", "settings_network", "settings_display", "settings_update", "settings_more"};
constexpr int kScreens = int(sizeof kNames / sizeof kNames[0]);

// As ui_task load(): a fresh screen, the screen's own build, then the shared chevron on top.
static void build(ui::Scr s) {
  ui::g_cur = s;
  lv_obj_t* scr = ui::screenBase();
  ui::ops(s).build(scr);
  ui::attachBackChevron(scr, s);
  lv_scr_load(scr);
  if (ui::g_screen) lv_obj_del(ui::g_screen);
  ui::g_screen = scr;
  lv_refr_now(nullptr);
  advance(50);
}

static void findTagged(lv_obj_t* o, std::vector<lv_obj_t*>& out) {
  if (reinterpret_cast<uintptr_t>(lv_obj_get_user_data(o)) == ui::kBackChevronTag) out.push_back(o);
  for (uint32_t i = 0; i < lv_obj_get_child_cnt(o); ++i) findTagged(lv_obj_get_child(o, i), out);
}
static bool isDescendant(lv_obj_t* o, lv_obj_t* root) {
  for (; o; o = lv_obj_get_parent(o))
    if (o == root) return true;
  return false;
}
// Clickable controls whose box meets the chevron's tap box (full-panel scroll containers aside:
// content is meant to scroll under the chevron).
static void overlaps(lv_obj_t* o, lv_obj_t* chev, const lv_area_t& box, std::vector<lv_obj_t*>& out) {
  if (lv_obj_has_flag(o, LV_OBJ_FLAG_HIDDEN) || o == chev) return;
  lv_area_t a, x;
  lv_obj_get_coords(o, &a);
  const bool panel = lv_area_get_width(&a) >= 400 && lv_area_get_height(&a) >= 400;
  if (o != ui::g_screen && !panel && lv_obj_has_flag(o, LV_OBJ_FLAG_CLICKABLE) && _lv_area_intersect(&x, &a, &box))
    out.push_back(o);
  for (uint32_t i = 0; i < lv_obj_get_child_cnt(o); ++i) overlaps(lv_obj_get_child(o, i), chev, box, out);
}

// Nothing clickable may sit under the tap box, except recipe-list cards (they scroll under the
// chevron by design and stay tappable around it).
static void checkNoOverlap(lv_obj_t* chev, const lv_area_t& box, bool cardsOk, const char* what) {
  std::vector<lv_obj_t*> ov;
  overlaps(ui::g_screen, chev, box, ov);
  char msg[200];
  for (lv_obj_t* o : ov) {
    lv_area_t a;
    lv_obj_get_coords(o, &a);
    const bool card = cardsOk && reinterpret_cast<uintptr_t>(lv_obj_get_user_data(o)) == 0xCA4D;
    std::printf("[overlap] %s: clickable %d,%d..%d,%d%s\n", what, int(a.x1), int(a.y1), int(a.x2), int(a.y2),
                card ? " (recipe card: allowed)" : "");
    std::snprintf(msg, sizeof msg, "%s: clickable %d,%d..%d,%d under the chevron tap box", what, int(a.x1), int(a.y1),
                  int(a.x2), int(a.y2));
    TEST_ASSERT_TRUE_MESSAGE(card, msg);
  }
}
static bool labelIs(lv_obj_t* o, const char* t) {
  if (lv_obj_check_type(o, &lv_label_class) && !std::strcmp(lv_label_get_text(o), t)) return true;
  for (uint32_t i = 0; i < lv_obj_get_child_cnt(o); ++i)
    if (labelIs(lv_obj_get_child(o, i), t)) return true;
  return false;
}
// Sends CLICKED to the deepest clickable object that shows label text `t`.
static bool clickRowShowing(lv_obj_t* o, const char* t) {
  for (uint32_t i = 0; i < lv_obj_get_child_cnt(o); ++i)
    if (clickRowShowing(lv_obj_get_child(o, i), t)) return true;
  if (lv_obj_has_flag(o, LV_OBJ_FLAG_CLICKABLE) && o != ui::g_screen && labelIs(o, t)) {
    lv_event_send(o, LV_EVENT_CLICKED, nullptr);
    return true;
  }
  return false;
}

void setUp() { s_touch.clear(); }
void tearDown() {}

static void fixture() {
  g_store.clear();
  for (uint32_t i = 0; i < 6; ++i) {
    xb::Recipe r;
    std::memset(&r, 0, sizeof r);
    r.id = 100 + i;
    std::snprintf(r.name, sizeof r.name, "%s %u", i % 2 ? "\xEC\xBD\x9C\xEB\xA1\xAC\xEB\xB9\x84\xEC\x95\x84" : "Ethiopia", unsigned(i));
    r.cupType = 2;
    r.doseG = 15;
    r.pourCount = 3;
    for (int k = 0; k < 3; ++k) {
      r.pours[k].ml = uint16_t(50 + 25 * k);
      r.pours[k].tempC = 93;
      r.pours[k].flow10 = 35;
      r.pours[k].pauseS = 20;
    }
    g_store.push_back(r);
  }
  ui::g.recipe = g_store[0];
  ui::g.haveRecipe = true;
  ui::g.selectedId = g_store[0].id;
}

static void test_every_screen() {
  fixture();
  char msg[200];
  for (int i = 0; i < kScreens; ++i) {
    const ui::Scr s = ui::Scr(i);
    const bool home = s == ui::Scr::Home;
    const bool want = home || ui::ops(s).backAllowed;
    build(s);
    std::vector<lv_obj_t*> tagged;
    findTagged(ui::g_screen, tagged);
    {
      std::string n = std::string(kNames[i]) + (s == ui::Scr::Home ? "_initial_ko" : "_ko");
      dump(n.c_str());  // every screen as built (with its chevron, if any)
    }
    std::snprintf(msg, sizeof msg, "%s: %d chevrons", kNames[i], int(tagged.size()));
    TEST_ASSERT_EQUAL_MESSAGE(want ? 1 : 0, int(tagged.size()), msg);
    if (!want) continue;
    lv_obj_t* b = tagged[0];
    // a screen sibling, attached last: above scrollers, rims, scroll arcs and every other child
    TEST_ASSERT_EQUAL_PTR_MESSAGE(ui::g_screen, lv_obj_get_parent(b), kNames[i]);
    TEST_ASSERT_EQUAL_MESSAGE(int(lv_obj_get_child_cnt(ui::g_screen)) - 1, int(lv_obj_get_index(b)), kNames[i]);
    TEST_ASSERT_TRUE_MESSAGE(lv_obj_has_flag(b, LV_OBJ_FLAG_CLICKABLE) && !lv_obj_has_flag(b, LV_OBJ_FLAG_HIDDEN), kNames[i]);
    TEST_ASSERT_TRUE_MESSAGE(lv_obj_has_flag(b, LV_OBJ_FLAG_GESTURE_BUBBLE) && !lv_obj_has_flag(b, LV_OBJ_FLAG_SCROLLABLE), kNames[i]);
    lv_area_t ba, la;
    lv_obj_get_coords(b, &ba);
    std::snprintf(msg, sizeof msg, "%s: tap box %d,%d..%d,%d", kNames[i], int(ba.x1), int(ba.y1), int(ba.x2), int(ba.y2));
    TEST_ASSERT_TRUE_MESSAGE(lv_area_get_width(&ba) >= 56 && lv_area_get_height(&ba) >= 80, msg);
    TEST_ASSERT_TRUE_MESSAGE(ba.x2 < 240 && std::abs((ba.y1 + ba.y2 + 1) / 2 - 240) <= 4, msg);
    for (int x : {int(ba.x1), int(ba.x2 + 1)})
      for (int y : {int(ba.y1), int(ba.y2 + 1)}) TEST_ASSERT_TRUE_MESSAGE(std::hypot(x - 240.0, y - 240.0) <= 239.0, msg);
    TEST_ASSERT_EQUAL_MESSAGE(1, int(lv_obj_get_child_cnt(b)), kNames[i]);
    lv_obj_t* l = lv_obj_get_child(b, 0);
    TEST_ASSERT_TRUE_MESSAGE(lv_obj_check_type(l, &lv_line_class), kNames[i]);
    TEST_ASSERT_EQUAL_HEX16_MESSAGE(theme::dim().full, lv_obj_get_style_line_color(l, LV_PART_MAIN).full, kNames[i]);
    TEST_ASSERT_EQUAL_MESSAGE(3, int(lv_obj_get_style_line_width(l, LV_PART_MAIN)), kNames[i]);
    TEST_ASSERT_TRUE_MESSAGE(lv_obj_get_style_line_rounded(l, LV_PART_MAIN), kNames[i]);
    lv_obj_get_coords(l, &la);
    for (int x : {int(la.x1), int(la.x2 + 1)})
      for (int y : {int(la.y1), int(la.y2 + 1)}) TEST_ASSERT_TRUE_MESSAGE(std::hypot(x - 240.0, y - 240.0) <= 236.0, kNames[i]);
    const lv_point_t* p = reinterpret_cast<lv_line_t*>(l)->point_array;
    TEST_ASSERT_TRUE_MESSAGE(p[1].x < p[0].x && p[1].x < p[2].x, kNames[i]);  // points left
    const double cx = la.x1 + (p[0].x + p[1].x) / 2.0;
    std::snprintf(msg, sizeof msg, "%s: glyph x-centre %.1f", kNames[i], cx);
    TEST_ASSERT_TRUE_MESSAGE(cx >= 14 && cx <= 18, msg);
    // the hit test at the glyph lands on the chevron (it is on top of whatever is under it)
    lv_point_t hp = {lv_coord_t(cx), 240};
    TEST_ASSERT_EQUAL_PTR_MESSAGE(b, lv_indev_search_obj(ui::g_screen, &hp), kNames[i]);
    checkNoOverlap(b, ba, s == ui::Scr::Recipes, kNames[i]);
    if (s == ui::Scr::Keyboard) {  // also the typing mode: the key matrix replaces the picker
      TEST_ASSERT_TRUE_MESSAGE(clickRowShowing(ui::g_screen, i18n::tr("Other network...")), "keyboard: Other network row");
      advance(50);
      lv_obj_t* keys = nullptr;
      for (uint32_t k = 0; k < lv_obj_get_child_cnt(ui::g_screen); ++k) {
        lv_obj_t* o = lv_obj_get_child(ui::g_screen, k);
        if (lv_obj_check_type(o, &lv_btnmatrix_class) && !lv_obj_has_flag(o, LV_OBJ_FLAG_HIDDEN) &&
            lv_obj_get_height(o) > 150)
          keys = o;
      }
      TEST_ASSERT_NOT_NULL_MESSAGE(keys, "keyboard: key matrix shown");
      dump("keyboard_keys_ko");
      checkNoOverlap(b, ba, false, "keyboard (keys)");
      // the leftmost keys are hit at their left edge (2 px in), not stolen by the chevron
      lv_area_t ka;
      lv_obj_get_coords(keys, &ka);
      for (int y = ka.y1 + 20; y < ka.y2 - 10; y += 30) {
        lv_point_t kp = {lv_coord_t(ka.x1 + 4), lv_coord_t(y)};
        std::snprintf(msg, sizeof msg, "keyboard: key point %d,%d not on the key matrix", int(kp.x), int(kp.y));
        TEST_ASSERT_EQUAL_PTR_MESSAGE(keys, lv_indev_search_obj(ui::g_screen, &kp), msg);
      }
    }
    // a tap runs the screen's action: Home -> Categories (its left swipe), otherwise back()
    const size_t nav0 = ui::g_nav.size();
    const int back0 = ui::g_backs;
    tapAt(int(cx), 240);
    std::snprintf(msg, sizeof msg, "%s: tap nav %d back %d", kNames[i], int(ui::g_nav.size() - nav0), ui::g_backs - back0);
    if (home) {
      TEST_ASSERT_TRUE_MESSAGE(ui::g_nav.size() == nav0 + 1 && ui::g_nav.back() == ui::Scr::Categories, msg);
      TEST_ASSERT_EQUAL_MESSAGE(back0, ui::g_backs, msg);
    } else {
      TEST_ASSERT_EQUAL_MESSAGE(back0 + 1, ui::g_backs, msg);
      TEST_ASSERT_EQUAL_MESSAGE(int(nav0), int(ui::g_nav.size()), msg);
    }
    (void)isDescendant;
  }
}

// The progress rim sits flush on the physical panel edge (outer radius 240, stroke inward, 3..4 px),
// and the right-edge scroll arc sits just inside it with a small visible gap (never one thick line).
static void test_rim_flush_geometry() {
  TEST_ASSERT_EQUAL(theme::kCenter, theme::kRimOuter);
  TEST_ASSERT_EQUAL(240, theme::kRimOuter);
  TEST_ASSERT_TRUE(theme::kRimWidth >= 3 && theme::kRimWidth <= 4);
  const int rimInner = theme::kRimOuter - theme::kRimWidth;  // 236
  const int gap = rimInner - ui::kScrollArcR;                 // scroll arc outer radius vs rim inner
  TEST_ASSERT_TRUE_MESSAGE(gap >= 2 && gap <= 4, "scroll arc 2..4 px inside the rim");
  TEST_ASSERT_TRUE(ui::kScrollArcW >= 2 && ui::kScrollArcR - ui::kScrollArcW > 200);
}

// The chevron glyph stays clear of the flush rim: at its height the rim's inner edge (r = 236)
// is x ~4 on the left; the glyph starts at x >= 10.
static void test_chevron_clear_of_rim() {
  fixture();
  build(ui::Scr::Detail);
  std::vector<lv_obj_t*> tagged;
  findTagged(ui::g_screen, tagged);
  TEST_ASSERT_EQUAL(1, int(tagged.size()));
  lv_area_t la;
  lv_obj_get_coords(lv_obj_get_child(tagged[0], 0), &la);
  const int rimInner = theme::kRimOuter - theme::kRimWidth;
  for (int y : {int(la.y1), int(la.y2)}) {
    const double rimX = 240.0 - std::sqrt(double(rimInner) * rimInner - (y - 240.0) * (y - 240.0));
    char msg[96];
    std::snprintf(msg, sizeof msg, "glyph x %d vs rim inner x %.1f at y %d", int(la.x1), rimX, y);
    TEST_ASSERT_TRUE_MESSAGE(la.x1 >= rimX + 4, msg);
  }
}

// Brew shares rimArc: a mid-brew frame (pour 2 of 3, water 120 of 225 g) for the screenshot.
static void test_brew_rim_dump() {
  fixture();
  ui::g.m.loadedRecipeId = ui::g.recipe.id;
  ui::g.m.link = LinkUi::Ready;
  xb::BrewView& b = ui::g.m.brew;
  b.active = true;
  b.ourRecipe = true;
  b.waterValid = true;
  b.waterG = 120;
  b.cupValid = true;
  b.cupG = 100;
  b.pourIndex = 1;
  b.pourCount = 3;
  b.timeValid = true;
  b.elapsedMs = 95000;
  build(ui::Scr::Brew);
  ui::ops(ui::Scr::Brew).update();
  advance(50);
  dump("brew_ko");
  ui::g.m = MachineSnapshot();
}

// XS-6 follow-up 2: which screens' back / home navigation cancels our armed recipe. The Replace
// confirm is not one of them (its 취소 keeps the armed recipe).
static void test_back_cancels_armed_screens() {
  using ui::Scr;
  TEST_ASSERT_TRUE(ui::backCancelsArmed(Scr::Approve));
  TEST_ASSERT_TRUE(ui::backCancelsArmed(Scr::Detail));
  TEST_ASSERT_FALSE(ui::backCancelsArmed(Scr::Replace));
  TEST_ASSERT_FALSE(ui::backCancelsArmed(Scr::Home));
}

// ---------------------------------------------------------------- XS-11 user disconnect
static lv_obj_t* labelObj(lv_obj_t* o, const char* t) {
  if (lv_obj_check_type(o, &lv_label_class) && !std::strcmp(lv_label_get_text(o), t)) return o;
  for (uint32_t i = 0; i < lv_obj_get_child_cnt(o); ++i)
    if (lv_obj_t* f = labelObj(lv_obj_get_child(o, i), t)) return f;
  return nullptr;
}
static int countCmd(MachineCmdType t) {
  int n = 0;
  for (auto c : g_mcmds) n += c == t;
  return n;
}
static void showInList(lv_obj_t* l) {  // scroll the Settings list so `l` sits mid-panel
  lv_obj_t* p = lv_obj_get_parent(l);
  while (p && !(lv_obj_get_scroll_dir(p) & LV_DIR_VER && lv_obj_has_flag(p, LV_OBJ_FLAG_SCROLLABLE))) p = lv_obj_get_parent(p);
  if (!p) return;
  lv_obj_update_layout(p);
  lv_area_t a, pa;
  lv_obj_get_coords(l, &a);
  lv_obj_get_coords(p, &pa);
  lv_obj_scroll_by(p, 0, (pa.y1 + pa.y2) / 2 - (a.y1 + a.y2) / 2 - 40, LV_ANIM_OFF);
  lv_refr_now(nullptr);
}

// Settings MACHINE: DISCONNECT MACHINE while connected, DISCONNECTED + RECONNECT while paused; Home
// and Status say DISCONNECTED (never a stale READY / RECONNECTING); Detail's primary pill becomes
// RECONNECT and posts a reconnect, never a LoadRecipe.
static void test_user_disconnect_screens() {
  fixture();
  for (i18n::Lang lang : {i18n::Lang::Ko, i18n::Lang::En}) {
    const bool ko = lang == i18n::Lang::Ko;
    g_lang = lang;
    const char* sfx = ko ? "_ko" : "_en";
    // connected
    ui::g.m = MachineSnapshot();
    ui::g.m.link = LinkUi::Ready;
    ui::g.m.stateKnown = true;
    ui::g.m.state = 0x01;
    ui::g.m.canLoad = true;
    g_mcmds.clear();
    build(ui::Scr::SettingsMachine);
    const char* disc = ko ? "\xEB\xA8\xB8\xEC\x8B\xA0 \xEC\x97\xB0\xEA\xB2\xB0 \xED\x95\xB4\xEC\xA0\x9C" : "DISCONNECT MACHINE";
    lv_obj_t* dl = labelObj(ui::g_screen, disc);
    TEST_ASSERT_NOT_NULL_MESSAGE(dl, "DISCONNECT MACHINE in Settings");
    showInList(dl);
    dump((std::string("settings_ble") + sfx).c_str());
    TEST_ASSERT_TRUE(clickRowShowing(ui::g_screen, disc));
    TEST_ASSERT_EQUAL(1, countCmd(MachineCmdType::UserDisconnect));
    // paused
    ui::g.m = MachineSnapshot();
    ui::g.m.link = LinkUi::Paused;
    ui::g.m.userPaused = true;
    build(ui::Scr::SettingsMachine);
    const char* off = ko ? "\xEC\x97\xB0\xEA\xB2\xB0 \xED\x95\xB4\xEC\xA0\x9C\xEB\x90\xA8" : "DISCONNECTED";  // 연결 해제됨
    const char* rec = ko ? "\xEB\x8B\xA4\xEC\x8B\x9C \xEC\x97\xB0\xEA\xB2\xB0" : "RECONNECT";              // 다시 연결
    TEST_ASSERT_NOT_NULL(labelObj(ui::g_screen, off));
    lv_obj_t* rl = labelObj(ui::g_screen, rec);
    TEST_ASSERT_NOT_NULL_MESSAGE(rl, "RECONNECT in Settings");
    TEST_ASSERT_NULL(labelObj(ui::g_screen, disc));
    showInList(rl);
    dump((std::string("settings_ble_off") + sfx).c_str());
    g_mcmds.clear();
    TEST_ASSERT_TRUE(clickRowShowing(ui::g_screen, rec));
    TEST_ASSERT_EQUAL(1, countCmd(MachineCmdType::UserReconnect));
    // Home: the word and the way back; a long-press is a user reconnect
    build(ui::Scr::Home);
    ui::ops(ui::Scr::Home).update();
    lv_refr_now(nullptr);
    lv_obj_t* word = labelObj(ui::g_screen, off);
    TEST_ASSERT_NOT_NULL_MESSAGE(word, "Home shows DISCONNECTED");
    TEST_ASSERT_NOT_NULL(labelObj(ui::g_screen, ko ? "\xEC\x95\x84\xEB\x9E\x98\xEB\xA1\x9C \xEB\x8B\xB9\xEA\xB2\xA8 "
                                                     "\xEB\x8B\xA4\xEC\x8B\x9C \xEC\x97\xB0\xEA\xB2\xB0"
                                                   : "Pull down to reconnect"));  // 아래로 당겨 다시 연결
    dump((std::string("home_ble_off") + sfx).c_str());
    g_mcmds.clear();
    lv_event_send(lv_obj_get_parent(word), LV_EVENT_LONG_PRESSED, nullptr);
    TEST_ASSERT_EQUAL(1, countCmd(MachineCmdType::UserReconnect));
    TEST_ASSERT_EQUAL(0, countCmd(MachineCmdType::Connect));  // never the system reconnect
    // Status
    build(ui::Scr::Status);
    if (ko) dump("status_ble_off_ko");
    // Detail: RECONNECT instead of SEND, "Reconnect first", no LoadRecipe from a tap
    build(ui::Scr::Detail);
    ui::ops(ui::Scr::Detail).update();
    lv_refr_now(nullptr);
    TEST_ASSERT_NOT_NULL_MESSAGE(labelObj(ui::g_screen, rec), "Detail pill reads RECONNECT");
    TEST_ASSERT_NOT_NULL(labelObj(ui::g_screen, ko ? "\xEB\xA8\xBC\xEC\xA0\x80 \xEB\x8B\xA4\xEC\x8B\x9C "
                                                     "\xEC\x97\xB0\xEA\xB2\xB0\xED\x95\xB4 \xEC\xA3\xBC\xEC\x84\xB8\xEC\x9A\x94"
                                                   : "Reconnect first"));  // 먼저 다시 연결해 주세요
    if (ko) dump("detail_ble_off_ko");
    g_mcmds.clear();
    TEST_ASSERT_TRUE(clickRowShowing(ui::g_screen, rec));
    TEST_ASSERT_EQUAL(1, countCmd(MachineCmdType::UserReconnect));
    TEST_ASSERT_EQUAL(0, countCmd(MachineCmdType::LoadRecipe));
  }
  ui::g.m = MachineSnapshot();
  g_lang = i18n::Lang::Ko;
}

static void swipeBack() {
  for (int x : {61, 88, 115, 142, 169}) {
    lv_indev_data_t d{};
    d.point = {lv_coord_t(x), 98};
    d.state = LV_INDEV_STATE_PRESSED;
    s_touch.push_back(d);
  }
  s_touch.push_back(lv_indev_data_t{});
  advance(300);
}

static void assertInsidePageDisk(const lv_area_t& bounds, const char* context) {
  for (int x : {int(bounds.x1), int(bounds.x2)})
    for (int y : {int(bounds.y1), int(bounds.y2)})
      TEST_ASSERT_TRUE_MESSAGE(std::hypot(x - 240.0, y - 240.0) <= 236.0, context);
}

static lv_obj_t* checkListPageLayout(const char* titleText) {
  lv_obj_t* title = labelObj(ui::g_screen, titleText);
  TEST_ASSERT_NOT_NULL_MESSAGE(title, titleText);
  TEST_ASSERT_EQUAL_PTR(ui::g_screen, lv_obj_get_parent(title));
  lv_area_t a;
  lv_obj_get_coords(title, &a);
  TEST_ASSERT_INT_WITHIN(4, 37, a.y1);
  assertInsidePageDisk(a, titleText);

  lv_obj_t* list = lv_obj_get_child(ui::g_screen, 1);
  TEST_ASSERT_NOT_NULL(list);
  lv_area_t viewport;
  lv_obj_get_coords(list, &viewport);
  TEST_ASSERT_GREATER_THAN(a.y2, viewport.y1);
  TEST_ASSERT_LESS_OR_EQUAL(76, viewport.y1);
  TEST_ASSERT_GREATER_OR_EQUAL(404, lv_area_get_height(&viewport));
  TEST_ASSERT_EQUAL(479, viewport.y2);
  TEST_ASSERT_GREATER_THAN(ui::kBackChevronX + ui::kBackChevronW, viewport.x1);
  TEST_ASSERT_LESS_THAN(240 + ui::kScrollArcR - ui::kScrollArcW, viewport.x2);
  return list;
}

static void checkLastListRow(lv_obj_t* list, const char* context) {
  const auto remaining = lv_obj_get_scroll_bottom(list);
  if (remaining > 0) {
    lv_obj_scroll_to_y(list, lv_obj_get_scroll_y(list) + remaining, LV_ANIM_OFF);
    TEST_ASSERT_EQUAL(0, lv_obj_get_scroll_bottom(list));
  }
  lv_obj_t* last = lv_obj_get_child(list, -1);
  TEST_ASSERT_NOT_NULL(last);
  lv_area_t viewport, row;
  lv_obj_get_coords(list, &viewport);
  lv_obj_get_coords(last, &row);
  TEST_ASSERT_GREATER_OR_EQUAL(viewport.y1, row.y1);
  TEST_ASSERT_LESS_THAN(viewport.y2 - 60, row.y2);
  assertInsidePageDisk(row, context);
}

// XS-19: how solid a rounded outline is at 1:1. Walks the object's outer contour (straight edges
// and the corner arcs, 0.25 px steps) and, at each point, takes the brighter of the two pixels at
// 0.5 px and 1.5 px inward along the normal (the cells a 2 px stroke covers), as a fraction of the
// way from the background (sampled just outside) to the stroke colour. Returns the minimum, i.e.
// the deepest gap; uses the green channel (6 bits) of the RGB565 framebuffer.
static double outlineCoverage(lv_obj_t* o) {
  lv_obj_invalidate(lv_scr_act());
  lv_refr_now(nullptr);
  lv_area_t a;
  lv_obj_get_coords(o, &a);
  const double w = lv_area_get_width(&a), h = lv_area_get_height(&a);
  const double r = std::min<double>(lv_obj_get_style_radius(o, LV_PART_MAIN), std::min(w, h) / 2);
  auto green = [](int x, int y) { return double((s_fb[y * 480 + x] >> 5) & 63); };
  const double bg = green(a.x1 - 3, (a.y1 + a.y2) / 2);
  const double ink = double((lv_obj_get_style_border_color(o, LV_PART_MAIN).full >> 5) & 63);
  double worst = 1.0;
  auto probe = [&](double px, double py, double nx, double ny) {  // outer point, inward normal
    double best = 0;
    for (double d : {0.5, 1.5}) {
      const int x = int(std::floor(px + nx * d)), y = int(std::floor(py + ny * d));
      best = std::max(best, (green(x, y) - bg) / (ink - bg));
    }
    worst = std::min(worst, best);
  };
  const double x0 = a.x1, y0 = a.y1, x1 = a.x2 + 1.0, y1 = a.y2 + 1.0;  // pixel-edge rectangle
  for (double t = x0 + r; t <= x1 - r; t += 0.25) probe(t, y0, 0, 1), probe(t, y1, 0, -1);
  for (double t = y0 + r; t <= y1 - r; t += 0.25) probe(x0, t, 1, 0), probe(x1, t, -1, 0);
  const double cx[] = {x0 + r, x1 - r, x1 - r, x0 + r}, cy[] = {y0 + r, y0 + r, y1 - r, y1 - r};
  const double base[] = {180, 270, 0, 90};
  for (int c = 0; c < 4; ++c)
    for (double deg = 0; deg <= 90; deg += 0.25) {
      const double t = (base[c] + deg) * 3.14159265358979 / 180.0, ux = std::cos(t), uy = std::sin(t);
      probe(cx[c] + r * ux, cy[c] + r * uy, -ux, -uy);
    }
  return worst;
}

// XS-19: every outline pill / outline button uses the shared 2 px stroke (55802fa had thinned the
// Settings rows to 1 px) and that stroke draws without gaps at 1:1, corners included.
static void test_outline_strokes_are_two_px_and_solid() {
  TEST_ASSERT_EQUAL(2, theme::kOutlineWidth);
  ui::g.m = {};
  ui::g.n = {};
  build(ui::Scr::Home);
  lv_obj_t* pill = ui::outlinePill(ui::g_screen, "", theme::muted(), 254, theme::kMinTouch, nullptr, nullptr);
  lv_obj_align(pill, LV_ALIGN_CENTER, 0, 40);
  lv_obj_t* hold = ui::holdButton(ui::g_screen, "", 1000, [](void*) {}, nullptr);
  lv_obj_align(hold, LV_ALIGN_CENTER, 0, -60);
  for (lv_obj_t* o : {pill, hold}) {
    TEST_ASSERT_EQUAL(theme::kOutlineWidth, int(lv_obj_get_style_border_width(o, LV_PART_MAIN)));
    char msg[64];
    const double cov = outlineCoverage(o);
    std::snprintf(msg, sizeof msg, "2 px outline coverage %.2f", cov);
    TEST_ASSERT_TRUE_MESSAGE(cov >= 0.6, msg);
  }
  lv_obj_del(hold);
  lv_obj_del(pill);
  // Settings rows (55802fa forced these to 1 px), category tiles and recipe-list cards: every
  // fully outlined rounded object is 2 px; the ones wholly on the panel are gap-free.
  for (ui::Scr s : {ui::Scr::Settings, ui::Scr::Categories, ui::Scr::Recipes}) {
    build(s);
    std::vector<lv_obj_t*> outlined;
    std::vector<lv_obj_t*> stack{ui::g_screen};
    while (!stack.empty()) {
      lv_obj_t* o = stack.back();
      stack.pop_back();
      for (uint32_t i = 0; i < lv_obj_get_child_cnt(o); ++i) stack.push_back(lv_obj_get_child(o, i));
      if (lv_obj_has_flag(o, LV_OBJ_FLAG_HIDDEN) || lv_obj_get_style_border_width(o, LV_PART_MAIN) == 0 ||
          lv_obj_get_style_border_side(o, LV_PART_MAIN) != LV_BORDER_SIDE_FULL ||
          lv_obj_get_style_radius(o, LV_PART_MAIN) == 0)
        continue;
      outlined.push_back(o);
    }
    TEST_ASSERT_TRUE_MESSAGE(s == ui::Scr::Recipes || outlined.size() >= 5, kNames[int(s)]);
    int probed = 0;
    for (lv_obj_t* o : outlined) {
      TEST_ASSERT_EQUAL_MESSAGE(2, int(lv_obj_get_style_border_width(o, LV_PART_MAIN)), kNames[int(s)]);
      lv_area_t a;
      lv_obj_get_coords(o, &a);
      bool onPanel = a.x1 >= 4 && a.y1 >= 4 && a.x2 < 476 && a.y2 < 476;
      for (int x : {int(a.x1), int(a.x2)})
        for (int y : {int(a.y1), int(a.y2)}) onPanel = onPanel && std::hypot(x - 240.0, y - 240.0) <= 236.0;
      if (!onPanel || lv_obj_get_style_border_opa(o, LV_PART_MAIN) < LV_OPA_COVER) continue;
      char msg[64];
      const double cov = outlineCoverage(o);
      std::snprintf(msg, sizeof msg, "%s outline coverage %.2f", kNames[int(s)], cov);
      TEST_ASSERT_TRUE_MESSAGE(cov >= 0.6, msg);
      ++probed;
    }
    TEST_ASSERT_TRUE_MESSAGE(s == ui::Scr::Recipes || probed >= 2, kNames[int(s)]);
  }
}

static void test_settings_pages_navigation_and_render() {
  using ui::Scr;
  const struct {
    Scr screen;
    const char* en;
    const char* ko;
    const char* file;
  } pages[] = {
      {Scr::SettingsMachine, "MACHINE", "머신", "settings_machine"},
      {Scr::SettingsNetwork, "NETWORK & ACCOUNT", "네트워크·계정", "settings_network"},
      {Scr::SettingsDisplay, "DISPLAY", "화면", "settings_display"},
      {Scr::SettingsUpdate, "UPDATES", "업데이트", "settings_update"},
      {Scr::SettingsMore, "MORE", "기타", "settings_more"},
  };
  ui::g.m = {};
  ui::g.m.link = LinkUi::Ready;
  ui::g.n = {};
  for (auto lang : {i18n::Lang::Ko, i18n::Lang::En}) {
    g_lang = lang;
    const bool ko = lang == i18n::Lang::Ko;
    const char* suffix = ko ? "_ko" : "_en";
    build(Scr::Settings);
    const char* settingsTitle = ko ? "설정" : "SETTINGS";
    checkLastListRow(checkListPageLayout(settingsTitle), settingsTitle);
    dump((std::string("settings") + suffix).c_str());
    for (const auto& page : pages) {
      const char* title = ko ? page.ko : page.en;
      lv_obj_t* rowLabel = labelObj(ui::g_screen, title);
      TEST_ASSERT_NOT_NULL_MESSAGE(rowLabel, title);
      lv_area_t bounds;
      auto* button = lv_obj_get_parent(rowLabel);
      TEST_ASSERT_EQUAL_INT_MESSAGE(2, lv_obj_get_style_border_width(button, LV_PART_MAIN), title);
      lv_obj_get_coords(button, &bounds);
      for (int x : {int(bounds.x1), int(bounds.x2)})
        for (int y : {int(bounds.y1), int(bounds.y2)})
          TEST_ASSERT_TRUE_MESSAGE(std::hypot(x - 240.0, y - 240.0) <= 234.0, title);
      const size_t nav = ui::g_nav.size();
      tapAt(240, (bounds.y1 + bounds.y2) / 2);
      TEST_ASSERT_EQUAL(nav + 1, ui::g_nav.size());
      TEST_ASSERT_EQUAL(int(page.screen), int(ui::g_nav.back()));
      build(page.screen);
      auto* list = checkListPageLayout(title);
      dump((std::string(page.file) + suffix).c_str());
      if (page.screen == Scr::SettingsMachine) {
        auto* info = labelObj(ui::g_screen, ko ? "정보" : "Machine info");
        TEST_ASSERT_NOT_NULL(info);
        lv_obj_get_coords(lv_obj_get_parent(info), &bounds);
        const auto commands = g_mcmds.size();
        tapAt(240, (bounds.y1 + bounds.y2) / 2);
        TEST_ASSERT_EQUAL(int(Scr::Status), int(ui::g_nav.back()));
        build(Scr::Status);
        TEST_ASSERT_NOT_NULL(labelObj(ui::g_screen, ko ? "머신 상태" : "MACHINE STATUS"));
        TEST_ASSERT_EQUAL(commands, g_mcmds.size());
        build(page.screen);
        list = checkListPageLayout(title);
      }
      int backs = ui::g_backs;
      tapAt(16, 240);
      TEST_ASSERT_EQUAL(backs + 1, ui::g_backs);
      swipeBack();
      TEST_ASSERT_EQUAL_MESSAGE(backs + 2, ui::g_backs, title);
      if (page.screen == Scr::SettingsMore)
        TEST_ASSERT_GREATER_THAN(0, lv_obj_get_scroll_bottom(list));
      checkLastListRow(list, title);
      if (ko && page.screen == Scr::SettingsMore) dump("settings_more_scrolled_ko");
      build(Scr::Settings);
    }
  }
}

static void test_machine_status_list_layout() {
  ui::g.m = {};
  ui::g.m.link = LinkUi::Ready;
  ui::g.m.info.valid = true;
  for (auto lang : {i18n::Lang::Ko, i18n::Lang::En}) {
    g_lang = lang;
    const char* title = i18n::tr("MACHINE STATUS");
    build(ui::Scr::Status);
    auto* list = checkListPageLayout(title);
    TEST_ASSERT_GREATER_THAN(0, lv_obj_get_scroll_bottom(list));
    checkLastListRow(list, title);
  }
  ui::g.m = {};
  g_lang = i18n::Lang::Ko;
}

static void pressLabel(const char* label, unsigned duration) {
  auto* item = labelObj(ui::g_screen, i18n::tr(label));
  TEST_ASSERT_NOT_NULL_MESSAGE(item, label);
  showInList(item);
  lv_area_t a;
  lv_obj_get_coords(item, &a);
  lv_indev_data_t d{};
  d.point = {lv_coord_t((a.x1 + a.x2) / 2), lv_coord_t((a.y1 + a.y2) / 2)};
  d.state = LV_INDEV_STATE_PRESSED;
  for (unsigned t = 0; t < duration; t += 30) {
    s_touch.push_back(d);
    advance(30);
  }
  s_touch.clear();
  advance(80);
}

static void test_settings_existing_controls() {
  using ui::Scr;
  const auto has = [](const char* en) {
    TEST_ASSERT_TRUE_MESSAGE(labelIs(ui::g_screen, i18n::tr(en)), en);
  };
  const auto click = [](const char* en) {
    TEST_ASSERT_TRUE_MESSAGE(clickRowShowing(ui::g_screen, i18n::tr(en)), en);
  };
  const auto net = [&](const char* en, NetCmdType cmd) {
    g_net.clear();
    click(en);
    TEST_ASSERT_EQUAL(1, g_net.size());
    TEST_ASSERT_EQUAL(int(cmd), int(g_net.back().first));
  };
  for (auto lang : {i18n::Lang::Ko, i18n::Lang::En}) {
    g_lang = lang;
    ui::g.m = {};
    ui::g.n = {};
    ui::g.n.haveWifiCreds = true;
    ui::g.n.loggedIn = true;
    std::strcpy(ui::g.n.emailMasked, "Demo account");
    build(Scr::SettingsNetwork);
    for (const auto* name : {"WI-FI", "XBLOOM ACCOUNT", "FORGET WI-FI", "LOG OUT", "WEB SETUP", "Demo account"}) has(name);
    click("SET UP WITH PHONE");
    TEST_ASSERT_EQUAL(int(Scr::Setup), int(ui::g_nav.back()));
    click("USE KEYBOARD");
    TEST_ASSERT_EQUAL(int(Scr::Keyboard), int(ui::g_nav.back()));
    net("SYNC NOW", NetCmdType::SyncRecipes);
    net("ON", NetCmdType::WebSetup);
    net("OFF", NetCmdType::WebSetupOff);
    for (const auto& hold : {std::pair{"FORGET WI-FI", NetCmdType::ForgetWifi}, std::pair{"LOG OUT", NetCmdType::Logout}}) {
      g_net.clear();
      pressLabel(hold.first, 1650);
      TEST_ASSERT_EQUAL(1, g_net.size());
      TEST_ASSERT_EQUAL(int(hold.second), int(g_net.back().first));
    }

    build(Scr::SettingsDisplay);
    for (const auto* name : {"BRIGHTNESS", "STANDBY BRIGHTNESS", "SCREEN OFF AFTER", "LANGUAGE", "AUTO", "ENGLISH", "한국어"}) has(name);
    auto values = settings::Ui{};
    values.brightLevel = 3;
    settings::setUi(values);
    click("+");
    TEST_ASSERT_EQUAL_UINT8(4, settings::ui().brightLevel);
    click("-");
    TEST_ASSERT_EQUAL_UINT8(3, settings::ui().brightLevel);
    click("ENGLISH");
    TEST_ASSERT_EQUAL(int(i18n::Pref::En), int(g_pref));
    advance(50);
    click("한국어");
    TEST_ASSERT_EQUAL(int(i18n::Pref::Ko), int(g_pref));
    advance(50);
    click("AUTO");
    TEST_ASSERT_EQUAL(int(i18n::Pref::Auto), int(g_pref));
    advance(50);

    build(Scr::SettingsUpdate);
    has("Check for update");
    click("OPEN UPDATE WINDOW");
    TEST_ASSERT_EQUAL(int(Scr::Ota), int(ui::g_nav.back()));

    build(Scr::SettingsMore);
    for (const auto* name : {"FORGET / RE-PAIR", "SHOW ORIGINAL-MODEL RECIPES (VIEW ONLY)",
                             "FORGET EVERYTHING", "ABOUT", "Touch controller: native"}) has(name);
    g_mcmds.clear();
    pressLabel("FORGET / RE-PAIR", 300);
    TEST_ASSERT_EQUAL(0, countCmd(MachineCmdType::Forget));
    pressLabel("FORGET / RE-PAIR", 1650);
    TEST_ASSERT_EQUAL(1, countCmd(MachineCmdType::Forget));
    g_net.clear();
    pressLabel("FORGET EVERYTHING", 1650);
    TEST_ASSERT_TRUE(g_net.empty());
    pressLabel("FORGET EVERYTHING", 3150);
    TEST_ASSERT_EQUAL(1, g_net.size());
    TEST_ASSERT_EQUAL(int(NetCmdType::ForgetAll), int(g_net.back().first));
    click("ON");
    TEST_ASSERT_TRUE(settings::ui().showOriginal);
    s_batteryDisconnect = true;
    build(Scr::SettingsMore);
    has("NO-BATTERY MODE (USB ONLY)");
    click("OFF");
    TEST_ASSERT_FALSE(settings::ui().noBattery);
    s_batteryDisconnect = false;
  }
}

static void test_release_update_settings_and_confirmation() {
  ui::g.m = {};
  ui::g.n = {};
  ui::g.n.haveWifiCreds = true;
  for (auto lang : {i18n::Lang::Ko, i18n::Lang::En}) {
    const bool ko = lang == i18n::Lang::Ko;
    g_lang = lang;
    g_net.clear();
    ui::g_nav.clear();
    build(ui::Scr::SettingsUpdate);
    TEST_ASSERT_TRUE(clickRowShowing(ui::g_screen, ko ? "업데이트 확인" : "Check for update"));
    TEST_ASSERT_EQUAL(1, g_net.size());
    TEST_ASSERT_EQUAL(int(NetCmdType::UpdateCheck), int(g_net.back().first));
    TEST_ASSERT_EQUAL(int(ui::Scr::Update), int(ui::g_nav.back()));
    const auto id = upd::ticket.latest();
    TEST_ASSERT_EQUAL(id, std::strtoul(g_net.back().second.c_str(), nullptr, 10));
    build(ui::Scr::Update);
    TEST_ASSERT_TRUE(labelIs(ui::g_screen, ko ? "업데이트 확인 중" : "Checking for update"));
    if (ko) dump("github_update_check");

    const auto ready = [&] {
      ui::g.n.updateTicket = upd::ticket.latest();
      ui::g.n.updateState = uint8_t(upd::State::Ready);
      ui::g.n.updateSize = 4555712;
      ui::g.n.updateUnordered = true;
      std::strcpy(ui::g.n.updateTag, "v0.2.0");
      ui::ops(ui::Scr::Update).update();
    };
    ready();
    TEST_ASSERT_TRUE(labelIs(ui::g_screen, ko ? "새 버전이 있어요" : "Update available"));
    TEST_ASSERT_TRUE(labelIs(ui::g_screen, ko ? "현재 dev → 새 v0.2.0" : "Current dev → New v0.2.0"));
    TEST_ASSERT_TRUE(labelIs(ui::g_screen, ko ? "4449 KiB · 비교할 수 없는 빌드" : "4449 KiB · Unversioned build"));
    if (ko) dump("github_update_confirm");
    const int backs = ui::g_backs;
    TEST_ASSERT_TRUE(clickRowShowing(ui::g_screen, ko ? "취소" : "Cancel"));
    TEST_ASSERT_EQUAL(backs + 1, ui::g_backs);
    TEST_ASSERT_FALSE(upd::ticket.pending(id));
    TEST_ASSERT_EQUAL(1, g_net.size());

    build(ui::Scr::SettingsUpdate);
    TEST_ASSERT_TRUE(clickRowShowing(ui::g_screen, ko ? "업데이트 확인" : "Check for update"));
    build(ui::Scr::Update);
    ready();
    TEST_ASSERT_TRUE(clickRowShowing(ui::g_screen, ko ? "업데이트" : "Update"));
    TEST_ASSERT_EQUAL(3, g_net.size());
    TEST_ASSERT_EQUAL(int(NetCmdType::UpdateConfirm), int(g_net.back().first));
    TEST_ASSERT_EQUAL(upd::ticket.latest(), std::strtoul(g_net.back().second.c_str(), nullptr, 10));
    ui::g.n.updateState = uint8_t(upd::State::Failed);
    std::strcpy(ui::g.n.updateMsg, "Update checksum mismatch");
    ui::ops(ui::Scr::Update).update();
    TEST_ASSERT_TRUE(labelIs(ui::g_screen, ko ? "파일 검증에 실패했어요" : "Update checksum mismatch"));
    TEST_ASSERT_TRUE(clickRowShowing(ui::g_screen, ko ? "다시 시도" : "Try again"));
    TEST_ASSERT_EQUAL(int(NetCmdType::UpdateCheck), int(g_net.back().first));
    ui::ops(ui::Scr::Update).leave();
  }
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
  s_indev = lv_indev_drv_register(&id);
  theme::apply();
  UNITY_BEGIN();
  RUN_TEST(test_every_screen);
  RUN_TEST(test_rim_flush_geometry);
  RUN_TEST(test_chevron_clear_of_rim);
  RUN_TEST(test_brew_rim_dump);
  RUN_TEST(test_back_cancels_armed_screens);
  RUN_TEST(test_user_disconnect_screens);
  RUN_TEST(test_outline_strokes_are_two_px_and_solid);
  RUN_TEST(test_settings_pages_navigation_and_render);
  RUN_TEST(test_machine_status_list_layout);
  RUN_TEST(test_settings_existing_controls);
  RUN_TEST(test_release_update_settings_and_confirmation);
  return UNITY_END();
}
