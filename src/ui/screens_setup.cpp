// Setup (SoftAP portal + Wi-Fi QR) and the paged on-screen keyboard (PLAN.md §6, "Keyboard").
#include <Arduino.h>
#include <stdio.h>
#include <string.h>

#include "app/actions.h"
#include "app/credential_slot.h"
#include "app/settings.h"
#include "ui.h"

namespace ui {

// ======================================================================== Setup
namespace setup {
lv_obj_t *s_qr, *s_ssid, *s_pass, *s_url, *s_msg;
char s_shown[64] = "";

void toKeyboard(lv_event_t*) { replace(Scr::Keyboard); }
void skip(lv_event_t*) { home(); }

void build(lv_obj_t* scr) {
  s_shown[0] = 0;
  postNet(NetCmdType::StartPortal);
  lv_obj_t* t = micro(scr, "SET UP WITH YOUR PHONE", theme::text());
  lv_obj_align(t, LV_ALIGN_CENTER, 0, -185);
  lv_obj_t* sq = lv_obj_create(scr);
  lv_obj_remove_style_all(sq);
  lv_obj_set_size(sq, 172, 172);
  lv_obj_set_style_bg_color(sq, theme::raised(), 0);
  lv_obj_set_style_bg_opa(sq, LV_OPA_COVER, 0);
  lv_obj_set_style_radius(sq, 20, 0);
  lv_obj_align(sq, LV_ALIGN_CENTER, 0, -80);
  lv_obj_clear_flag(sq, LV_OBJ_FLAG_SCROLLABLE);
  // white modules on a dark square would not scan; the QR itself is dark-on-white with a quiet zone
  s_qr = lv_qrcode_create(sq, 140, theme::base(), theme::text());
  lv_obj_set_style_border_color(s_qr, theme::text(), 0);
  lv_obj_set_style_border_width(s_qr, 8, 0);  // 4-module quiet zone at this size
  lv_obj_center(s_qr);
  lv_obj_t* grid = box(scr, theme::kSafe, LV_SIZE_CONTENT);
  lv_obj_align(grid, LV_ALIGN_CENTER, 0, 40);
  lv_obj_set_flex_flow(grid, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_flex_align(grid, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  micro(grid, "SSID", theme::dim());
  s_ssid = label(grid, "...", theme::sans20(), theme::text());
  micro(grid, "PASS", theme::dim());
  s_pass = label(grid, "...", theme::sans20(), theme::text());
  s_url = micro(grid, "THEN OPEN HTTP://192.168.4.1", theme::dim());
  s_msg = label(scr, "", theme::sans20(), theme::danger());
  lv_obj_set_width(s_msg, theme::scale(300));
  lv_obj_set_style_text_align(s_msg, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_align(s_msg, LV_ALIGN_CENTER, 0, 108);
  lv_obj_t* kb = pill(scr, "USE KEYBOARD INSTEAD", theme::text(), theme::onAccent(), theme::scale(260),
                      theme::kMinTouch, toKeyboard, nullptr);
  lv_obj_align(kb, LV_ALIGN_CENTER, 0, 150);
  lv_obj_t* sk = label(scr, "skip", theme::sans20(), theme::dim());
  lv_obj_add_flag(sk, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_set_ext_click_area(sk, 24);
  lv_obj_add_event_cb(sk, skip, LV_EVENT_CLICKED, nullptr);
  lv_obj_align(sk, LV_ALIGN_CENTER, 0, 198);
}

void update() {
  if (g.n.portalSsid[0] && strcmp(s_shown, g.n.portalSsid) != 0) {
    char q[96];
    snprintf(q, sizeof q, "WIFI:T:WPA;S:%s;P:%s;;", g.n.portalSsid, g.n.portalPass);
    lv_qrcode_update(s_qr, q, strlen(q));
    creds::zero(q, sizeof q);
    strlcpy(s_shown, g.n.portalSsid, sizeof s_shown);
    lv_label_set_text(s_ssid, g.n.portalSsid);
    lv_label_set_text(s_pass, g.n.portalPass);
  }
  lv_label_set_text(s_msg, g.n.lastErrText);
}

void event(const AppEvent& e) {
  if (e.type == AppEvtType::LoginOk) {
    toast("Logged in");
    home();
  }
}

void leave() { postNet(NetCmdType::StopPortal); }  // the passphrase is never reused
}  // namespace setup

// ======================================================================== Keyboard
// Paged keyboard: at most 6 keys per row, 3 rows per page (~52 x 58 px keys) — a documented
// exception to the 64 px rule, to be qualified on the panel (M5). The portal is the primary path.
namespace kbd {
enum Step { Ssid, WifiPass, Email, Password, Finished };
Step s_step = Ssid;
lv_obj_t *s_ta, *s_keys, *s_ctl, *s_title;
int s_page = 0;
char s_ssid[33] = "", s_email[96] = "";

// Six pages x 3 rows x 6 keys.
const char* const kPages[6][18] = {
    {"a", "b", "c", "d", "e", "f", "g", "h", "i", "j", "k", "l", "m", "n", "o", "p", "q", "r"},
    {"s", "t", "u", "v", "w", "x", "y", "z", ".", "-", "_", "@", "!", "?", "#", "$", "%", "&"},
    {"A", "B", "C", "D", "E", "F", "G", "H", "I", "J", "K", "L", "M", "N", "O", "P", "Q", "R"},
    {"S", "T", "U", "V", "W", "X", "Y", "Z", ",", ":", ";", "/", "*", "+", "=", "(", ")", "\""},
    {"1", "2", "3", "4", "5", "6", "7", "8", "9", "0", ".", "@", "'", "~", "^", "<", ">", "|"},
    {"[", "]", "{", "}", "\\", "`", "&", "%", "#", "!", "?", "$", "-", "_", ".", ",", ":", ";"},
};
const char* const kPageNames[6] = {"a-r", "s-z", "A-R", "S-Z", "123", "[]{"};
const char* s_map[22];

void wipeTa() {
  if (!s_ta) return;
  char* t = const_cast<char*>(lv_textarea_get_text(s_ta));
  if (t) creds::zero(t, strlen(t));  // overwrite the buffer before it is freed
  lv_textarea_set_text(s_ta, "");
}

void setMap() {
  int k = 0;
  for (int i = 0; i < 18; ++i) {
    if (i == 6 || i == 12) s_map[k++] = "\n";
    s_map[k++] = kPages[s_page][i];
  }
  s_map[k] = "";
  lv_btnmatrix_set_map(s_keys, s_map);
}

void prompt() {
  static const char* const titles[] = {"WI-FI NETWORK NAME", "WI-FI PASSWORD", "XBLOOM EMAIL", "XBLOOM PASSWORD"};
  lv_label_set_text(s_title, titles[s_step]);
  lv_textarea_set_password_mode(s_ta, s_step == WifiPass || s_step == Password);
  wipeTa();
}

void finishStep() {
  const char* t = lv_textarea_get_text(s_ta);
  switch (s_step) {
    case Ssid:
      if (!t[0]) return;
      strlcpy(s_ssid, t, sizeof s_ssid);
      s_step = WifiPass;
      break;
    case WifiPass:
      settings::setWifi(s_ssid, t);
      postNet(NetCmdType::WifiConnect);
      s_step = Email;
      break;
    case Email:
      if (!t[0]) return;
      strlcpy(s_email, t, sizeof s_email);
      s_step = Password;
      break;
    case Password:
      {
        // the queue item carries no credentials; slot and enqueue succeed or roll back together
        const bool ok = actions::requestLogin(s_email, t);
        creds::zero(s_email, sizeof s_email);
        wipeTa();
        s_step = Finished;
        toast(ok ? "Logging in..." : "Busy - log in again");
      }
      home();
      return;
    default: return;
  }
  prompt();
}

void keyCb(lv_event_t* e) {
  lv_obj_t* m = lv_event_get_target(e);
  const uint16_t id = lv_btnmatrix_get_selected_btn(m);
  const char* txt = lv_btnmatrix_get_btn_text(m, id);
  if (txt) lv_textarea_add_text(s_ta, txt);
}

void ctlCb(lv_event_t* e) {
  lv_obj_t* m = lv_event_get_target(e);
  const uint16_t id = lv_btnmatrix_get_selected_btn(m);
  switch (id) {
    case 0: s_page = (s_page + 1) % 6; setMap(); break;
    case 1: lv_textarea_add_char(s_ta, ' '); break;
    case 2: lv_textarea_del_char(s_ta); break;
    case 3: finishStep(); break;
  }
  static char pageLbl[12];
  snprintf(pageLbl, sizeof pageLbl, "%s", kPageNames[(s_page + 1) % 6]);
  static const char* ctlMap[] = {pageLbl, "SPACE", "DEL", "OK", ""};
  ctlMap[0] = pageLbl;
  lv_btnmatrix_set_map(s_ctl, ctlMap);
}

void skipCb(lv_event_t*) {
  wipeTa();
  if (s_step <= WifiPass) {
    s_step = Email;
    prompt();
  } else {
    home();
  }
}

void styleMatrix(lv_obj_t* m) {
  lv_obj_set_style_bg_opa(m, LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_width(m, 0, 0);
  lv_obj_set_style_pad_all(m, 2, 0);
  lv_obj_set_style_pad_gap(m, 4, 0);
  lv_obj_set_style_bg_color(m, theme::raised(), LV_PART_ITEMS);
  lv_obj_set_style_bg_color(m, theme::text(), LV_PART_ITEMS | LV_STATE_PRESSED);
  lv_obj_set_style_text_color(m, theme::text(), LV_PART_ITEMS);
  lv_obj_set_style_text_color(m, theme::onAccent(), LV_PART_ITEMS | LV_STATE_PRESSED);
  lv_obj_set_style_text_font(m, theme::sans28(), LV_PART_ITEMS);
  lv_obj_set_style_radius(m, 12, LV_PART_ITEMS);
  lv_obj_set_style_border_width(m, 0, LV_PART_ITEMS);
}

void build(lv_obj_t* scr) {
  s_step = Ssid;
  s_page = 0;
  s_title = micro(scr, "", theme::dim());
  lv_obj_align(s_title, LV_ALIGN_CENTER, 0, -185);
  s_ta = lv_textarea_create(scr);
  lv_textarea_set_one_line(s_ta, true);
  lv_obj_set_size(s_ta, theme::scale(300), 52);
  lv_obj_align(s_ta, LV_ALIGN_CENTER, 0, -140);
  lv_obj_set_style_bg_color(s_ta, theme::raised(), 0);
  lv_obj_set_style_text_color(s_ta, theme::text(), 0);
  lv_obj_set_style_text_font(s_ta, theme::sans20(), 0);
  lv_obj_set_style_border_color(s_ta, theme::control(), 0);
  lv_textarea_set_max_length(s_ta, 95);
  s_keys = lv_btnmatrix_create(scr);
  lv_obj_set_size(s_keys, theme::scale(360), 196);
  lv_obj_align(s_keys, LV_ALIGN_CENTER, 0, -6);
  styleMatrix(s_keys);
  lv_obj_add_event_cb(s_keys, keyCb, LV_EVENT_VALUE_CHANGED, nullptr);
  setMap();
  s_ctl = lv_btnmatrix_create(scr);
  lv_obj_set_size(s_ctl, theme::scale(340), theme::kMinTouch);
  lv_obj_align(s_ctl, LV_ALIGN_CENTER, 0, 128);
  styleMatrix(s_ctl);
  lv_obj_set_style_text_font(s_ctl, theme::dotoLabel(), LV_PART_ITEMS);
  static const char* ctlMap[] = {"s-z", "SPACE", "DEL", "OK", ""};
  lv_btnmatrix_set_map(s_ctl, ctlMap);
  lv_obj_add_event_cb(s_ctl, ctlCb, LV_EVENT_VALUE_CHANGED, nullptr);
  lv_obj_t* sk = label(scr, "skip", theme::sans20(), theme::dim());
  lv_obj_add_flag(sk, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_set_ext_click_area(sk, 24);
  lv_obj_add_event_cb(sk, skipCb, LV_EVENT_CLICKED, nullptr);
  lv_obj_align(sk, LV_ALIGN_CENTER, 0, 190);
  prompt();
}

void leave() {
  wipeTa();
  creds::zero(s_email, sizeof s_email);
  s_ta = nullptr;
}
}  // namespace kbd

void setupBuild(lv_obj_t* s) { setup::build(s); }
void setupUpdate() { setup::update(); }
void setupEvent(const AppEvent& e) { setup::event(e); }
void setupLeave() { setup::leave(); }
void keyboardBuild(lv_obj_t* s) { kbd::build(s); }
void keyboardLeave() { kbd::leave(); }

}  // namespace ui
