#include <Arduino.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <stdio.h>
#include <string.h>

#include "app/favorites.h"
#include "app/settings.h"
#include "app/update_ticket.h"
#include "net/ota.h"
#include "board.h"
#include "lvgl_port.h"
#include "net/recipe_store.h"
#include "i18n.h"
#include "ui.h"
#include "xb_codes.h"

namespace ui {

State g;

namespace {
constexpr int kStack = 8;
Scr s_stack[kStack];
int s_depth = 0;
lv_obj_t* s_overlay = nullptr;
lv_obj_t* s_toast = nullptr;
uint32_t s_toastAt = 0;
bool s_dimmed = false, s_off = false;
uint32_t s_bootDown = 0;
bool s_bootLong = false;
bool s_bootWoke = false;

void gesture(lv_event_t* e) {
  if (lv_indev_get_gesture_dir(lv_indev_get_act()) == LV_DIR_RIGHT && ops(current()).backAllowed) back();
}

void load(Scr s) {
  if (s_depth > 0) {
    const ScreenOps& old = ops(s_stack[s_depth - 1]);
    if (old.leave) old.leave();
  }
  lv_obj_t* scr = screenBase();
  lv_obj_add_event_cb(scr, gesture, LV_EVENT_GESTURE, nullptr);
  ops(s).build(scr);
  attachBackChevron(scr, s);  // last child: above everything the screen built
  // LVGL 8.3 crashes (NULL deref in lv_scr_load_anim) when a new load starts while a
  // previous fade is still running, e.g. home() then go(Setup) back-to-back at boot.
  // Finish the pending load ourselves first.
  if (lv_disp_t* d = lv_disp_get_default()) {
    if (lv_obj_t* pending = d->scr_to_load) {
      lv_obj_t* old = lv_scr_act();
      const bool delOld = d->del_prev;
      lv_anim_del(pending, nullptr);
      lv_obj_set_pos(pending, 0, 0);
      lv_obj_remove_local_style_prop(pending, LV_STYLE_OPA, 0);
      d->scr_to_load = nullptr;
      d->del_prev = false;
      d->prev_scr = nullptr;
      lv_scr_load(pending);
      if (delOld && old && old != pending) lv_obj_del(old);
    }
  }
  lv_scr_load_anim(scr, LV_SCR_LOAD_ANIM_FADE_ON, theme::kTransitionMs, 0, true);  // old screen deleted
}

void closeOverlay(lv_event_t*) {
  if (s_overlay) {
    lv_obj_del(s_overlay);
    s_overlay = nullptr;
  }
}

void wake() {
  const settings::Ui u = settings::ui();
  if (s_off) hal::display().sleep(false);
  s_off = false;
  s_dimmed = false;
  hal::setTouchWakeOnly(false);
  hal::display().setBrightness(dispcfg::activeBrightness(u.brightLevel));
}

// Standby / off: the first touch only wakes the screen (lvgl_port swallows that press), it never
// clicks what is under the finger.
void power(uint32_t now) {
  const settings::Ui u = settings::ui();
  const uint32_t idle = now - hal::lastInputMs();
  const Scr c = current();
  // never dim or sleep during a brew, an armed load, or while brew progress is on screen
  const bool keepAwake = g.m.brew.active || g.m.load != xb::LoadState::None || c == Scr::Brew || c == Scr::Approve;
  const dispcfg::Power p = dispcfg::powerFor(idle, u.screenOffS, keepAwake);
  if (p == dispcfg::Power::Active) {
    if (s_dimmed || s_off) {
      wake();
      Serial.printf("[disp] wake (%s)\n", keepAwake ? "brew" : "input");
    }
    return;
  }
  if (p == dispcfg::Power::Off && !s_off) {
    hal::setTouchWakeOnly(true);
    hal::display().setBrightness(0);
    hal::display().sleep(true);
    s_off = true;
    Serial.printf("[disp] screen off after %us idle\n", unsigned(idle / 1000));
  } else if (p == dispcfg::Power::Standby && !s_dimmed && !s_off) {
    hal::setTouchWakeOnly(true);
    hal::display().setBrightness(dispcfg::standbyBrightness(u.standbyLevel, u.brightLevel));
    s_dimmed = true;
    Serial.printf("[disp] standby (backlight %u/16)\n", unsigned(dispcfg::standbySteps(u.standbyLevel, u.brightLevel)));
  }
}

void bootButton(uint32_t now) {
  const bool down = hal::bootButtonDown();
  if (down && !s_bootDown) {
    s_bootDown = now ? now : 1;
    s_bootLong = false;
    s_bootWoke = s_off || s_dimmed;
  } else if (down && !s_bootLong && now - s_bootDown > 3000) {
    s_bootLong = true;
    if (current() != Scr::Settings && (current() == Scr::Home || ops(current()).backAllowed) &&
        (current() != Scr::Update || upd::ticket.cancel(upd::ticket.latest()))) go(Scr::Settings);
  } else if (!down && s_bootDown) {
    if (!s_bootLong && !s_bootWoke) {
      if (s_overlay) closeOverlay(nullptr);
      else if (ops(current()).backAllowed) back();
    }
    s_bootDown = 0;
  }
  if (down) {
    hal::markInputActivity();
    if (s_off || s_dimmed) wake();
  }
}

// Auto language: re-resolve when a region signal may have appeared; rebuild a static screen.
void relang(const char* trigger) {
  if (!i18n::reevaluate(trigger)) return;
  const Scr c = current();
  if (c == Scr::Home || c == Scr::Recipes || c == Scr::Settings || c == Scr::Status || c == Scr::Detail ||
      c == Scr::Categories || c == Scr::Replace)
    replace(c);
}

// Global routing of app events (screen-independent rules).
void route(const AppEvent& e) {
  if (e.type == AppEvtType::WifiUp) relang("wifi up");
  else if (e.type == AppEvtType::LoginOk) relang("login");
  else if (e.type == AppEvtType::SyncDone) relang("sync");
  switch (e.type) {
    case AppEvtType::BrewStarted:
      if (current() != Scr::Brew) replace(Scr::Brew);  // dial-started brews too
      break;
    case AppEvtType::BrewTerminal:
      break;  // navigation is reconciled from the snapshot's terminal.seq (see tick)
    case AppEvtType::LoadAmbiguous: g.ambiguous = true; break;
    case AppEvtType::LoadArmed: g.ambiguous = false; break;
    case AppEvtType::Busy: toast(e.text); break;
    case AppEvtType::Toast: toast(e.text); break;
    case AppEvtType::SyncFailed: toast(e.text); break;
    case AppEvtType::SyncDone: {
      // XS-8: a completed sync is the truth about which recipes exist: drop favorites whose recipe
      // is gone (a logout / an unsynced store only hides them, see favoritesShown)
      const size_t dropped = favs::prune([](uint32_t id) {
        xb::Recipe r;
        return store::byId(id, r);
      });
      if (dropped) Serial.printf("[ui] favorites: %u dropped after sync (recipe gone), %u kept\n", unsigned(dropped),
                                 unsigned(favs::count()));
      char m[40];
      snprintf(m, sizeof m, i18n::tr("Synced %d recipes"), e.n);
      toast(m);
      break;
    }
    case AppEvtType::ImportDone: toast("Recipe imported"); break;
    case AppEvtType::ImportFailed: toast(e.text); break;
    case AppEvtType::LoginFailed: overlay("LOGIN FAILED", e.text, true); break;
    default: break;
  }
  const ScreenOps& o = ops(current());
  if (o.event) o.event(e);
}

}  // namespace

void applyDisplay() {
  hal::markInputActivity();  // a settings tap is input: stay (or become) active
  wake();
}

void logDisplay(const char* why) {
  const settings::Ui u = settings::ui();
  Serial.printf("[disp] brightness %u standby %u timeout %us (%s; backlight %u/16, standby %u/16, dim after %us)\n",
                unsigned(u.brightLevel), unsigned(u.standbyLevel), unsigned(u.screenOffS), why,
                unsigned(dispcfg::activeSteps(u.brightLevel)), unsigned(dispcfg::standbySteps(u.standbyLevel, u.brightLevel)),
                unsigned(dispcfg::dimAfterMs(u.screenOffS) / 1000));
}

namespace {
void tick(lv_timer_t*) {
  const uint32_t now = millis();
  if (xQueuePeek(g_q.machineSnap, &g.m, 0) == pdTRUE) g.haveM = true;
  if (xQueuePeek(g_q.netSnap, &g.n, 0) == pdTRUE) g.haveN = true;
  AppEvent e;
  while (xQueueReceive(g_q.appEvt, &e, 0) == pdTRUE) {
    if (e.type == AppEvtType::BrewStarted || e.type == AppEvtType::LoadArmed || e.type == AppEvtType::BrewTerminal)
      wake();
    route(e);
  }
  // Outcome navigation from the snapshot: immune to event/snapshot ordering and to a dropped
  // BrewTerminal event (postAppEvent never blocks).
  if (g.haveM && g.m.terminal.seq != g.terminalSeqSeen) {
    g.terminalSeqSeen = g.m.terminal.seq;  // seq 0 = none; only a real outcome increments it
    g.terminal = g.m.terminal;
    g.lastTerminal = uint8_t(g.terminal.phase);
    wake();
    replace(Scr::Done);
  }
  if (s_depth > 0 && ops(current()).update) ops(current()).update();
  if (s_toast && now - s_toastAt > 2500) {
    lv_obj_del(s_toast);
    s_toast = nullptr;
  }
  power(now);
  bootButton(now);
  // XS-10: an app that has run this long without a crash is confirmed (no rollback); after an
  // OTA boot, tell the user and let the Mac script see the new build come back.
  static bool s_otaChecked = false;
  if (!s_otaChecked && now >= ota::kHealthyMs) {
    s_otaChecked = true;
    const bool fromOta = ota::bootedFromOta();
    ota::markValidIfPending();
    if (fromOta) {
      toast("Updated");
      postNet(NetCmdType::OtaAnnounce);
    }
  }
}

void task(void*) {
  i18n::begin();
  lv_timer_create(tick, 100, nullptr);
  for (;;) {
    const uint32_t next = lv_timer_handler();  // ms until LVGL's next timer is due
    vTaskDelay(pdMS_TO_TICKS(next < 2 ? 2 : next > 5 ? 5 : next));
  }
}
}  // namespace

void relanguage() {
  const Scr c = current();
  if (c != Scr::Boot) replace(c);
}

Scr current() { return s_depth ? s_stack[s_depth - 1] : Scr::Boot; }

void go(Scr s) {
  if (s_depth == kStack) {  // drop the oldest entry
    memmove(s_stack, s_stack + 1, sizeof(Scr) * (kStack - 1));
    --s_depth;
  }
  load(s);
  s_stack[s_depth++] = s;
}

void replace(Scr s) {
  load(s);
  if (s_depth == 0) s_depth = 1;
  s_stack[s_depth - 1] = s;
}

// XS-6 follow-up 2: going back from the recipe detail or the send progress (Approve) means the
// user is done with that recipe: OUR armed, unstarted recipe is cancelled (the machine task decides,
// fire-and-forget; a running / paused brew is never touched). Leaving the Replace question is not
// here on purpose: 취소 there declines the replace and keeps the armed recipe.
void leaveCancel() {
  if (backCancelsArmed(current())) postMachine(MachineCmdType::LeaveCancel);
}

void back() {
  if (s_depth <= 1 || (current() == Scr::Update && !upd::ticket.cancel(upd::ticket.latest()))) return;
  leaveCancel();
  const Scr prev = s_stack[s_depth - 2];
  load(prev);
  --s_depth;
}

void home() {
  leaveCancel();
  load(Scr::Home);
  s_stack[0] = Scr::Home;
  s_depth = 1;
}

void start() { xTaskCreatePinnedToCore(task, "ui", 12288, nullptr, 2, nullptr, 1); }

void toast(const char* msg) {
  if (!msg || !msg[0]) return;
  if (s_toast) lv_obj_del(s_toast);
  s_toast = lv_obj_create(lv_layer_top());
  lv_obj_remove_style_all(s_toast);
  lv_obj_set_size(s_toast, 300, LV_SIZE_CONTENT);
  setBgColor(s_toast, theme::raised());
  lv_obj_set_style_bg_opa(s_toast, LV_OPA_COVER, 0);
  lv_obj_set_style_radius(s_toast, 16, 0);
  lv_obj_set_style_pad_all(s_toast, 10, 0);
  lv_obj_align(s_toast, LV_ALIGN_TOP_MID, 0, 70);
  lv_obj_t* l = label(s_toast, msg, theme::sans20(), theme::text());
  lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
  lv_obj_set_width(l, 280);
  lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
  s_toastAt = millis();
}

void overlay(const char* headline, const char* body, bool danger) {
  closeOverlay(nullptr);
  s_overlay = lv_obj_create(lv_layer_top());
  lv_obj_remove_style_all(s_overlay);
  lv_obj_set_size(s_overlay, theme::kSize, theme::kSize);
  setBgColor(s_overlay, theme::base());
  lv_obj_set_style_bg_opa(s_overlay, 158, 0);  // rgba(0,0,0,0.62)
  lv_obj_add_flag(s_overlay, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_t* disc = lv_obj_create(s_overlay);
  lv_obj_remove_style_all(disc);
  lv_obj_set_size(disc, theme::scale(380), theme::scale(380));
  lv_obj_center(disc);
  lv_obj_set_style_radius(disc, LV_RADIUS_CIRCLE, 0);
  setBgColor(disc, theme::surface());
  lv_obj_set_style_bg_opa(disc, LV_OPA_COVER, 0);
  lv_obj_clear_flag(disc, LV_OBJ_FLAG_SCROLLABLE);
  const lv_color_t c = danger ? theme::danger() : theme::warn();
  lv_obj_t* ic = dotIcon(disc, Icon::Error, 6, c);
  lv_obj_align(ic, LV_ALIGN_TOP_MID, 0, 40);
  lv_obj_t* h = micro(disc, headline, c);
  lv_obj_align(h, LV_ALIGN_TOP_MID, 0, 110);
  lv_obj_t* b = label(disc, body ? body : "", theme::sans20(), theme::text());
  lv_label_set_long_mode(b, LV_LABEL_LONG_WRAP);
  lv_obj_set_width(b, 280);
  lv_obj_set_style_text_align(b, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_align(b, LV_ALIGN_TOP_MID, 0, 150);
  lv_obj_t* p = pill(disc, "DISMISS", theme::text(), theme::onAccent(), 200, 64, closeOverlay, nullptr);
  lv_obj_align(p, LV_ALIGN_BOTTOM_MID, 0, -40);
}

bool loadRecipe(uint32_t id) {
  g.haveRecipe = store::byId(id, g.recipe);
  if (g.haveRecipe) g.selectedId = id;
  return g.haveRecipe;
}

void fmtTime(char* out, size_t n, uint32_t ms, bool valid) {
  if (!valid) {
    snprintf(out, n, "\xE2\x80\x93:\xE2\x80\x93\xE2\x80\x93");  // –:––
    return;
  }
  const uint32_t s = ms / 1000;
  snprintf(out, n, "%lu:%02lu", (unsigned long)(s / 60), (unsigned long)(s % 60));
}

void fmtRatio(char* out, size_t n, uint32_t totalMl, uint8_t dose) {
  if (!dose) { snprintf(out, n, "\xE2\x80\x93"); return; }
  const uint32_t x10 = (totalMl * 10 + dose / 2) / dose;
  if (x10 % 10) snprintf(out, n, "1:%lu.%lu", (unsigned long)(x10 / 10), (unsigned long)(x10 % 10));
  else snprintf(out, n, "1:%lu", (unsigned long)(x10 / 10));
}

lv_color_t recipeAccent(const xb::Recipe& r) {
  return r.cupType == 4 ? theme::teaAccent(r.accent) : theme::accent(r.accent);
}

const char* cupName(uint8_t c) {
  switch (c) {
    case 1: return "XPOD";
    case 2: return "OMNI";
    case 3: return "OTHER";
    case 4: return "TEA";
    default: return "?";
  }
}

const char* stateWord() {
  if (!g.haveM) return "STARTING";
  switch (g.m.link) {
    case LinkUi::Off: return "BLE OFF";
    case LinkUi::Scanning: return g.m.reconnecting ? "RECONNECTING" : "SEARCHING";
    case LinkUi::Connecting: return g.m.reconnecting ? "RECONNECTING" : "CONNECTING";
    case LinkUi::NotFound: return "NOT FOUND";
    case LinkUi::Unsupported: return "LINK TOO SMALL";
    case LinkUi::NoStatus: return "NO STATUS CHANNEL";
    case LinkUi::Paused: return "DISCONNECTED";  // XS-11: never a stale IDLE / RECONNECTING
    case LinkUi::Ready: break;
  }
  if (g.m.reconnecting) return "RECONNECTING";  // stale link: never a cached IDLE
  if (g.m.asleep) return "SLEEPING";            // 8009: the cached state is only a hint
  if (!g.m.stateKnown) return "NO STATE YET";
  if (g.m.brew.active) return "BREWING";
  const char* n = xb::stateName(g.m.state);
  if (!n) return "UNKNOWN";
  if (xb::isIdleState(g.m.state)) return "READY";
  return n;
}

}  // namespace ui
