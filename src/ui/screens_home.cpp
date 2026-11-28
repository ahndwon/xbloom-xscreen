#include "update_ui.h"
// Boot, Home, Machine status and Settings screens (PLAN.md §7).
#include <Arduino.h>
#include <stdio.h>
#include <time.h>

#include "lvgl_port.h"
#include "app/settings.h"
#include "app/version.h"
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

lv_obj_t* s_lowWater;

void toRecipes(lv_event_t*) { go(Scr::Categories); }

// ---- pull-down refresh (XS-5): a downward swipe that STARTS in the top band reconnects the
// machine (drop the link if up, scan / connect / 8100 / state). The press is recorded on the
// screen itself: in the top band nothing else is clickable (the icon row and the state ring are
// not), so a press on a button / the centre never arms it. Cue: a small thin spinner at the top.
constexpr int kPullBandPx = 80;          // touch must start above this y
constexpr uint32_t kPullPressMaxMs = 1500;  // and the swipe must follow that press
constexpr uint32_t kCueMinMs = 700, kCueNoAckMs = 3000, kCueMaxMs = 25000;
lv_obj_t* s_spin = nullptr;
int s_pressY = -1;
uint32_t s_pressAt = 0, s_cueAt = 0;
bool s_cueAcked = false;  // the machine task reported the refresh as running

void onPressed(lv_event_t* e) {
  lv_point_t p;
  lv_indev_get_point(lv_indev_get_act(), &p);
  s_pressY = p.y;
  s_pressAt = millis();
  (void)e;
}
void startRefresh() {
  postMachine(MachineCmdType::Refresh);
  s_cueAt = millis();
  s_cueAcked = false;
  if (s_spin) setHidden(s_spin, false);
}

// Swipe left opens Recipes. A downward swipe from the top band refreshes the link.
void swipe(lv_event_t*) {
  const lv_dir_t d = lv_indev_get_gesture_dir(lv_indev_get_act());
  const bool fromTop = s_pressY >= 0 && s_pressY < kPullBandPx && millis() - s_pressAt <= kPullPressMaxMs;
  s_pressY = -1;  // one press arms at most one gesture
  if (d == LV_DIR_LEFT) go(Scr::Categories);
  else if (d == LV_DIR_BOTTOM && fromTop) startRefresh();
}

