// Boot, Home, Machine status and Settings screens (PLAN.md §7).
#include <Arduino.h>
#include <stdio.h>
#include <time.h>

#include "lvgl_port.h"
#include "app/settings.h"
#include "board.h"
#include "machine/machine_task.h"
#include "net/recipe_store.h"
#include "i18n.h"
#include "ui.h"
#include "xb_codes.h"
#include "xc_forms.h"

namespace ui {

// ======================================================================== Boot
namespace boot {
lv_obj_t *s_ring, *s_step;
void build(lv_obj_t* scr) {
  s_ring = dotRing(scr, 24);
  lv_obj_t* mark = dotIcon(scr, Icon::Bloom, 6, theme::text());  // our own 9x9 mark — not the xBloom logo
  lv_obj_align(mark, LV_ALIGN_CENTER, 0, -60);
  lv_obj_t* w = label(scr, "XBLOOM-SCREEN", theme::dotoValue(), theme::text());
  lv_obj_align(w, LV_ALIGN_CENTER, 0, 20);
  s_step = micro(scr, "DISPLAY", theme::dim());
  lv_obj_align(s_step, LV_ALIGN_CENTER, 0, 70);
  lv_obj_t* foot = label(scr, "unofficial - not affiliated with xBloom", theme::sans20(), theme::dim());
  lv_obj_align(foot, LV_ALIGN_CENTER, 0, 130);
}
}  // namespace boot

void bootStep(int step, const char* lbl) {
  if (!boot::s_ring) return;
  dotRingSet(boot::s_ring, step / 4.0f, theme::text());
  setText(boot::s_step, lbl);
  lv_timer_handler();
}

// ======================================================================== Home
namespace homes {
lv_obj_t *s_ring, *s_icon, *s_word, *s_sub, *s_wifi, *s_user, *s_batt, *s_banner, *s_bannerLbl;

void toRecipes(lv_event_t*) { go(Scr::Categories); }
// Swipe hints: on each edge a large chevron with three small ones stepping out towards the bezel,
// all pointing outward (left edge: left, right edge: right), thin round-capped lines in the
// secondary text colour. Until the user has swiped home once (NVS "swipe_seen") a light wave runs
// through them, large inner one first, then each small one in turn towards the edge (like "slide to
// unlock"): per-chevron line-opacity animations with staggered delays, nothing moves. A few waves on
// the first home screen after boot, again after 8 s idle on home with the display fully on. Each
// frame invalidates only the touched chevrons (<= 18x34 px each), never the screen. After the first
// real swipe they stay as a faint, static row. No home-content peek: it would fight the gesture.
constexpr int kChevrons = 4;                       // [0] large inner .. [3] smallest, at the edge
constexpr uint32_t kWaveStepMs = 120;              // light moves one chevron outward per step
constexpr uint32_t kWaveUpMs = 220, kWaveDownMs = 420, kWaveGapMs = 900;  // per chevron, per wave
constexpr lv_opa_t kOpaRest = LV_OPA_50, kOpaPeak = LV_OPA_COVER, kOpaSeen = LV_OPA_30;
constexpr uint32_t kHintIdleMs = 8000;
lv_obj_t* s_chev[2][kChevrons];  // [0] left edge, [1] right edge; null when this home is gone
bool s_bootHintPlayed = false;
int8_t s_swipeSeen = -1;  // -1 not read yet; NVS read once per boot
uint32_t s_hintEnd = 0;   // millis() when the last wave series ends (idle replays are spaced from it)

bool swipeSeen() {
  if (s_swipeSeen < 0) s_swipeSeen = settings::swipeSeen() ? 1 : 0;
  return s_swipeSeen > 0;
}
void chevOpa(void* o, int32_t v) { lv_obj_set_style_line_opa(static_cast<lv_obj_t*>(o), lv_opa_t(v), 0); }
bool hintBuilt() { return s_chev[0][0] && s_chev[1][0]; }
bool hintRunning() {
  for (auto& side : s_chev)
    for (lv_obj_t* c : side)
      if (c && lv_anim_get(c, chevOpa)) return true;
  return false;
}
// Stops every wave and leaves the row at `opa` (rest while unseen, faint once seen).
void hintStop(lv_opa_t opa) {
  for (auto& side : s_chev)
    for (lv_obj_t* c : side)
      if (c) {
        lv_anim_del(c, chevOpa);
        chevOpa(c, opa);
      }
}
void hintPlay(uint16_t waves, uint32_t delayMs) {
  if (!hintBuilt() || swipeSeen()) return;
  hintStop(kOpaRest);
  // same up / down / gap for every chevron: the stagger set by the start delay holds every wave
  for (auto& side : s_chev)
    for (int i = 0; i < kChevrons; ++i) {
      lv_anim_t a;
      lv_anim_init(&a);
      lv_anim_set_var(&a, side[i]);
      lv_anim_set_exec_cb(&a, chevOpa);
      lv_anim_set_values(&a, kOpaRest, kOpaPeak);
      lv_anim_set_time(&a, kWaveUpMs);
      lv_anim_set_playback_time(&a, kWaveDownMs);
      lv_anim_set_repeat_count(&a, waves);
      lv_anim_set_repeat_delay(&a, kWaveGapMs);
      lv_anim_set_delay(&a, delayMs + i * kWaveStepMs);
      lv_anim_set_path_cb(&a, lv_anim_path_ease_in_out);
      lv_anim_start(&a);
    }
  s_hintEnd = millis() + delayMs + (kChevrons - 1) * kWaveStepMs +
              waves * (kWaveUpMs + kWaveDownMs + kWaveGapMs);
}
// Idle replay (home update tick): >= 8 s without input and since the last waves ended, only while
// the display is fully on (no redraws for a dimmed / sleeping panel).
void hintIdle() {
  if (!hintBuilt() || swipeSeen() || hintRunning()) return;
  const uint32_t now = millis();
  const uint32_t idle = now - hal::lastInputMs();
  if (idle < kHintIdleMs || int32_t(now - s_hintEnd) < int32_t(kHintIdleMs)) return;
  if (dispcfg::powerFor(idle, settings::ui().screenOffS, false) != dispcfg::Power::Active) return;
  hintPlay(3, 0);
}

// Swipe left = recipes (the page to the right), swipe right = machine status. The first real
// swipe retires the shimmer for good (one NVS write); the faint static row stays.
void swipe(lv_event_t*) {
  const lv_dir_t d = lv_indev_get_gesture_dir(lv_indev_get_act());
  if (d != LV_DIR_LEFT && d != LV_DIR_RIGHT) return;
  if (!swipeSeen()) {
    s_swipeSeen = 1;
    settings::setSwipeSeen();
    Serial.printf("[ui] swipe_seen set: home swipe shimmer retired\n");
  }
  hintStop(kOpaSeen);
  go(d == LV_DIR_LEFT ? Scr::Categories : Scr::Status);
}

// One side: large chevron 14x30 (4 px line) inward, then 8x18 small ones (3 px line) every 15 px
// out to x = 22 from the panel edge - at mid-height that is r <= ~218, inside the bezel ring.
void hint(lv_obj_t* scr, bool right) {
  static const lv_point_t kBigL[3] = {{12, 2}, {2, 15}, {12, 28}};
  static const lv_point_t kBigR[3] = {{2, 2}, {12, 15}, {2, 28}};
  static const lv_point_t kSmallL[3] = {{7, 2}, {2, 9}, {7, 16}};
  static const lv_point_t kSmallR[3] = {{2, 2}, {7, 9}, {2, 16}};
  constexpr int kY = -10;                            // mid-height, clear of the top chord / RECIPES
  constexpr int kEdge = 22, kStep = 15, kBigGap = 18;  // outermost small at kEdge from the panel edge
  const lv_opa_t opa = swipeSeen() ? kOpaSeen : kOpaRest;
  for (int i = 0; i < kChevrons; ++i) {
    const bool big = i == 0;
    lv_obj_t* l = lv_line_create(scr);
    lv_line_set_points(l, big ? (right ? kBigR : kBigL) : (right ? kSmallR : kSmallL), 3);
    lv_obj_set_size(l, big ? 14 : 10, big ? 30 : 18);
    lv_obj_set_style_line_width(l, big ? 4 : 3, 0);
    lv_obj_set_style_line_rounded(l, true, 0);
    lv_obj_set_style_line_color(l, theme::dim(), 0);
    lv_obj_set_style_line_opa(l, opa, 0);
    lv_obj_clear_flag(l, LV_OBJ_FLAG_CLICKABLE);
    // distance of this chevron's outer side from the panel edge
    const int x = big ? kEdge + (kChevrons - 2) * kStep + kBigGap : kEdge + (kChevrons - 1 - i) * kStep;
    lv_obj_align(l, right ? LV_ALIGN_RIGHT_MID : LV_ALIGN_LEFT_MID, right ? -x : x, kY);
    s_chev[right][i] = l;
    // forget the row only if it is still ours (a newer home may already be built while this one
    // fades out); with any chevron gone, every wave stops
    lv_obj_add_event_cb(l, [](lv_event_t* e) {
      lv_obj_t* t = lv_event_get_target(e);
      bool ours = false;
      for (auto& side : s_chev)
        for (lv_obj_t* c : side) ours = ours || c == t;
      if (!ours) return;
      for (auto& side : s_chev)
        for (lv_obj_t*& c : side) {
          if (c) lv_anim_del(c, chevOpa);
          c = nullptr;
        }
    }, LV_EVENT_DELETE, nullptr);
  }
}
void toStatus(lv_event_t*) { go(Scr::Status); }
void toSettings(lv_event_t*) { go(Scr::Settings); }
void reconnect(lv_event_t*) {
  postMachine(MachineCmdType::Connect);
  toast("Reconnecting...");
}
void banner(lv_event_t*) {
  if (g.m.brew.active) go(Scr::Brew);
  else if (g.m.load != xb::LoadState::None) go(Scr::Approve);
}

void build(lv_obj_t* scr) {
  s_ring = stateRing(scr, theme::line(), 3);
  // top chord: Wi-Fi · account · battery
  lv_obj_t* top = box(scr, 200, 40);
  lv_obj_align(top, LV_ALIGN_CENTER, 0, -165);
  lv_obj_set_flex_flow(top, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(top, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_column(top, 22, 0);
  s_wifi = dotIcon(top, Icon::Wifi, 4, theme::muted());
  s_user = dotIcon(top, Icon::User, 4, theme::muted());
  s_batt = dotIcon(top, Icon::Battery, 4, theme::muted());
  // centre: link glyph, state word, model/mode
  lv_obj_t* centre = box(scr, theme::scale(300), 200);
  lv_obj_align(centre, LV_ALIGN_CENTER, 0, -35);
  lv_obj_add_flag(centre, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(centre, reconnect, LV_EVENT_LONG_PRESSED, nullptr);
  s_icon = dotIcon(centre, Icon::Machine, 6, theme::warn());
  lv_obj_align(s_icon, LV_ALIGN_TOP_MID, 0, 10);
  s_word = label(centre, "", theme::dotoValue(), theme::text());
  lv_obj_align(s_word, LV_ALIGN_TOP_MID, 0, 80);
  s_sub = label(centre, "", theme::sans20(), theme::dim());
  lv_obj_align(s_sub, LV_ALIGN_TOP_MID, 0, 125);
  // banner for an armed / running brew
  s_banner = outlinePill(scr, "", theme::success(), theme::scale(260), theme::kMinTouch, banner, nullptr);
  s_bannerLbl = lv_obj_get_child(s_banner, 0);
  lv_obj_align(s_banner, LV_ALIGN_CENTER, 0, 44);
  // swipe hints at the left / right edges
  hint(scr, false);
  hint(scr, true);
  s_hintEnd = millis();  // idle replays count from (re)entering home
  if (!s_bootHintPlayed && !swipeSeen()) hintPlay(4, 600);  // first home after boot
  s_bootHintPlayed = true;
  lv_obj_add_event_cb(scr, swipe, LV_EVENT_GESTURE, nullptr);
  setHidden(s_banner, true);
  // bottom chord: RECIPES (primary) + status + settings
  // RECIPES sits above the two round buttons with a clear gap (no overlap on the round panel).
  lv_obj_t* p = pill(scr, "RECIPES", theme::text(), theme::onAccent(), 220, 64, toRecipes, nullptr);
  lv_obj_align(p, LV_ALIGN_CENTER, 0, 110);
  lv_obj_t* st = lv_btn_create(scr);
  lv_obj_set_size(st, theme::kMinTouch, theme::kMinTouch);
  lv_obj_set_style_radius(st, LV_RADIUS_CIRCLE, 0);
  setBgColor(st, theme::raised());
  lv_obj_align(st, LV_ALIGN_CENTER, -40, 190);
  lv_obj_add_event_cb(st, toStatus, LV_EVENT_CLICKED, nullptr);
  lv_obj_center(dotIcon(st, Icon::Status, 4, theme::text()));
  lv_obj_t* se = lv_btn_create(scr);
  lv_obj_set_size(se, theme::kMinTouch, theme::kMinTouch);
  lv_obj_set_style_radius(se, LV_RADIUS_CIRCLE, 0);
  setBgColor(se, theme::raised());
  lv_obj_align(se, LV_ALIGN_CENTER, 40, 190);
  lv_obj_add_event_cb(se, toSettings, LV_EVENT_CLICKED, nullptr);
  lv_obj_center(dotIcon(se, Icon::Settings, 4, theme::text()));
}

void update() {
  hintIdle();
  lv_color_t c = theme::warn();
  switch (g.m.link) {
    case LinkUi::Ready: c = theme::success(); break;
    case LinkUi::NotFound: c = theme::dangerFaint(); break;
    case LinkUi::Unsupported:
    case LinkUi::NoStatus: c = theme::danger(); break;
    case LinkUi::Off: c = theme::muted(); break;
    default: break;
  }
  dotIconSet(s_icon, Icon::Machine, c);
  const bool active = g.m.brew.active || g.m.load != xb::LoadState::None;
  stateRingSet(s_ring, active ? theme::success() : (g.m.link == LinkUi::Ready ? theme::line() : c));
  setText(s_word, g.m.stateKnown && g.m.state == xb::ST_NO_WATER ? "NO WATER" : stateWord());
  char sub[64] = "";
  if (g.m.info.valid) {
    snprintf(sub, sizeof sub, "%s  %s", g.m.info.model[0] ? g.m.info.model : "Studio",
             g.m.info.mode == xb::Mode::Easy ? i18n::tr("Auto mode") : g.m.info.mode == xb::Mode::Pro ? i18n::tr("Pro mode") : "");
  } else if (g.m.link == LinkUi::NotFound) {
    snprintf(sub, sizeof sub, "Close the xBloom app on your phone");
  }
  setText(s_sub, sub);
  dotIconSet(s_wifi, Icon::Wifi, g.n.wifi == WifiUi::Up || g.n.wifi == WifiUi::Portal ? theme::text()
                                 : g.n.haveWifiCreds ? theme::dim() : theme::muted());
  dotIconSet(s_user, Icon::User, g.n.loggedIn ? (g.n.sessionSuspect ? theme::warn() : theme::text()) : theme::muted());
  const hal::PowerStatus ps = hal::powerStatus(/*sampleBattery=*/false);
  lv_color_t battery = theme::muted();
  if (ps.present && ps.vbusKnown && ps.battMv) battery = ps.battMv > 3500 ? theme::text() : theme::warn();
  dotIconSet(s_batt, Icon::Battery, battery);
  if (g.m.brew.active) {
    setText(s_bannerLbl, "BREWING  >");
    setHidden(s_banner, false);
  } else if (g.m.load == xb::LoadState::Armed) {
    setText(s_bannerLbl, "APPROVE ON MACHINE  >");
    setHidden(s_banner, false);
  } else if (g.m.load == xb::LoadState::Ambiguous) {
    setText(s_bannerLbl, "CHECK THE MACHINE  >");
    setHidden(s_banner, false);
  } else {
    setHidden(s_banner, true);
  }
}
}  // namespace homes

// ======================================================================== Status
namespace status {
lv_obj_t* s_list;
lv_obj_t* s_arc;
uint32_t s_built = 0;

void row(const char* k, const char* v, lv_color_t c) {
  lv_obj_t* r = box(s_list, theme::scale(320), LV_SIZE_CONTENT);
  lv_obj_set_style_pad_ver(r, 8, 0);
  lv_obj_set_style_border_side(r, LV_BORDER_SIDE_BOTTOM, 0);
  lv_obj_set_style_border_width(r, 1, 0);
  lv_obj_set_style_border_color(r, theme::line(), 0);
  lv_obj_t* kl = micro(r, k, theme::dim());
  lv_obj_align(kl, LV_ALIGN_LEFT_MID, 0, 0);
  lv_obj_t* vl = label(r, v, theme::sans20(), c);
  lv_obj_set_width(vl, 190);
  lv_label_set_long_mode(vl, LV_LABEL_LONG_WRAP);
  lv_obj_set_style_text_align(vl, LV_TEXT_ALIGN_RIGHT, 0);
  lv_obj_align(vl, LV_ALIGN_RIGHT_MID, 0, 0);
}

void refresh(lv_event_t*) {
  postMachine(MachineCmdType::RefreshInfo);
  toast("Refreshing (the machine beeps)");
}

void fill() {
  lv_obj_clean(s_list);
  char v[96];
  lv_obj_t* t = micro(s_list, "MACHINE STATUS", theme::text());
  (void)t;
  snprintf(v, sizeof v, "%s  RSSI %d  MTU %u", g.m.link == LinkUi::Ready ? "Ready" : stateWord(), g.m.rssi, g.m.mtu);
  row("LINK", v, g.m.link == LinkUi::Ready ? theme::success() : theme::warn());
  if (g.m.machineName[0]) row("NAME", g.m.machineName, theme::text());
  const char* sn = g.m.stateKnown ? xb::stateName(g.m.state) : nullptr;
  if (g.m.stateKnown && !sn) snprintf(v, sizeof v, "unknown_0x%02X", g.m.state);
  else snprintf(v, sizeof v, "%s", sn ? sn : "UNKNOWN");
  row("STATE", v, theme::text());
  const xb::MachineInfo& mi = g.m.info;
  if (mi.valid) {
    const bool knownFw = strcmp(mi.firmware, "V12.0D.500") == 0;
    snprintf(v, sizeof v, "%s%s", mi.firmware, knownFw ? "" : " (untested firmware)");
    row("FIRMWARE", v, knownFw ? theme::text() : theme::warn());
    row("MODEL", mi.model[0] ? mi.model : "Studio (not reported)", theme::text());
    row("SERIAL", mi.serialMasked, theme::dim());
    row("MODE", mi.mode == xb::Mode::Easy ? "[AUTO]  pro" : mi.mode == xb::Mode::Pro ? "auto  [PRO]" : "unknown",
        theme::text());
    if (mi.tapFeed) row("WATER", "tap feed", theme::text());
    else row("WATER", mi.waterOk == xb::Tri::Yes ? "OK (tank)" : mi.waterOk == xb::Tri::No ? "LOW (tank)" : "unknown",
             mi.waterOk == xb::Tri::No ? theme::warn() : theme::text());
    snprintf(v, sizeof v, "%d", mi.grinderDial);
    row("GRINDER DIAL", v, theme::text());
    snprintf(v, sizeof v, "%s / %s", mi.tempUnit ? "F" : "C", mi.weightUnit ? "oz" : "g");
    row("UNITS", v, theme::text());
    row("INFO", g.m.infoFresh ? "fresh" : "older than 20 s", theme::dim());
  } else {
    row("INFO", "not read yet - tap REFRESH", theme::dim());
  }
  if (g.m.lastFail != xb::LoadFail::None) row("LAST ERROR", xb::loadFailText(g.m.lastFail), theme::danger());
  snprintf(v, sizeof v, "frames %lu  overflow %lu  bad %lu", (unsigned long)g.m.rxFrames, (unsigned long)g.m.rxOverflow,
           (unsigned long)g.m.rxBad);
  row("RX", v, g.m.rxOverflow ? theme::warn() : theme::dim());
  snprintf(v, sizeof v, "sent %lu  refused %lu", (unsigned long)g.m.txSent, (unsigned long)g.m.txRejected);
  row("TX GATE", v, g.m.txRejected ? theme::warn() : theme::dim());
  machine::TxLogEntry tx[8];
  const size_t nt = machine::txLog(tx, 8);
  for (size_t i = 0; i < nt; ++i) {
    snprintf(v, sizeof v, "0x%04X %s", tx[i].code, xb::txResultName(xb::TxResult(tx[i].result)));
    row(i == 0 ? "WRITES" : "", v, tx[i].result == 0 ? theme::dim() : theme::danger());
  }
  machine::RxLogEntry rx[4];
  const size_t nr = machine::rxLog(rx, 4);
  for (size_t i = 0; i < nr; ++i) {
    char hex[40] = "";
    for (int b = 0; b < rx[i].len && b < 8; ++b) snprintf(hex + strlen(hex), sizeof hex - strlen(hex), "%02x", rx[i].bytes[b]);
    snprintf(v, sizeof v, "0x%04X %s", rx[i].code, hex);
    row(i == 0 ? "FRAMES" : "", v, theme::dim());
  }
  lv_obj_t* p = pill(s_list, "REFRESH", theme::text(), theme::onAccent(), 200, 64, refresh, nullptr);
  (void)p;
  lv_obj_t* cap = label(s_list, "reads machine info; the machine beeps", theme::sans20(), theme::dim());
  (void)cap;
  box(s_list, 10, 80);
  lv_obj_update_layout(s_list);
  scrollArcRefresh(s_arc);
}

void build(lv_obj_t* scr) {
  s_list = lv_obj_create(scr);
  lv_obj_add_event_cb(s_list, [](lv_event_t*) { s_list = nullptr; }, LV_EVENT_DELETE, nullptr);
  lv_obj_remove_style_all(s_list);
  lv_obj_set_size(s_list, theme::scale(340), theme::scale(400));
  lv_obj_center(s_list);
  lv_obj_set_flex_flow(s_list, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_flex_align(s_list, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_row(s_list, 4, 0);
  lv_obj_set_style_pad_top(s_list, 40, 0);
  lv_obj_set_scroll_dir(s_list, LV_DIR_VER);
  s_arc = scrollArc(scr, s_list);
  fill();
  s_built = millis();
}

void update() {
  if (millis() - s_built > 3000 && !lv_obj_is_scrolling(s_list) && lv_obj_get_scroll_y(s_list) < 5) {
    fill();
    s_built = millis();
  }
}
void event(const AppEvent& e) {
  if (e.type == AppEvtType::InfoUpdated) {
    fill();
    s_built = millis();
  }
}
}  // namespace status

// ======================================================================== Settings
namespace setts {
lv_obj_t* s_list;
lv_obj_t* s_arc;
// Values the last rebuild rendered; a change (web setup on/off, PIN exchanged or expired, Wi-Fi,
// account) rebuilds in place keeping the scroll position (review #23).
struct Shown {
  bool webSetup, loggedIn, syncing;
  WifiUi wifi;
  char pin[7], ip[16];
} s_shown;
void remember() {
  s_shown.webSetup = g.n.webSetup;
  s_shown.loggedIn = g.n.loggedIn;
  s_shown.syncing = g.n.syncing;
  s_shown.wifi = g.n.wifi;
  strlcpy(s_shown.pin, g.n.webPin, sizeof s_shown.pin);
  strlcpy(s_shown.ip, g.n.staIp, sizeof s_shown.ip);
}
bool changed() {
  return s_shown.webSetup != g.n.webSetup || s_shown.loggedIn != g.n.loggedIn || s_shown.syncing != g.n.syncing ||
         s_shown.wifi != g.n.wifi || strcmp(s_shown.pin, g.n.webPin) || strcmp(s_shown.ip, g.n.staIp);
}

void section(const char* t) {
  lv_obj_t* l = micro(s_list, t, theme::dim());
  lv_obj_set_style_pad_top(l, 16, 0);
}
lv_obj_t* text(const char* t, lv_color_t c) {
  lv_obj_t* l = label(s_list, t, theme::sans20(), c);
  lv_obj_set_width(l, theme::scale(300));
  lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
  lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
  return l;
}

// Segmented pill ([XB-APP] white = selected).
void segmented(const char* const* names, int n, int sel, lv_event_cb_t cb) {
  lv_obj_t* row = box(s_list, theme::scale(320), theme::kMinTouch);
  setBgColor(row, theme::raised());
  lv_obj_set_style_bg_opa(row, LV_OPA_COVER, 0);
  lv_obj_set_style_radius(row, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(row, LV_FLEX_ALIGN_SPACE_EVENLY, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  for (int i = 0; i < n; ++i) {
    lv_obj_t* b = pill(row, names[i], i == sel ? theme::text() : theme::raised(), i == sel ? theme::onAccent() : theme::dim(),
                       theme::scale(300) / n, theme::kMinTouch, cb, reinterpret_cast<void*>(intptr_t(i)));
    (void)b;
  }
}

void rebuild();

// Display steppers: [-] value [+] in one pill row (fits the round panel; no 5- or 6-way segmented
// row). A tap updates the row in place (no rebuild under the finger), applies and persists it.
enum Stepper : int { kStepBright = 0, kStepStandby = 1, kStepTimeout = 2 };
struct StepperUi {
  lv_obj_t* value = nullptr;      // timeout text
  lv_obj_t* bars[dispcfg::kLevels] = {};  // level bars (brightness)
};
StepperUi s_step[3];

void stepperShow(int k) {
  const settings::Ui u = settings::ui();
  StepperUi& st = s_step[k];
  if (k == kStepTimeout) {
    static const char* const kNames[dispcfg::kTimeouts] = {"30 SEC", "1 MIN", "2 MIN", "5 MIN", "10 MIN", "NEVER"};
    if (st.value) setText(st.value, kNames[dispcfg::timeoutIndex(u.screenOffS)]);
    return;
  }
  const int level = k == kStepBright ? u.brightLevel : u.standbyLevel;
  // standby above the active level is clamped when applied: show the effective level
  const int eff = k == kStepStandby && dispcfg::kStandbySteps[dispcfg::clampLevel(level) - 1] > dispcfg::activeSteps(u.brightLevel)
                      ? -1 : level;
  for (int i = 0; i < dispcfg::kLevels; ++i)
    if (st.bars[i]) setBgColor(st.bars[i], i < level ? (eff < 0 ? theme::dim() : theme::text()) : theme::control());
}

void onStep(lv_event_t* e) {
  const intptr_t v = intptr_t(lv_event_get_user_data(e));
  const int k = int(v >> 1), dir = (v & 1) ? 1 : -1;
  settings::Ui u = settings::ui();
  if (k == kStepBright) u.brightLevel = dispcfg::clampLevel(u.brightLevel + dir);
  else if (k == kStepStandby) u.standbyLevel = dispcfg::clampLevel(u.standbyLevel + dir);
  else {
    int i = int(dispcfg::timeoutIndex(u.screenOffS)) + dir;
    i = i < 0 ? 0 : i >= dispcfg::kTimeouts ? dispcfg::kTimeouts - 1 : i;
    u.screenOffS = dispcfg::kTimeoutsS[i];
  }
  settings::setUi(u);
  applyDisplay();
  if (k == kStepStandby) {
    // brief preview of the standby level, then back to the active level on the next tick
    hal::display().setBrightness(dispcfg::standbyBrightness(u.standbyLevel, u.brightLevel));
    lv_timer_t* t = lv_timer_create([](lv_timer_t*) { applyDisplay(); }, 700, nullptr);
    lv_timer_set_repeat_count(t, 1);  // one-shot, deleted by LVGL
  }
  logDisplay("settings");
  for (int i = 0; i < 3; ++i) stepperShow(i);
}

lv_obj_t* stepBtn(lv_obj_t* row, const char* t, int k, int dir) {
  lv_obj_t* b = lv_btn_create(row);
  lv_obj_remove_style_all(b);
  lv_obj_set_size(b, 52, 52);
  lv_obj_set_style_radius(b, LV_RADIUS_CIRCLE, 0);
  setBgColor(b, theme::control());
  lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
  lv_obj_set_style_bg_color(b, theme::muted(), LV_STATE_PRESSED);
  lv_obj_set_ext_click_area(b, 6);
  lv_obj_add_event_cb(b, onStep, LV_EVENT_CLICKED, reinterpret_cast<void*>(intptr_t(k * 2 + (dir > 0 ? 1 : 0))));
  lv_obj_t* l = lv_label_create(b);  // plain ASCII sign, no table lookup
  lv_label_set_text(l, t);
  lv_obj_set_style_text_font(l, theme::sans28(), 0);
  lv_obj_set_style_text_color(l, theme::text(), 0);
  lv_obj_center(l);
  return b;
}

void stepper(int k) {
  lv_obj_t* row = box(s_list, theme::scale(320), theme::kMinTouch);
  setBgColor(row, theme::raised());
  lv_obj_set_style_bg_opa(row, LV_OPA_COVER, 0);
  lv_obj_set_style_radius(row, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_pad_hor(row, 6, 0);
  lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(row, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_clear_flag(row, LV_OBJ_FLAG_CLICKABLE);
  StepperUi& st = s_step[k];
  st = StepperUi();
  stepBtn(row, "-", k, -1);
  if (k == kStepTimeout) {
    st.value = micro(row, "", theme::text());
  } else {
    lv_obj_t* bars = box(row, 5 * 22 + 4 * 8, 24);
    lv_obj_clear_flag(bars, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_flex_flow(bars, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(bars, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_END);
    lv_obj_set_style_pad_column(bars, 8, 0);
    for (int i = 0; i < dispcfg::kLevels; ++i) {
      lv_obj_t* bar = box(bars, 22, 8 + i * 4);  // rising bars: a level meter
      lv_obj_clear_flag(bar, LV_OBJ_FLAG_CLICKABLE);
      lv_obj_set_style_radius(bar, 3, 0);
      lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, 0);
      st.bars[i] = bar;
    }
  }
  stepBtn(row, "+", k, +1);
  stepperShow(k);
}

void onBattery(lv_event_t* e) {
  settings::Ui u = settings::ui();
  const bool disconnected = intptr_t(lv_event_get_user_data(e)) == 1;
  if (!hal::setBatteryDisconnected(disconnected)) {
    toast("No-Battery Mode readback failed");
    return;
  }
  u.noBattery = disconnected;
  settings::setUi(u);
  rebuild();
}
void onOriginal(lv_event_t* e) {
  settings::Ui u = settings::ui();
  u.showOriginal = intptr_t(lv_event_get_user_data(e)) == 1;
  settings::setUi(u);
  rebuild();
}
void onWebSetup(lv_event_t* e) {
  postNet(intptr_t(lv_event_get_user_data(e)) == 1 ? NetCmdType::WebSetup : NetCmdType::WebSetupOff);
}
void relangAsync(void*) { relanguage(); }
void onLang(lv_event_t* e) {
  const intptr_t i = intptr_t(lv_event_get_user_data(e));
  i18n::setPref(i == 1 ? i18n::Pref::En : i == 2 ? i18n::Pref::Ko : i18n::Pref::Auto);
  const bool changedLang = i18n::reevaluate("settings");
  if (changedLang) lv_async_call(relangAsync, nullptr);  // never delete the screen inside its own event
  else lv_async_call([](void*) { if (s_list) rebuild(); }, nullptr);
}
void toSetup(lv_event_t*) { go(Scr::Setup); }
void toKeyboard(lv_event_t*) { go(Scr::Keyboard); }
void sync(lv_event_t*) {
  postNet(NetCmdType::SyncRecipes);
  toast("Syncing...");
}
void logoutFire(void*) {
  postNet(NetCmdType::Logout);
  toast("Logged out");
}
void forgetWifiFire(void*) {
  postNet(NetCmdType::ForgetWifi);
  toast("Wi-Fi forgotten");
}
void forgetMachineFire(void*) {
  postMachine(MachineCmdType::Forget);
  toast("Searching for a machine...");
}
void forgetAllFire(void*) {
  postNet(NetCmdType::ForgetAll);
  toast("Erasing...");
}

void rebuild() {
  remember();
  lv_obj_clean(s_list);
  const settings::Ui u = settings::ui();
  char v[96];
  micro(s_list, "SETTINGS", theme::text());
  section("LANGUAGE");
  {
    // Option labels are shown as-is in both languages (each in its own language).
    static const char* const langs[3] = {"AUTO", "ENGLISH", "\xED\x95\x9C\xEA\xB5\xAD\xEC\x96\xB4"};
    segmented(langs, 3, int(i18n::pref()), onLang);
    snprintf(v, sizeof v, i18n::tr("Auto (region): %s"),
             i18n::lang() == i18n::Lang::Ko ? "\xED\x95\x9C\xEA\xB5\xAD\xEC\x96\xB4" : "English");
    if (i18n::pref() == i18n::Pref::Auto) text(v, theme::dim());
  }
  section("WI-FI");
  snprintf(v, sizeof v, "%s", g.n.wifi == WifiUi::Up ? "connected" : g.n.haveWifiCreds ? "saved (off when idle)" : "not set up");
  text(v, theme::text());
  pill(s_list, "SET UP WITH PHONE", theme::text(), theme::onAccent(), 260, 64, toSetup, nullptr);
  outlinePill(s_list, "USE KEYBOARD", theme::dim(), 260, 64, toKeyboard, nullptr);
  if (g.n.haveWifiCreds) holdButton(s_list, "FORGET WI-FI", 1500, forgetWifiFire, nullptr);
  section("ACCOUNT");
  if (g.n.loggedIn) {
    text(g.n.emailMasked, theme::text());
    if (g.n.sessionSuspect) text("Session may have expired - log in again", theme::warn());
    if (g.n.lastSyncEpoch) {
      time_t t = time_t(g.n.lastSyncEpoch);
      struct tm tm;
      gmtime_r(&t, &tm);
      strftime(v, sizeof v, "last sync %Y-%m-%d %H:%M UTC", &tm);
      text(v, theme::dim());
    }
    if (g.n.lastErrText[0]) text(g.n.lastErrText, theme::danger());
    pill(s_list, g.n.syncing ? "SYNCING..." : "SYNC NOW", theme::text(), theme::onAccent(), 260, 64, sync, nullptr);
    holdButton(s_list, "LOG OUT", 1500, logoutFire, nullptr);
  } else {
    text("Not logged in. Built-in samples, share links and recipe JSON still work.", theme::dim());
  }
  text("Unofficial API. Token stored on this device.", theme::dim());
  section("WEB SETUP (SHARE LINKS, RECIPE JSON)");
  if (g.n.webSetup) {
    // The PIN is not part of the URL: it is typed once on the page and exchanged for a session
    // bound to that phone; after that it is shown as used.
    snprintf(v, sizeof v, "http://%s/  (or xbloom-screen.local)", g.n.staIp);
    text(v, theme::text());
    snprintf(v, sizeof v, "PIN %s", g.n.webPin[0] ? g.n.webPin : "used (one phone unlocked)");
    text(v, theme::text());
  }
  static const char* const onoff[2] = {"OFF", "ON"};
  segmented(onoff, 2, g.n.webSetup ? 1 : 0, onWebSetup);
  section("MACHINE");
  holdButton(s_list, "FORGET / RE-PAIR", 1500, forgetMachineFire, nullptr);
  section("BRIGHTNESS");
  stepper(kStepBright);
  section("STANDBY BRIGHTNESS");
  stepper(kStepStandby);
  section("SCREEN OFF AFTER");
  stepper(kStepTimeout);
  text("Touch wakes the screen; the first touch only wakes it.", theme::dim());
  if (hal::supportsBatteryDisconnect()) {
    section("NO-BATTERY MODE (USB ONLY)");
    segmented(onoff, 2, u.noBattery ? 1 : 0, onBattery);
  }
  section("SHOW ORIGINAL-MODEL RECIPES (VIEW ONLY)");
  segmented(onoff, 2, u.showOriginal ? 1 : 0, onOriginal);
  section("DANGER");
  holdButton(s_list, "FORGET EVERYTHING", 3000, forgetAllFire, nullptr);
  section("ABOUT");
  text("xbloom-screen " XB_VERSION, theme::text());
  snprintf(v, sizeof v, "Touch controller: %s", hal::touchModelName());
  text(v, theme::dim());
  if (!hal::supportsBatteryDisconnect()) {
    const auto power = hal::powerStatus();
    if (power.battMv) {
      snprintf(v, sizeof v, "Battery sense: %u mV (USB affects reading)", unsigned(power.battMv));
      text(v, theme::dim());
    }
  }
  text("Unofficial - not affiliated with xBloom. It never starts a brew: you approve on the machine.", theme::dim());
  text("MIT. LVGL (MIT), NimBLE-Arduino (Apache-2.0), ArduinoJson (MIT), SensorLib (MIT), "
       "xbloom-ble protocol (MIT), Doto + Montserrat + Pretendard fonts (SIL OFL 1.1), Arduino-ESP32 (LGPL-2.1). "
       "See THIRD_PARTY.md.",
       theme::dim());
  box(s_list, 10, 90);
  lv_obj_update_layout(s_list);
  scrollArcRefresh(s_arc);
}

void build(lv_obj_t* scr) {
  s_list = lv_obj_create(scr);
  lv_obj_add_event_cb(s_list, [](lv_event_t*) { s_list = nullptr; }, LV_EVENT_DELETE, nullptr);
  lv_obj_remove_style_all(s_list);
  lv_obj_set_size(s_list, theme::scale(340), theme::scale(420));
  lv_obj_center(s_list);
  lv_obj_set_flex_flow(s_list, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_flex_align(s_list, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_row(s_list, 8, 0);
  lv_obj_set_style_pad_top(s_list, 50, 0);
  lv_obj_set_scroll_dir(s_list, LV_DIR_VER);
  s_arc = scrollArc(scr, s_list);
  rebuild();
}

void rebuildKeepScroll() {
  const lv_coord_t y = lv_obj_get_scroll_y(s_list);
  rebuild();
  lv_obj_update_layout(s_list);
  lv_obj_scroll_to_y(s_list, y, LV_ANIM_OFF);
}

void event(const AppEvent& e) {
  if (e.type == AppEvtType::LoginOk || e.type == AppEvtType::RecipesChanged || e.type == AppEvtType::SyncDone ||
      e.type == AppEvtType::SyncFailed || e.type == AppEvtType::WifiUp || e.type == AppEvtType::WifiDown) {
    if (!lv_obj_is_scrolling(s_list)) rebuildKeepScroll();
  }
}

void update() {
  // A pressed control (e.g. a hold button) is never deleted under the finger.
  lv_indev_t* in = hal::lvglTouchIndev();
  const bool touching = in && in->proc.state == LV_INDEV_STATE_PRESSED;
  if (!touching && !lv_obj_is_scrolling(s_list) && changed()) rebuildKeepScroll();
}
}  // namespace setts

// Exposed to screens_ops.cpp
void bootBuild(lv_obj_t* s) { boot::build(s); }
void homeBuild(lv_obj_t* s) { homes::build(s); }
void homeUpdate() { homes::update(); }
void statusBuild(lv_obj_t* s) { status::build(s); }
void statusUpdate() { status::update(); }
void statusEvent(const AppEvent& e) { status::event(e); }
void settingsBuild(lv_obj_t* s) { setts::build(s); }
void settingsEvent(const AppEvent& e) { setts::event(e); }
void settingsUpdate() { setts::update(); }

}  // namespace ui
