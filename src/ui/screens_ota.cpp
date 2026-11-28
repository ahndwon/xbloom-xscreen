// Wireless update window (XS-10) — a full round screen in the detail / replace language: muted
// caption where the cup tag sits, the state in the title font, the code in Doto where the figures
// sit (with a dim CODE label), the host / IP and the countdown below, one quiet text action. The
// edge rim shows the time left while waiting and the upload progress while receiving. Opening the
// screen opens the window (Net task, net/ota.h); leaving it ('<', swipe right) closes it.
#include <Arduino.h>
#include <stdio.h>
#include <string.h>

#include "app/ota_gate.h"
#include "i18n.h"
#include "ui.h"

namespace ui {

namespace detail {  // shared with the recipe detail (screens_recipe.cpp)
lv_obj_t* row(lv_obj_t* col, int w, int h);
lv_obj_t* gap(lv_obj_t* col, int h);
lv_obj_t* quietButton(lv_obj_t* parent, const char* text, lv_event_cb_t cb, void* ud);
int figuresHeight();
}  // namespace detail

// What the UI knows before asking the Net task (which re-checks the radio / portal itself).
otagate::Refuse otaGateNow() {
  otagate::In in;
  in.haveWifiCreds = g.n.haveWifiCreds;
  in.brewActive = g.m.brew.active || g.m.brew.paused;
  in.loadInProgress = g.m.load != xb::LoadState::None && g.m.load != xb::LoadState::Armed;
  in.armedByUs = g.m.load == xb::LoadState::Armed;
  in.setupOpen = g.n.webSetup || g.n.wifi == WifiUi::Portal;
  return otagate::check(in);
}

namespace otascr {
// the first view's geometry, as detail / replace (screens_recipe.cpp)
constexpr int kFigTop = 180, kTitleW = 270, kGapBig = 20, kGapMid = 16, kGapSmall = 8;
constexpr uintptr_t kCodeTag = 0x07A1;  // the code label (the native test finds it)
lv_obj_t *s_title = nullptr, *s_code = nullptr, *s_host = nullptr, *s_left = nullptr, *s_action = nullptr,
         *s_rim = nullptr;
float s_shownFrac = -1;
enum class St : uint8_t { Off, Connecting, Waiting, Receiving, Done, Failed };  // = ota::St

void action(lv_event_t*) {
  const St st = St(g.n.otaState);
  if (st == St::Waiting) postNet(NetCmdType::OtaNewCode);  // the old code stops working
  else if (st == St::Off || st == St::Failed) postNet(NetCmdType::OtaOpen);
}

void build(lv_obj_t* scr) {
  lv_obj_t* hero = detail::row(scr, theme::kSize, theme::kSize);
  lv_obj_center(hero);
  auto stack = [&](int w) {
    lv_obj_t* c = detail::row(hero, w, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(c, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(c, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    return c;
  };
  lv_obj_t* head = stack(kTitleW);
  lv_obj_t* cap = fitLabel(head, i18n::tr("WIRELESS UPDATE"), theme::dotoLabel(), theme::muted(), 300, 1, 2);
  lv_obj_set_style_text_align(cap, LV_TEXT_ALIGN_CENTER, 0);
  detail::gap(head, kGapSmall);
  s_title = fitLabel(head, i18n::tr("Ready for the Mac"), theme::sans28(), theme::text(), kTitleW, 2, 0);
  lv_obj_set_style_text_align(s_title, LV_TEXT_ALIGN_CENTER, 0);
  // middle: the code where the figures sit, CODE under it
  lv_obj_t* mid = detail::row(hero, 360, detail::figuresHeight());
  lv_obj_set_flex_flow(mid, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_flex_align(mid, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_row(mid, kGapSmall, 0);
  s_code = fitLabel(mid, "----:----", theme::dotoValue(), theme::text(), 340, 1, 2);
  lv_obj_set_user_data(s_code, reinterpret_cast<void*>(kCodeTag));
  lv_obj_set_style_text_align(s_code, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_t* cl = fitLabel(mid, i18n::tr("CODE"), theme::dotoLabel(), theme::dim(), 200, 1, 2);
  lv_obj_set_style_text_align(cl, LV_TEXT_ALIGN_CENTER, 0);
  // foot: host / IP, countdown, one quiet action
  lv_obj_t* foot = stack(300);
  s_host = fitLabel(foot, "X\nX", theme::dotoLabel(), theme::dim(), 300, 2, 1);  // host, then IP: 2 lines
  lv_obj_set_style_text_align(s_host, LV_TEXT_ALIGN_CENTER, 0);
  detail::gap(foot, 4);
  s_left = fitLabel(foot, "", theme::dotoLabel(), theme::muted(), 300, 1, 2);
  lv_obj_set_style_text_align(s_left, LV_TEXT_ALIGN_CENTER, 0);
  detail::gap(foot, kGapSmall);
  s_action = detail::quietButton(foot, "NEW CODE", action, nullptr);
  lv_obj_align(mid, LV_ALIGN_TOP_MID, 0, kFigTop);
  lv_obj_update_layout(hero);
  lv_obj_align_to(head, mid, LV_ALIGN_OUT_TOP_MID, 0, -kGapBig);
  lv_obj_align_to(foot, mid, LV_ALIGN_OUT_BOTTOM_MID, 0, kGapMid);
  s_rim = rimArc(scr);  // created last: drawn over the hero, never clickable
  s_shownFrac = -1;
  lv_obj_add_event_cb(scr, [](lv_event_t* e) {
    // only if the pointers still belong to the deleted screen: a rebuilt OTA screen (language
    // change) is created before the old one is deleted
    lv_obj_t* scr = lv_event_get_target(e);
    if (scr == lv_event_get_current_target(e) && s_title && lv_obj_get_screen(s_title) == scr)
      s_title = s_code = s_host = s_left = s_action = s_rim = nullptr;
  }, LV_EVENT_DELETE, nullptr);
  const otagate::Refuse why = otaGateNow();
  if (why == otagate::Refuse::None) postNet(NetCmdType::OtaOpen);
  else toast(otagate::text(why));
}

void update() {
  if (!s_title) return;
  const St st = St(g.n.otaState);
  char v[64];
  const char* title = "Window closed";
  switch (st) {
    case St::Connecting: title = "Connecting to Wi-Fi"; break;
    case St::Waiting: title = g.n.otaMsg[0] ? g.n.otaMsg : "Ready for the Mac"; break;
    case St::Receiving:
      snprintf(v, sizeof v, i18n::tr("Receiving %u%%"), unsigned(g.n.otaPct));
      title = v;
      break;
    case St::Done: title = "Updated - restarting"; break;
    case St::Off:
    case St::Failed: title = g.n.otaMsg[0] ? g.n.otaMsg : "Window closed"; break;
  }
  setText(s_title, title);
  const bool live = st == St::Waiting || st == St::Receiving;
  setText(s_code, live && g.n.otaCode[0] ? g.n.otaCode : "----:----");
  setTextColor(s_code, live ? theme::text() : theme::muted());
  char host[48];
  if (st == St::Connecting || live || st == St::Done)
    snprintf(host, sizeof host, "XBLOOM-SCREEN.LOCAL\n%s", g.n.staIp[0] ? g.n.staIp : "-");
  else host[0] = 0;
  setText(s_host, host);
  if (st == St::Waiting) snprintf(v, sizeof v, i18n::tr("CLOSES IN %u:%02u"), unsigned(g.n.otaLeftS / 60), unsigned(g.n.otaLeftS % 60));
  else v[0] = 0;
  setText(s_left, v);
  // the quiet action: a new code while waiting, open again once closed, nothing in between
  const bool showAction = st == St::Waiting || st == St::Off || st == St::Failed;
  setHidden(s_action, !showAction);
  if (showAction) setText(lv_obj_get_child(s_action, 0), st == St::Waiting ? "NEW CODE" : "OPEN AGAIN");
  // rim: time left while waiting, progress while receiving, full when done
  const float frac = st == St::Receiving ? g.n.otaPct / 100.0f
                     : st == St::Done    ? 1.0f
                     : st == St::Waiting ? g.n.otaLeftS / 600.0f
                                         : 0.0f;
  if (frac != s_shownFrac) {  // change-guarded: the rim redraws once a second at most
    const RimSeg seg{1.0f, st == St::Waiting ? theme::muted() : theme::text(), false};
    rimSet(s_rim, &seg, 1, frac, -1, -1, theme::text());
    s_shownFrac = frac;
  }
}

void leave() {
  // a finished upload restarts regardless; anything else closes the window now
  if (St(g.n.otaState) != St::Done) postNet(NetCmdType::OtaClose);
}
}  // namespace otascr

void otaBuild(lv_obj_t* s) { otascr::build(s); }
void otaUpdate() { otascr::update(); }
void otaLeave() { otascr::leave(); }

}  // namespace ui