void toSettings(lv_event_t*) { go(Scr::Settings); }
void reconnect(lv_event_t*) {  // long-press: a user reconnect (also ends an XS-11 pause)
  postMachine(MachineCmdType::UserReconnect);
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
  s_lowWater = box(scr, LV_SIZE_CONTENT, 28);
  lv_obj_align(s_lowWater, LV_ALIGN_TOP_MID, 0, 22);
  lv_obj_clear_flag(s_lowWater, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_set_flex_flow(s_lowWater, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(s_lowWater, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_column(s_lowWater, 6, 0);
  dotIcon(s_lowWater, Icon::Water, 3, theme::warn());
  auto* waterLabel = micro(s_lowWater, "LOW WATER", theme::warn());
  const auto waterMetrics = cardTextMetrics(theme::dotoLabel());
  lv_obj_set_style_pad_top(waterLabel, waterMetrics.padTop, 0);
  lv_obj_set_style_pad_bottom(waterLabel, waterMetrics.padBottom, 0);
  setHidden(s_lowWater, true);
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
  // the left-edge '<' (tap = swipe left, Categories) is attached by load() after this build
  lv_obj_add_event_cb(scr, swipe, LV_EVENT_GESTURE, nullptr);
  lv_obj_add_event_cb(scr, onPressed, LV_EVENT_PRESSED, nullptr);
  // refresh cue: 28 px spinner, 3 px rounded arc in the secondary colour, centred at y 34 (top at
  // r = 220, inside the safe circle; clear of the icon row at y 55..95)
  s_spin = lv_spinner_create(scr, 1000, 70);
  lv_obj_set_size(s_spin, 28, 28);
  lv_obj_align(s_spin, LV_ALIGN_TOP_MID, 0, 20);
  lv_obj_set_style_arc_width(s_spin, 3, LV_PART_MAIN);
  lv_obj_set_style_arc_width(s_spin, 3, LV_PART_INDICATOR);
  lv_obj_set_style_arc_color(s_spin, theme::line(), LV_PART_MAIN);
  lv_obj_set_style_arc_color(s_spin, theme::dim(), LV_PART_INDICATOR);
  lv_obj_set_style_arc_rounded(s_spin, true, LV_PART_INDICATOR);
  lv_obj_set_style_arc_rounded(s_spin, true, LV_PART_MAIN);
  lv_obj_clear_flag(s_spin, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_flag(s_spin, LV_OBJ_FLAG_HIDDEN);
  lv_obj_add_event_cb(s_spin, [](lv_event_t* e) {
    if (lv_event_get_target(e) == s_spin) s_spin = nullptr;
  }, LV_EVENT_DELETE, nullptr);
  s_pressY = -1;
  setHidden(s_banner, true);
  // Centre both controls on the panel's vertical axis.
  lv_obj_t* p = pill(scr, "RECIPES", theme::text(), theme::onAccent(), 220, 64, toRecipes, nullptr);
  lv_obj_align(p, LV_ALIGN_CENTER, 0, 110);
  lv_obj_t* se = lv_btn_create(scr);
  lv_obj_set_size(se, theme::kMinTouch, theme::kMinTouch);
  lv_obj_set_style_radius(se, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_shadow_width(se, 0, 0);
  setBgColor(se, theme::raised());
  lv_obj_align(se, LV_ALIGN_CENTER, 0, 185);
  lv_obj_add_event_cb(se, toSettings, LV_EVENT_CLICKED, nullptr);
  lv_obj_center(dotIcon(se, Icon::Settings, 4, theme::text()));
}

void update() {
  const bool lowWaterState = g.m.stateKnown && g.m.state == xb::ST_NO_WATER;
  const bool lowWater = lowWaterState || g.m.waterLowReported;
  if (lv_obj_has_flag(s_lowWater, LV_OBJ_FLAG_HIDDEN) == lowWater) {
    setHidden(s_lowWater, !lowWater);
    // Leave room for the warning when a pull-down refresh is in progress.
    lv_obj_align(s_spin, LV_ALIGN_TOP_MID, lowWater ? 92 : 0, 20);
  }
  if (s_spin && !lv_obj_has_flag(s_spin, LV_OBJ_FLAG_HIDDEN)) {
    // visible until the machine task reports the refresh finished (or failed), never forever
    const uint32_t t = millis() - s_cueAt;
    if (g.m.refreshing) s_cueAcked = true;
    const bool done = s_cueAcked && !g.m.refreshing && t >= kCueMinMs;
    if (done || (!s_cueAcked && t >= kCueNoAckMs) || t >= kCueMaxMs) setHidden(s_spin, true);
  }
  lv_color_t c = theme::warn();
  switch (g.m.link) {
    case LinkUi::Ready: c = theme::success(); break;
    case LinkUi::NotFound: c = theme::dangerFaint(); break;
    case LinkUi::Unsupported:
    case LinkUi::NoStatus: c = theme::danger(); break;
    case LinkUi::Off:
    case LinkUi::Paused: c = theme::muted(); break;
    default: break;
  }
  dotIconSet(s_icon, Icon::Machine, c);
  const bool active = g.m.brew.active || g.m.load != xb::LoadState::None;
  stateRingSet(s_ring, active ? theme::success() : (g.m.link == LinkUi::Ready ? theme::line() : c));
  setText(s_word, lowWaterState ? "NO WATER" : stateWord());
  char sub[64] = "";
  if (g.m.info.valid) {
    snprintf(sub, sizeof sub, "%s  %s", g.m.info.model[0] ? g.m.info.model : "Studio",
             g.m.info.mode == xb::Mode::Easy ? i18n::tr("Auto mode") : g.m.info.mode == xb::Mode::Pro ? i18n::tr("Pro mode") : "");
  } else if (g.m.link == LinkUi::NotFound) {
    snprintf(sub, sizeof sub, "Close the xBloom app on your phone");
  }
  // XS-11: paused by the user - the pull-down (and long-press) is the way back
  if (g.m.userPaused) snprintf(sub, sizeof sub, "Pull down to reconnect");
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

namespace {
void listPageTitle(lv_obj_t* scr, const char* text, lv_color_t color) {
  auto* title = micro(scr, text, color);
  const auto metrics = cardTextMetrics(theme::dotoLabel());
  lv_obj_set_style_pad_top(title, metrics.padTop, 0);
  lv_obj_set_style_pad_bottom(title, metrics.padBottom, 0);
  lv_obj_align(title, LV_ALIGN_TOP_MID, 0, theme::scale(36));
}

lv_obj_t* listPageBody(lv_obj_t* scr, int width, int gap, int topPad) {
  constexpr int top = theme::scale(70);
  auto* list = lv_obj_create(scr);
  lv_obj_remove_style_all(list);
  lv_obj_set_size(list, theme::scale(width), XB_LCD_H - top);
  lv_obj_align(list, LV_ALIGN_TOP_MID, 0, top);
  lv_obj_set_flex_flow(list, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_flex_align(list, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_row(list, theme::scale(gap), 0);
  lv_obj_set_style_pad_top(list, theme::scale(topPad), 0);
  // The bezel shapes the bottom. At the end of the scroll, even a 320 px row
  // fits wholly inside the disk, clear of the rim.
  lv_obj_set_style_pad_bottom(list, theme::scale(80), 0);
  lv_obj_set_scroll_dir(list, LV_DIR_VER);
  lv_obj_set_scrollbar_mode(list, LV_SCROLLBAR_MODE_OFF);
  lv_obj_clear_flag(list, LV_OBJ_FLAG_SCROLL_ELASTIC);
  return list;
}
}  // namespace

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
  if (g.m.brew.cupValid) {
    snprintf(v, sizeof v, "%.1f g", g.m.brew.cupG);
    row("SCALE", v, theme::text());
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
  pill(s_list, "REFRESH", theme::text(), theme::onAccent(), 200, 64, refresh, nullptr);
  lv_obj_t* cap = label(s_list, "reads machine info; the machine beeps", theme::sans20(), theme::dim());
  lv_obj_set_width(cap, theme::scale(320));
  lv_label_set_long_mode(cap, LV_LABEL_LONG_WRAP);
  lv_obj_set_style_text_align(cap, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_update_layout(s_list);
  scrollArcRefresh(s_arc);
}

void build(lv_obj_t* scr) {
  listPageTitle(scr, "MACHINE STATUS", theme::text());
  s_list = listPageBody(scr, 340, 4, 10);
  lv_obj_add_event_cb(s_list, [](lv_event_t* e) {
    if (s_list == lv_event_get_target(e)) s_list = nullptr;
  }, LV_EVENT_DELETE, nullptr);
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
Scr s_page;
bool s_dirty;
// Values the last rebuild rendered; a change (web setup on/off, PIN exchanged or expired, Wi-Fi,
// account) rebuilds in place keeping the scroll position (review #23).
struct Shown {
  bool webSetup, loggedIn, syncing, userPaused, haveWifi;
  LinkUi link;
  WifiUi wifi;
  char pin[7], ip[16];
} s_shown;
void remember() {
  s_shown.webSetup = g.n.webSetup;
  s_shown.loggedIn = g.n.loggedIn;
  s_shown.syncing = g.n.syncing;
  s_shown.userPaused = g.m.userPaused;
  s_shown.wifi = g.n.wifi;
  s_shown.haveWifi = g.n.haveWifiCreds;
  s_shown.link = g.m.link;
  strlcpy(s_shown.pin, g.n.webPin, sizeof s_shown.pin);
  strlcpy(s_shown.ip, g.n.staIp, sizeof s_shown.ip);
}
bool changed() {
  if (s_page == Scr::SettingsMachine) return s_shown.userPaused != g.m.userPaused || s_shown.link != g.m.link;
  if (s_page != Scr::SettingsNetwork) return false;
  return s_shown.haveWifi != g.n.haveWifiCreds || s_shown.webSetup != g.n.webSetup || s_shown.loggedIn != g.n.loggedIn || s_shown.syncing != g.n.syncing ||
         s_shown.wifi != g.n.wifi || strcmp(s_shown.pin, g.n.webPin) || strcmp(s_shown.ip, g.n.staIp);
}

void section(const char* t) {
  if (lv_obj_get_child_cnt(s_list)) box(s_list, 1, theme::scale(20));
  lv_obj_t* l = micro(s_list, t, theme::dim());
  lv_obj_set_width(l, theme::scale(300));
  lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
}
lv_obj_t* text(const char* t, lv_color_t c) {
  lv_obj_t* l = label(s_list, t, theme::sans20(), c);
  lv_obj_set_width(l, theme::scale(300));
  lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
  lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
  return l;
}

lv_obj_t* action(const char* title, lv_event_cb_t cb, void* data = nullptr) {
  const int width = theme::scale(s_page == Scr::Settings ? 254 : 278);
  auto* button = outlinePill(s_list, title, theme::dim(), width, theme::kMinTouch, cb, data);
  auto* caption = lv_obj_get_child(button, 0);
  lv_obj_set_style_text_font(caption, theme::sans20(), 0);
  lv_obj_set_style_text_letter_space(caption, 0, 0);
  setText(caption, title);
  lv_obj_set_style_border_width(button, 1, 0);
  lv_obj_set_style_border_color(button, theme::muted(), 0);
  return button;
}

// Segmented control with a softly raised selected option.
void segmented(const char* const* names, int n, int sel, lv_event_cb_t cb) {
  lv_obj_t* row = box(s_list, theme::scale(320), theme::kMinTouch);
  setBgColor(row, theme::raised());
  lv_obj_set_style_bg_opa(row, LV_OPA_COVER, 0);
  lv_obj_set_style_radius(row, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(row, LV_FLEX_ALIGN_SPACE_EVENLY, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  for (int i = 0; i < n; ++i) {
    lv_obj_t* b = pill(row, names[i], i == sel ? theme::control() : theme::raised(), i == sel ? theme::text() : theme::dim(),
                       theme::scale(300) / n, theme::kMinTouch, cb, reinterpret_cast<void*>(intptr_t(i)));
    (void)b;
  }
}

void rebuild();
void rebuildKeepScroll();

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
  rebuildKeepScroll();
}
void onOriginal(lv_event_t* e) {
  settings::Ui u = settings::ui();
  u.showOriginal = intptr_t(lv_event_get_user_data(e)) == 1;
  settings::setUi(u);
  rebuildKeepScroll();
}
void onWebSetup(lv_event_t* e) {
  postNet(intptr_t(lv_event_get_user_data(e)) == 1 ? NetCmdType::WebSetup : NetCmdType::WebSetupOff);
}
#if defined(XB_BOARD_TRGB21) && !defined(XB_TRGB_PANEL_REV2)
void toUpdate(lv_event_t*) {
  if (startUpdateCheck()) go(Scr::Update);
}
#endif

void toOta(lv_event_t*) {
  const auto update = upd::State(g.n.updateState);
  if (update == upd::State::Checking || update == upd::State::Ready || update == upd::State::Downloading ||
      update == upd::State::Verifying || update == upd::State::Done) {
    if (upd::ticket.pending(g.n.updateTicket) || upd::ticket.committing()) {
      toast("Wireless update open");
      return;
    }
  }
  const otagate::Refuse why = otaGateNow();
  if (why != otagate::Refuse::None) {
    toast(otagate::text(why));
    return;
  }
  go(Scr::Ota);
}
void relangAsync(void*) {
  if (current() != Scr::SettingsDisplay || !s_list) return;
  const auto y = lv_obj_get_scroll_y(s_list);
  relanguage();
  lv_obj_scroll_to_y(s_list, y, LV_ANIM_OFF);
}
void onLang(lv_event_t* e) {
  const intptr_t i = intptr_t(lv_event_get_user_data(e));
  i18n::setPref(i == 1 ? i18n::Pref::En : i == 2 ? i18n::Pref::Ko : i18n::Pref::Auto);
  const bool changedLang = i18n::reevaluate("settings");
  if (changedLang) lv_async_call(relangAsync, nullptr);  // never delete the screen inside its own event
  else lv_async_call([](void*) { if (current() == Scr::SettingsDisplay && s_list) rebuildKeepScroll(); }, nullptr);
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
// XS-11: let the official phone app take the machine's single BLE link (RAM: a restart reconnects)
void onMachineLink(lv_event_t* e) {
  const bool reconnect = intptr_t(lv_event_get_user_data(e)) == 1;
  postMachine(reconnect ? MachineCmdType::UserReconnect : MachineCmdType::UserDisconnect);
  if (reconnect) toast("Reconnecting...");
}
void forgetMachineFire(void*) {
  postMachine(MachineCmdType::Forget);
  toast("Searching for a machine...");
}
void forgetAllFire(void*) {
  postNet(NetCmdType::ForgetAll);
  toast("Erasing...");
}

struct Page {
  Scr screen;
  const char* title;
};
constexpr Page kPages[] = {
    {Scr::Settings, "SETTINGS"}, {Scr::SettingsMachine, "MACHINE"},
    {Scr::SettingsNetwork, "NETWORK & ACCOUNT"}, {Scr::SettingsDisplay, "DISPLAY"},
    {Scr::SettingsUpdate, "UPDATES"}, {Scr::SettingsMore, "MORE"},
};
constexpr const char* kOnOff[] = {"OFF", "ON"};

void openPage(lv_event_t* e) {
  go(Scr(intptr_t(lv_event_get_user_data(e))));
}

void machine() {
  action("Machine info", openPage, reinterpret_cast<void*>(intptr_t(Scr::Status)));
  if (g.m.userPaused) {
    text("DISCONNECTED", theme::text());
    text("The xBloom app on your phone can connect now. A restart reconnects.", theme::dim());
    action("RECONNECT", onMachineLink, reinterpret_cast<void*>(1));
  } else {
    text(g.m.link == LinkUi::Ready ? "connected" : stateWord(), theme::text());
    text("Disconnect so the xBloom app on your phone can connect.", theme::dim());
    action("DISCONNECT MACHINE", onMachineLink);
  }
}

void network() {
  char v[96];
  section("WI-FI");
  text(g.n.wifi == WifiUi::Up ? "connected" : g.n.haveWifiCreds ? "saved (off when idle)" : "not set up", theme::text());
  action("SET UP WITH PHONE", toSetup);
  action("USE KEYBOARD", toKeyboard);
  if (g.n.haveWifiCreds) holdButton(s_list, "FORGET WI-FI", 1500, forgetWifiFire, nullptr, theme::dim());
  section("XBLOOM ACCOUNT");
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
    action(g.n.syncing ? "SYNCING..." : "SYNC NOW", sync);
    holdButton(s_list, "LOG OUT", 1500, logoutFire, nullptr, theme::dim());
  } else {
    text("Not logged in. Built-in samples, share links and recipe JSON still work.", theme::dim());
  }
  text("Unofficial API. Token stored on this device.", theme::dim());
  section("WEB SETUP");
  text("Share links and recipe JSON", theme::dim());
  if (g.n.webSetup) {
    // The PIN is not part of the URL: it is typed once on the page and exchanged for a session
    // bound to that phone; after that it is shown as used.
    snprintf(v, sizeof v, "http://%s/  (or xbloom-xscreen.local)", g.n.staIp);
    text(v, theme::text());
    snprintf(v, sizeof v, "PIN %s", g.n.webPin[0] ? g.n.webPin : "used (one phone unlocked)");
    text(v, theme::text());
  }
  segmented(kOnOff, 2, g.n.webSetup ? 1 : 0, onWebSetup);
}

void display() {
  char v[96];
  section("BRIGHTNESS");
  stepper(kStepBright);
  section("STANDBY BRIGHTNESS");
  stepper(kStepStandby);
  section("SCREEN OFF AFTER");
  stepper(kStepTimeout);
  text("Touch wakes the screen; the first touch only wakes it.", theme::dim());
  section("LANGUAGE");
  {
    // Option labels are shown as-is in both languages (each in its own language).
    static const char* const langs[3] = {"AUTO", "ENGLISH", "\xED\x95\x9C\xEA\xB5\xAD\xEC\x96\xB4"};
    segmented(langs, 3, int(i18n::pref()), onLang);
    snprintf(v, sizeof v, i18n::tr("Auto (region): %s"),
             i18n::lang() == i18n::Lang::Ko ? "\xED\x95\x9C\xEA\xB5\xAD\xEC\x96\xB4" : "English");
    if (i18n::pref() == i18n::Pref::Auto) text(v, theme::dim());
  }
}

void updates() {
  text("xbloom-xscreen " XB_FW_VERSION, theme::dim());
#if defined(XB_BOARD_TRGB21) && !defined(XB_TRGB_PANEL_REV2)
  action("Check for update", toUpdate);
#endif
  section("WIRELESS UPDATE");
  action("OPEN UPDATE WINDOW", toOta);
  text("Mac · xb-ota-push.py", theme::dim());
}

void more() {
  const settings::Ui u = settings::ui();
  char v[96];
  section("MACHINE");
  auto* forget = holdButton(s_list, "FORGET / RE-PAIR", 1500, forgetMachineFire, nullptr, theme::dim());
  lv_obj_set_width(forget, theme::scale(244));
  section("ABOUT");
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
  if (hal::supportsBatteryDisconnect()) {
    section("NO-BATTERY MODE (USB ONLY)");
    segmented(kOnOff, 2, u.noBattery ? 1 : 0, onBattery);
  }
  section("SHOW ORIGINAL-MODEL RECIPES (VIEW ONLY)");
  segmented(kOnOff, 2, u.showOriginal ? 1 : 0, onOriginal);
  section("DANGER");
  holdButton(s_list, "FORGET EVERYTHING", 3000, forgetAllFire, nullptr, theme::dim());
}

void rebuild() {
  s_dirty = false;
  remember();
  lv_obj_clean(s_list);
  for (auto& step : s_step) step = {};
  switch (s_page) {
    case Scr::Settings:
      for (const auto& page : kPages) {
        if (page.screen == Scr::Settings) continue;
        auto* row = action(page.title, openPage, reinterpret_cast<void*>(intptr_t(page.screen)));
        lv_obj_set_height(row, theme::scale(48));
        lv_obj_set_style_text_color(lv_obj_get_child(row, 0), theme::text(), 0);
      }
      break;
    case Scr::SettingsMachine: machine(); break;
    case Scr::SettingsNetwork: network(); break;
    case Scr::SettingsDisplay: display(); break;
    case Scr::SettingsUpdate: updates(); break;
    case Scr::SettingsMore: more(); break;
    default: break;
  }
  lv_obj_update_layout(s_list);
  if (s_arc) scrollArcRefresh(s_arc);
}

void build(lv_obj_t* scr, Scr page) {
  s_page = page;
  for (const auto& entry : kPages) {
    if (entry.screen == page) {
      listPageTitle(scr, entry.title, theme::dim());
      break;
    }
  }
  const bool menu = page == Scr::Settings;
  s_list = listPageBody(scr, 324, menu ? 10 : 12,
                        menu ? 16 : page == Scr::SettingsMachine ? 32 : 10);
  lv_obj_add_event_cb(s_list, [](lv_event_t* e) {
    if (s_list == lv_event_get_target(e)) s_list = nullptr;
  }, LV_EVENT_DELETE, nullptr);
  if (menu) lv_obj_clear_flag(s_list, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
  s_arc = menu ? nullptr : scrollArc(scr, s_list);
  rebuild();
}

void rebuildKeepScroll() {
  const lv_coord_t y = lv_obj_get_scroll_y(s_list);
  rebuild();
  lv_obj_update_layout(s_list);
  lv_obj_scroll_to_y(s_list, y, LV_ANIM_OFF);
}

void event(const AppEvent& e) {
  if (s_list && s_page == Scr::SettingsNetwork &&
      (e.type == AppEvtType::LoginOk || e.type == AppEvtType::RecipesChanged || e.type == AppEvtType::SyncDone ||
       e.type == AppEvtType::SyncFailed || e.type == AppEvtType::WifiUp || e.type == AppEvtType::WifiDown)) {
    s_dirty = true;
  }
}

void update() {
  // A pressed control (e.g. a hold button) is never deleted under the finger.
  lv_indev_t* in = hal::lvglTouchIndev();
  const bool touching = in && in->proc.state == LV_INDEV_STATE_PRESSED;
  if (s_list && !touching && !lv_obj_is_scrolling(s_list) && (s_dirty || changed())) rebuildKeepScroll();
}
}  // namespace setts

// Exposed to screens_ops.cpp
void bootBuild(lv_obj_t* s) { boot::build(s); }
void homeBuild(lv_obj_t* s) { homes::build(s); }
void homeUpdate() { homes::update(); }
void statusBuild(lv_obj_t* s) { status::build(s); }
void statusUpdate() { status::update(); }
void statusEvent(const AppEvent& e) { status::event(e); }
void settingsBuild(lv_obj_t* s, Scr page) { setts::build(s, page); }
void settingsEvent(const AppEvent& e) { setts::event(e); }
void settingsUpdate() { setts::update(); }

}  // namespace ui
