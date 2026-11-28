// Send/Approve, Brew progress and Done screens (PLAN.md §4.5, §4.7, §7).
// No control on any of these screens starts a brew: the only start is the machine's own button.
#include <Arduino.h>
#include <stdio.h>

#include "net/cloud_client.h"
#include "i18n.h"
#include "ui.h"
#include "xb_codes.h"

namespace ui {

namespace {
void cancelFire(void*) {
  postMachine(MachineCmdType::Cancel);  // user-initiated, behind a hold
}

const char* cancelText(xb::CancelState c, lv_color_t& col) {
  switch (c) {
    case xb::CancelState::Requested:
    case xb::CancelState::Retrying: col = theme::warn(); return "CANCEL REQUESTED";
    case xb::CancelState::Confirmed: col = theme::success(); return "CANCELLED";
    case xb::CancelState::NotConfirmed: col = theme::danger(); return "NOT CONFIRMED - USE THE MACHINE'S CONTROLS";
    case xb::CancelState::LinkLost: col = theme::danger(); return "LINK LOST - OUTCOME UNKNOWN, CHECK THE MACHINE";
    default: return nullptr;
  }
}
}  // namespace

// ======================================================================== Approve
namespace approve {
lv_obj_t *s_ring, *s_title, *s_step, *s_icon, *s_meta, *s_cancel, *s_cancelMsg, *s_back, *s_stopSync;
char s_override[64];
bool s_retry = false;
uint32_t s_retryAt = 0;
lv_anim_t s_breath;
bool s_breathing = false;

void breathCb(void* var, int32_t v) {
  (void)var;
  dotRingSet(s_ring, 1.0f, recipeAccent(g.recipe), lv_opa_t(v));
}

void startBreath() {
  if (s_breathing) return;
  lv_anim_init(&s_breath);
  lv_anim_set_var(&s_breath, s_ring);
  lv_anim_set_exec_cb(&s_breath, breathCb);
  lv_anim_set_values(&s_breath, 89, 255);  // floor 35 %
  lv_anim_set_time(&s_breath, 600);
  lv_anim_set_playback_time(&s_breath, 600);  // 1.2 s breath
  lv_anim_set_repeat_count(&s_breath, LV_ANIM_REPEAT_INFINITE);
  lv_anim_start(&s_breath);
  s_breathing = true;
}
void stopBreath() {
  if (!s_breathing) return;
  lv_anim_del(s_ring, breathCb);
  s_breathing = false;
}

void backCb(lv_event_t*) { home(); }

// "Stop sync and send" (PLAN.md §3): abort the sync, wait until Wi-Fi is released, then a NEW load
// starts from a fresh idle observation. Still the user's SEND — never an automatic replay of a load.
void stopSyncCb(lv_event_t*) {
  cloud::abort();
  s_retry = true;
  s_retryAt = millis();
  setHidden(s_stopSync, true);
  snprintf(s_override, sizeof s_override, "STOPPING SYNC");
}

void event(const AppEvent& e) {
  if (e.type == AppEvtType::Busy) {
    snprintf(s_override, sizeof s_override, "%s", e.text);
    if (e.arg == 2) setHidden(s_stopSync, false);
  } else if (e.type == AppEvtType::LoadFailed) {
    snprintf(s_override, sizeof s_override, "%s", xb::loadFailText(xb::LoadFail(e.arg)));
  }
}

void build(lv_obj_t* scr) {
  s_breathing = false;
  s_ring = dotRing(scr, 24);
  s_title = label(scr, g.haveRecipe ? g.recipe.name : "", theme::sans20(), theme::dim());
  lv_obj_set_width(s_title, 280);
  lv_label_set_long_mode(s_title, LV_LABEL_LONG_DOT);
  lv_obj_set_style_text_align(s_title, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_align(s_title, LV_ALIGN_CENTER, 0, -150);
  s_icon = dotIcon(scr, Icon::Brew, 6, theme::muted());
  lv_obj_align(s_icon, LV_ALIGN_CENTER, 0, -80);
  s_step = label(scr, "CONNECTING", theme::dotoValue(), theme::text());
  lv_obj_set_width(s_step, theme::scale(320));
  lv_label_set_long_mode(s_step, LV_LABEL_LONG_WRAP);
  lv_obj_set_style_text_align(s_step, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_align(s_step, LV_ALIGN_CENTER, 0, 0);
  char meta[64] = "", ratio[12];
  if (g.haveRecipe) {
    fmtRatio(ratio, sizeof ratio, xb::totalPourMl(g.recipe), g.recipe.doseG);
    snprintf(meta, sizeof meta, i18n::tr("%uG \xC2\xB7 %s \xC2\xB7 %luML%s%s"), g.recipe.doseG, ratio,
             (unsigned long)xb::totalPourMl(g.recipe),
             g.sendNoGrind ? i18n::tr(" \xC2\xB7 NO GRIND") : g.recipe.grinderOn ? "" : i18n::tr(" \xC2\xB7 GRINDER OFF"),
             g.recipe.needsBypassAck ? i18n::tr(" \xC2\xB7 NO BYPASS") : "");
  }
  s_meta = micro(scr, meta, theme::dim());
  lv_obj_align(s_meta, LV_ALIGN_CENTER, 0, 70);
  if (g.haveRecipe && g.sendNoGrind) {
    lv_obj_t* ng = chip(scr, "NO GRIND", theme::warn());
    lv_obj_align(ng, LV_ALIGN_CENTER, 0, -118);
  }
  s_cancelMsg = micro(scr, "", theme::warn());
  lv_obj_set_width(s_cancelMsg, theme::scale(300));
  lv_label_set_long_mode(s_cancelMsg, LV_LABEL_LONG_WRAP);
  lv_obj_set_style_text_align(s_cancelMsg, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_align(s_cancelMsg, LV_ALIGN_CENTER, 0, 100);
  s_cancel = holdButton(scr, "HOLD TO CANCEL", 1500, cancelFire, nullptr);
  lv_obj_set_size(s_cancel, 200, theme::kMinTouch);
  lv_obj_align(s_cancel, LV_ALIGN_CENTER, 0, 184);
  s_back = pill(scr, "HOME", theme::text(), theme::onAccent(), 200, theme::kMinTouch, backCb, nullptr);
  lv_obj_align(s_back, LV_ALIGN_CENTER, 0, 184);
  setHidden(s_back, true);
  s_stopSync = pill(scr, "STOP SYNC AND SEND", theme::text(), theme::onAccent(), 268, theme::kMinTouch,
                    stopSyncCb, nullptr);
  lv_obj_align(s_stopSync, LV_ALIGN_CENTER, 0, 114);
  setHidden(s_stopSync, true);
  s_override[0] = 0;
  s_retry = false;
}

void leave() {
  stopBreath();
  if (g.m.load == xb::LoadState::None) postMachine(MachineCmdType::Acknowledge);
}

void update() {
  const MachineSnapshot& m = g.m;
  const lv_color_t ac = g.haveRecipe ? recipeAccent(g.recipe) : theme::text();
  const char* txt = "";
  lv_color_t col = theme::text();
  bool showCancel = m.canCancel, showBack = false;
  switch (m.load) {
    case xb::LoadState::Handshake:
    case xb::LoadState::Settle: txt = "HANDSHAKE"; dotRingSet(s_ring, 1 / 4.0f, ac); break;
    case xb::LoadState::InfoWait: txt = "CHECKING MACHINE"; dotRingSet(s_ring, 2 / 4.0f, ac); break;
    case xb::LoadState::StageDose: txt = "SENDING 1/3"; dotRingSet(s_ring, 0.55f, ac); break;
    case xb::LoadState::StageCup: txt = "SENDING 2/3"; dotRingSet(s_ring, 0.7f, ac); break;
    case xb::LoadState::ArmWait: txt = "SENDING 3/3"; dotRingSet(s_ring, 0.85f, ac); break;
    case xb::LoadState::Armed:
      txt = "APPROVE ON MACHINE";
      col = ac;
      startBreath();
      dotIconSet(s_icon, Icon::Brew, ac);
      break;
    case xb::LoadState::Ambiguous:
      stopBreath();
      txt = "CHECK THE MACHINE";
      col = theme::warn();
      dotRingSet(s_ring, 1.0f, theme::warn());
      dotIconSet(s_icon, Icon::Error, theme::warn());
      setText(s_meta, "IT MAY BE SHOWING THIS RECIPE");
      break;
    case xb::LoadState::Brewing: txt = "BREWING"; break;
    case xb::LoadState::None:
      stopBreath();
      if (m.lastFail != xb::LoadFail::None) {
        txt = xb::loadFailText(m.lastFail);
        col = m.lastFail == xb::LoadFail::NoWater ? theme::warn() : theme::danger();
        dotRingSet(s_ring, 1.0f, col);
        dotIconSet(s_icon, Icon::Error, col);
      } else if (s_override[0]) {
        txt = s_override;
        col = theme::warn();
      } else if (m.overriding) {  // XS-6: cancelling the armed recipe before the new one
        txt = "REPLACING";
        dotRingSet(s_ring, 0.1f, ac);
      } else if (m.preparingSend) {  // XS-5: the SEND is held until the machine is back
        txt = m.reconnecting || m.link != LinkUi::Ready ? "RECONNECTING" : "WAKING THE MACHINE";
        dotRingSet(s_ring, 0.1f, ac);
      } else if (m.cancel == xb::CancelState::None) {
        txt = "STARTING";
      }
      if (s_retry && !g.n.syncing && millis() - s_retryAt > 1500) {
        s_retry = false;
        s_override[0] = 0;
        postMachine(MachineCmdType::LoadRecipe, g.recipe.id, g.recipe.needsBypassAck, xb::recipeFingerprint(g.recipe),
                    g.sendNoGrind);
      }
      showBack = !m.canCancel;
      break;
  }
  if (m.overriding) {  // XS-6: whatever the old recipe's load state says, this is a replace
    stopBreath();
    txt = "REPLACING";
    col = theme::text();
    showCancel = false;
    showBack = false;
  }
  lv_color_t cc;
  const char* ct = m.overriding ? nullptr : cancelText(m.cancel, cc);  // the replace's own cancel
  if (ct) {
    setText(s_cancelMsg, ct);
    setTextColor(s_cancelMsg, cc);
    if (m.cancel == xb::CancelState::Confirmed) { stopBreath(); txt = "CANCELLED"; col = theme::success(); }
  } else {
    setText(s_cancelMsg, "");
  }
  if (m.cancel == xb::CancelState::Confirmed || m.cancel == xb::CancelState::LinkLost) showBack = true;
  setText(s_step, txt);
  setTextColor(s_step, col);
  if (showCancel && !showBack) setHidden(s_cancel, false);
  else setHidden(s_cancel, true);
  if (showBack) setHidden(s_back, false);
  else setHidden(s_back, true);
}
}  // namespace approve

// ======================================================================== Brew
namespace brew {
lv_obj_t *s_rim, *s_title, *s_lbl, *s_num, *s_unit, *s_time, *s_pours, *s_status, *s_est, *s_cancel, *s_cancelMsg,
    *s_warn, *s_noGrindChip;
bool s_showCup = false;

void toggle(lv_event_t*) { s_showCup = !s_showCup; }

void build(lv_obj_t* scr) {
  s_showCup = false;
  s_rim = rimArc(scr);
  const bool ours = g.m.brew.ourRecipe && g.haveRecipe && g.m.loadedRecipeId == g.recipe.id;
  s_title = label(scr, ours ? g.recipe.name : "BREW", theme::sans20(), theme::dim());
  lv_obj_set_width(s_title, 280);
  lv_label_set_long_mode(s_title, LV_LABEL_LONG_DOT);
  lv_obj_set_style_text_align(s_title, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_align(s_title, LV_ALIGN_CENTER, 0, -150);
  lv_obj_t* hero = box(scr, theme::scale(300), 130);
  lv_obj_align(hero, LV_ALIGN_CENTER, 0, -50);
  lv_obj_add_flag(hero, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(hero, toggle, LV_EVENT_CLICKED, nullptr);
  s_lbl = micro(hero, "WATER", theme::dim());
  lv_obj_align(s_lbl, LV_ALIGN_TOP_MID, 0, 0);
  s_num = label(hero, "0", theme::dotoHero(), theme::text());
  lv_obj_align(s_num, LV_ALIGN_CENTER, -10, 10);
  s_unit = label(hero, "g", theme::dotoValue(), theme::dim());
  lv_obj_align_to(s_unit, s_num, LV_ALIGN_OUT_RIGHT_BOTTOM, 6, -8);
  lv_obj_t* row = box(scr, theme::scale(300), LV_SIZE_CONTENT);
  lv_obj_align(row, LV_ALIGN_CENTER, 0, 45);
  lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(row, LV_FLEX_ALIGN_SPACE_EVENLY, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
  s_time = figure(row, "TIME", "", theme::text(), theme::dotoValue(), 130).value;
  s_pours = figure(row, "POURS", "", theme::text(), theme::dotoValue(), 130).value;
  s_status = micro(scr, "", theme::text());
  lv_obj_set_width(s_status, theme::kSafe);
  lv_obj_set_style_text_align(s_status, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_align(s_status, LV_ALIGN_CENTER, 0, 100);
  s_est = micro(scr, "", theme::muted());
  lv_obj_align(s_est, LV_ALIGN_CENTER, 0, -175);
  s_warn = chip(scr, "", theme::warn());
  lv_obj_align(s_warn, LV_ALIGN_CENTER, 0, -112);
  setHidden(s_warn, true);
  // NO GRIND shares the warning chip's slot; WATER LOW wins while it is shown.
  s_noGrindChip = chip(scr, "NO GRIND", theme::text());
  lv_obj_align(s_noGrindChip, LV_ALIGN_CENTER, 0, -112);
  if (!(ours && !g.m.brew.grind)) setHidden(s_noGrindChip, true);
  s_cancelMsg = micro(scr, "", theme::warn());
  lv_obj_set_width(s_cancelMsg, theme::scale(300));
  lv_label_set_long_mode(s_cancelMsg, LV_LABEL_LONG_WRAP);
  lv_obj_set_style_text_align(s_cancelMsg, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_align(s_cancelMsg, LV_ALIGN_CENTER, 0, 125);
  s_cancel = holdButton(scr, "HOLD TO CANCEL", 1500, cancelFire, nullptr);
  lv_obj_set_size(s_cancel, 200, 64);
  lv_obj_align(s_cancel, LV_ALIGN_CENTER, 0, 160);
}

void update() {
  const xb::BrewView& b = g.m.brew;
  const bool ours = b.ourRecipe && g.haveRecipe && g.m.loadedRecipeId == g.recipe.id;
  const xb::Recipe& r = g.recipe;
  const lv_color_t ac = ours ? recipeAccent(r) : theme::text();
  const uint32_t total = ours ? xb::totalPourMl(r) : 0;
  // rim: water dispensed / total, pours as segments, cup tick in the complement colour
  RimSeg segs[xb::kMaxPours];
  int n = 0;
  if (ours)
    for (int i = 0; i < r.pourCount; ++i) segs[n++] = RimSeg{float(r.pours[i].ml), ac, b.gap};
  else
    segs[n++] = RimSeg{1.0f, ac, true};
  const float fill = total && b.waterValid ? b.waterG / float(total) : 0.0f;
  const float tick = total && b.cupValid ? b.cupG / float(total) : -1.0f;
  rimSet(s_rim, segs, n, fill, b.pourIndex, tick, theme::cupLineFor(ac));
  char v[32];
  const bool cup = s_showCup;
  setText(s_lbl, cup ? "CUP" : "WATER");
  const bool valid = cup ? b.cupValid : b.waterValid;
  if (valid) snprintf(v, sizeof v, "%d", int(cup ? b.cupG : b.waterG));
  else snprintf(v, sizeof v, "\xE2\x80\x93");
  setText(s_num, v);
  setTextColor(s_num, cup ? theme::text() : ac);
  lv_obj_align_to(s_unit, s_num, LV_ALIGN_OUT_RIGHT_BOTTOM, 6, -8);
  fmtTime(v, sizeof v, b.elapsedMs, b.timeValid);
  setText(s_time, v);
  if (b.pourIndex >= 0 && b.pourCount) snprintf(v, sizeof v, "%d/%d", b.pourIndex + 1, b.pourCount);
  else if (b.pourIndex >= 0) snprintf(v, sizeof v, "%d", b.pourIndex + 1);
  else if (b.pourCount) snprintf(v, sizeof v, "\xE2\x80\x93/%d", b.pourCount);
  else snprintf(v, sizeof v, "\xE2\x80\x93");
  setText(s_pours, v);
  // status line
  char st[64];
  lv_color_t sc = ac;
  if (g.m.userPaused) {  // XS-11: the user let the phone app have the link
    snprintf(st, sizeof st, "MACHINE CONTINUES \xC2\xB7 DISCONNECTED");
    sc = theme::dim();
  } else if (g.m.link != LinkUi::Ready) {
    snprintf(st, sizeof st, "MACHINE CONTINUES \xC2\xB7 RECONNECTING");
    sc = theme::warn();
  } else if (b.blocked == xb::Blocked::NoWater) {
    snprintf(st, sizeof st, "NO WATER - FILL THE TANK");
    sc = theme::warn();
  } else if (b.blocked == xb::Blocked::NoBeans) {
    snprintf(st, sizeof st, "ADD BEANS OR CANCEL ON THE MACHINE");
    sc = theme::warn();
  } else if (b.paused) {
    snprintf(st, sizeof st, "PAUSED");
    sc = theme::warn();
  } else if (b.gap) {
    snprintf(st, sizeof st, i18n::tr("%s \xC2\xB7 STAGE UNKNOWN"), xb::brewPhaseName(b));
  } else if (b.phase == xb::BrewPhase::Pouring && ours && b.pourIndex >= 0 && b.pourIndex < r.pourCount) {
    const xb::Pour& p = r.pours[b.pourIndex];
    const char* pat = p.pattern == 0 ? "CENTER" : p.pattern == 1 ? "RING" : "SPIRAL";
    if (xb::isRoomTemp(p.tempC)) snprintf(st, sizeof st, i18n::tr("POURING \xC2\xB7 %s \xC2\xB7 RT"), pat);
    else snprintf(st, sizeof st, i18n::tr("POURING \xC2\xB7 %s \xC2\xB7 %u\xC2\xB0 TARGET"), pat, p.tempC);
  } else {
    snprintf(st, sizeof st, "%s", xb::brewPhaseName(b));
  }
  setText(s_status, st);
  setTextColor(s_status, sc);
  // remaining-time estimate from the recipe, clearly marked "~"
  if (ours && b.timeValid && !b.gap) {
    uint32_t est = 0;
    for (int i = 0; i < r.pourCount; ++i)
      est += r.pours[i].flow10 ? (r.pours[i].ml * 10 * 1000 / r.pours[i].flow10) + r.pours[i].pauseS * 1000 : 0;
    const uint32_t left = est > b.elapsedMs ? est - b.elapsedMs : 0;
    char t[16];
    fmtTime(t, sizeof t, left, true);
    snprintf(v, sizeof v, i18n::tr("~%s LEFT (EST.)"), t);
    setText(s_est, v);
  } else {
    setText(s_est, "");
  }
  if (b.waterLowWarn) {
    setText(lv_obj_get_child(s_warn, 0), "WATER LOW");
    setHidden(s_warn, false);
    setHidden(s_noGrindChip, true);
  } else {
    setHidden(s_warn, true);
    if (ours && !b.grind) setHidden(s_noGrindChip, false);
    else setHidden(s_noGrindChip, true);
  }
  lv_color_t cc;
  const char* ct = cancelText(g.m.cancel, cc);
  setText(s_cancelMsg, ct ? ct : "");
  if (ct) setTextColor(s_cancelMsg, cc);
  if (g.m.canCancel) setHidden(s_cancel, false);
  else setHidden(s_cancel, true);
}
}  // namespace brew

// ======================================================================== Done
namespace done {
lv_obj_t *s_ring;
uint32_t s_at = 0, s_idleAt = 0;
xb::BrewView s_final;

void tap(lv_event_t*) { home(); }

void build(lv_obj_t* scr) {
  s_at = millis();
  s_idleAt = 0;
  s_final = g.terminal.view;  // immutable result published with the outcome
  const xb::BrewPhase ph = g.terminal.phase;
  const lv_color_t ac = g.haveRecipe && s_final.ourRecipe ? recipeAccent(g.recipe) : theme::text();
  s_ring = dotRing(scr, 24);
  Icon ic = Icon::Check;
  lv_color_t c = theme::success();
  const char *head = "ENJOY", *hint = "lift the cup";
  switch (ph) {
    case xb::BrewPhase::Done: dotRingSet(s_ring, 1.0f, ac); break;
    case xb::BrewPhase::Failed:
      ic = Icon::Error; c = theme::danger(); head = "BREW FAILED";
      hint = s_final.fail == xb::BrewFail::Gear ? "grinder gear error - check the machine"
             : s_final.fail == xb::BrewFail::DoseWater ? "dose / water mismatch" : "check the machine";
      dotRingSet(s_ring, 1.0f, c);
      break;
    case xb::BrewPhase::Cancelled:
      ic = Icon::Close; c = theme::dim(); head = "CANCELLED"; hint = "";
      dotRingSet(s_ring, 0, c);
      break;
    default:  // EndedUnobserved: neutral, we did not see how it ended
      ic = Icon::Status; c = theme::dim(); head = "BREW ENDED"; hint = "not observed - check the machine";
      dotRingSet(s_ring, 0, c);
      break;
  }
  lv_obj_t* i = dotIcon(scr, ic, 6, c);
  lv_obj_align(i, LV_ALIGN_CENTER, 0, -120);
  lv_obj_t* h = label(scr, head, theme::dotoValue(), ph == xb::BrewPhase::Done ? theme::text() : c);
  lv_obj_align(h, LV_ALIGN_CENTER, 0, -55);
  lv_obj_t* row = box(scr, theme::kSafe, LV_SIZE_CONTENT);
  lv_obj_align(row, LV_ALIGN_CENTER, 0, 20);
  lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(row, LV_FLEX_ALIGN_SPACE_EVENLY, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
  char v[24];
  if (s_final.waterValid) snprintf(v, sizeof v, "%dG", int(s_final.waterG)); else snprintf(v, sizeof v, "\xE2\x80\x93");
  figure(row, "WATER", v, ac, theme::dotoValue(), 105);
  if (s_final.cupValid) snprintf(v, sizeof v, "%dG", int(s_final.cupG)); else snprintf(v, sizeof v, "\xE2\x80\x93");
  figure(row, "CUP", v, theme::text(), theme::dotoValue(), 105);
  fmtTime(v, sizeof v, s_final.elapsedMs, s_final.timeValid || (s_final.elapsedMs > 0 && !s_final.gap));
  figure(row, "TIME", v, theme::text(), theme::dotoValue(), 105);
  lv_obj_t* hl = label(scr, hint, theme::sans20(), theme::dim());
  lv_obj_align(hl, LV_ALIGN_CENTER, 0, 95);
  lv_obj_t* p = pill(scr, "HOME", theme::text(), theme::onAccent(), 200, 64, tap, nullptr);
  lv_obj_align(p, LV_ALIGN_CENTER, 0, 150);
}

void update() {
  // Done: ring settles from accent to success after the ceremony.
  if (xb::BrewPhase(g.lastTerminal) == xb::BrewPhase::Done && millis() - s_at > theme::kCeremonyMs * 3)
    dotRingSet(s_ring, 1.0f, theme::success());
  // auto Home a few seconds after the machine is idle again (cup lifted)
  if (g.m.stateKnown && xb::isIdleState(g.m.state)) {
    if (!s_idleAt) s_idleAt = millis();
    else if (millis() - s_idleAt > 8000) home();
  } else {
    s_idleAt = 0;
  }
}

void leave() { postMachine(MachineCmdType::Acknowledge); }
}  // namespace done

void approveBuild(lv_obj_t* s) { approve::build(s); }
void approveUpdate() { approve::update(); }
void approveLeave() { approve::leave(); }
void approveEvent(const AppEvent& e) { approve::event(e); }
void brewBuild(lv_obj_t* s) { brew::build(s); }
void brewUpdate() { brew::update(); }
void doneBuild(lv_obj_t* s) { done::build(s); }
void doneUpdate() { done::update(); }

}  // namespace ui
