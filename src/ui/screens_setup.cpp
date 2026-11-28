// Setup (SoftAP portal + Wi-Fi QR) and the paged on-screen keyboard (PLAN.md §6, "Keyboard").
#include <Arduino.h>
#include <stdio.h>
#include <string.h>

#include "app/actions.h"
#include "app/credential_slot.h"
#include "app/settings.h"
#include "net/wifi_scan.h"
#include "ui.h"

namespace ui {
namespace {
void skipButton(lv_obj_t* scr, lv_event_cb_t cb) {
  lv_obj_t* sk = box(scr, theme::kMinTouch, theme::kMinTouch);
  lv_obj_add_flag(sk, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(sk, cb, LV_EVENT_CLICKED, nullptr);
  lv_obj_align(sk, LV_ALIGN_CENTER, 0, 199);
  lv_obj_center(label(sk, "skip", theme::sans20(), theme::dim()));
}
}  // namespace

// ======================================================================== Setup
namespace setup {
lv_obj_t *s_qr, *s_ssid, *s_pass;
char s_shown[64] = "";
char s_lastError[sizeof g.n.lastErrText] = "";

void toKeyboard(lv_event_t*) { replace(Scr::Keyboard); }
void skip(lv_event_t*) {
  postNet(NetCmdType::StopPortal);  // explicit; leave() posts it too (closing twice is a no-op)
  home();
}

void build(lv_obj_t* scr) {
  s_shown[0] = 0;
  s_lastError[0] = 0;
  postNet(NetCmdType::StartPortal);
  lv_obj_t* t = label(scr, "Set up with your phone", theme::sans20(), theme::text());
  lv_obj_align(t, LV_ALIGN_CENTER, 0, -185);
  lv_obj_t* sq = lv_obj_create(scr);
  lv_obj_remove_style_all(sq);
  lv_obj_set_size(sq, 172, 172);
  setBgColor(sq, theme::raised());
  lv_obj_set_style_bg_opa(sq, LV_OPA_COVER, 0);
  lv_obj_set_style_radius(sq, 20, 0);
  lv_obj_align(sq, LV_ALIGN_CENTER, 0, -87);
  lv_obj_clear_flag(sq, LV_OBJ_FLAG_SCROLLABLE);
  // white modules on a dark square would not scan; the QR itself is dark-on-white with a quiet zone
  s_qr = lv_qrcode_create(sq, 140, theme::base(), theme::text());
  lv_obj_set_style_border_color(s_qr, theme::text(), 0);
  lv_obj_set_style_border_width(s_qr, 8, 0);  // 4-module quiet zone at this size
  lv_obj_center(s_qr);
  lv_obj_t* grid = box(scr, theme::kSafe, LV_SIZE_CONTENT);
  lv_obj_align(grid, LV_ALIGN_TOP_MID, 0, theme::kCenter + 4);
  lv_obj_set_flex_flow(grid, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_flex_align(grid, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  s_ssid = label(grid, "SSID  ...", theme::sans20(), theme::text());
  s_pass = label(grid, "PASS  ...", theme::sans20(), theme::text());
  micro(grid, "THEN OPEN", theme::dim());
  label(grid, "http://192.168.4.1", theme::sans20(), theme::text());
  lv_obj_t* kb = pill(scr, "USE KEYBOARD INSTEAD", theme::text(), theme::onAccent(), theme::scale(286),
                      theme::kMinTouch, toKeyboard, nullptr);
  lv_obj_align(kb, LV_ALIGN_CENTER, 0, 132);
  skipButton(scr, skip);
}

void update() {
  if (g.n.portalSsid[0] && strcmp(s_shown, g.n.portalSsid) != 0) {
    char q[96];
    snprintf(q, sizeof q, "WIFI:T:WPA;S:%s;P:%s;;", g.n.portalSsid, g.n.portalPass);
    lv_qrcode_update(s_qr, q, strlen(q));
    creds::zero(q, sizeof q);
    strlcpy(s_shown, g.n.portalSsid, sizeof s_shown);
    lv_label_set_text_fmt(s_ssid, "SSID  %s", g.n.portalSsid);
    lv_label_set_text_fmt(s_pass, "PASS  %s", g.n.portalPass);
  }
  if (strcmp(s_lastError, g.n.lastErrText) != 0) {
    strlcpy(s_lastError, g.n.lastErrText, sizeof s_lastError);
    toast(s_lastError);
  }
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
// Network picker (Ssid step): scrollable list of scanned networks, 64 px rows, inside the safe square.
lv_obj_t* s_pick = nullptr;
lv_obj_t* s_pickArc = nullptr;
bool s_manual = false;        // "Other network..." chosen: type the SSID
wscan::List s_nets;           // copy shown in the picker (row user data = index)
uint32_t s_netsVer = UINT32_MAX;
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

void showPicker(bool on) {
  if (s_pick) (on ? lv_obj_clear_flag : lv_obj_add_flag)(s_pick, LV_OBJ_FLAG_HIDDEN);
  if (s_pickArc) (on ? lv_obj_clear_flag : lv_obj_add_flag)(s_pickArc, LV_OBJ_FLAG_HIDDEN);
  for (lv_obj_t* o : {s_ta, s_keys, s_ctl}) (on ? lv_obj_add_flag : lv_obj_clear_flag)(o, LV_OBJ_FLAG_HIDDEN);
}

void prompt() {
  static const char* const titles[] = {"WI-FI NETWORK NAME", "WI-FI PASSWORD", "XBLOOM EMAIL", "XBLOOM PASSWORD"};
  const bool picking = s_step == Ssid && !s_manual;
  setText(s_title, picking ? "CHOOSE WI-FI" : titles[s_step]);
  showPicker(picking);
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


// ---------------------------------------------------------------- network picker
constexpr int kPickW = 340, kPickH = 300, kRowH = 64;

void pickNet(const wscan::Net& n) {
  strlcpy(s_ssid, n.ssid, sizeof s_ssid);
  if (n.secured) {
    s_step = WifiPass;
  } else {
    settings::setWifi(s_ssid, "");
    postNet(NetCmdType::WifiConnect);
    toast("Connecting...");
    s_step = Email;
  }
  prompt();
}

void netRowCb(lv_event_t* e) {
  const uintptr_t i = reinterpret_cast<uintptr_t>(lv_event_get_user_data(e));
  if (i < s_nets.n) pickNet(s_nets.v[i]);
}
void otherCb(lv_event_t*) {
  s_manual = true;
  prompt();
}
void rescanCb(lv_event_t*) { postNet(NetCmdType::WifiScan, "1"); }

lv_obj_t* pickRow(const char* txt, const lv_font_t* f, lv_color_t c, lv_event_cb_t cb, void* ud) {
  lv_obj_t* r = lv_obj_create(s_pick);
  lv_obj_remove_style_all(r);
  lv_obj_set_size(r, lv_pct(100), kRowH);
  setBgColor(r, theme::raised());
  lv_obj_set_style_bg_color(r, theme::control(), LV_STATE_PRESSED);
  lv_obj_set_style_bg_opa(r, LV_OPA_COVER, 0);
  lv_obj_set_style_radius(r, 16, 0);
  lv_obj_set_style_pad_hor(r, 18, 0);
  lv_obj_clear_flag(r, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_add_flag(r, LV_OBJ_FLAG_SCROLL_ON_FOCUS);
  if (cb) {
    lv_obj_add_flag(r, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(r, cb, LV_EVENT_CLICKED, ud);
  }
  lv_obj_t* l = label(r, txt, f, c);
  lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
  lv_obj_set_width(l, kPickW - 36 - 52);
  lv_obj_align(l, LV_ALIGN_LEFT_MID, 0, 0);
  return r;
}

void addBars(lv_obj_t* row, int bars) {
  for (int i = 0; i < 4; ++i) {
    lv_obj_t* b = lv_obj_create(row);
    lv_obj_remove_style_all(b);
    const int h = 6 + i * 5;
    lv_obj_set_size(b, 5, h);
    lv_obj_set_style_radius(b, 1, 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    setBgColor(b, i < bars ? theme::text() : theme::control());
    lv_obj_align(b, LV_ALIGN_RIGHT_MID, -(3 - i) * 8, 10 - h / 2);
  }
}

void addLock(lv_obj_t* row) {
  // 12 x 16 padlock: hollow shackle over a solid body
  lv_obj_t* sh = lv_obj_create(row);
  lv_obj_remove_style_all(sh);
  lv_obj_set_size(sh, 9, 10);
  lv_obj_set_style_radius(sh, 4, 0);
  lv_obj_set_style_border_width(sh, 2, 0);
  lv_obj_set_style_border_color(sh, theme::dim(), 0);
  lv_obj_align(sh, LV_ALIGN_RIGHT_MID, -42, -5);
  lv_obj_t* bd = lv_obj_create(row);
  lv_obj_remove_style_all(bd);
  lv_obj_set_size(bd, 13, 10);
  lv_obj_set_style_radius(bd, 2, 0);
  lv_obj_set_style_bg_opa(bd, LV_OPA_COVER, 0);
  setBgColor(bd, theme::dim());
  lv_obj_align(bd, LV_ALIGN_RIGHT_MID, -40, 3);
}

void fillPicker() {
  uint32_t age = 0, ver = 0;
  const wscan::State st = wscan::snapshot(s_nets, age, ver);
  if (ver == s_netsVer) return;
  s_netsVer = ver;
  lv_obj_clean(s_pick);
  const char* head = st == wscan::State::Scanning ? "SCANNING..." : st == wscan::State::Failed ? "SCAN FAILED"
                     : s_nets.n ? "NEARBY NETWORKS" : st == wscan::State::Done ? "NO NETWORKS FOUND" : "SCANNING...";
  lv_obj_t* h = micro(s_pick, head, st == wscan::State::Failed ? theme::danger() : theme::dim());
  lv_obj_set_style_pad_ver(h, 6, 0);
  for (uint8_t i = 0; i < s_nets.n; ++i) {
    lv_obj_t* r = pickRow(s_nets.v[i].ssid, theme::sans20(), theme::text(), netRowCb,
                          reinterpret_cast<void*>(uintptr_t(i)));
    if (s_nets.v[i].secured) addLock(r);
    addBars(r, wscan::bars(s_nets.v[i].rssi));
  }
  pickRow("Other network...", theme::sans20(), theme::dim(), otherCb, nullptr);
  if (st != wscan::State::Scanning) pickRow("Rescan", theme::sans20(), theme::dim(), rescanCb, nullptr);
  lv_obj_update_layout(s_pick);
  scrollArcRefresh(s_pickArc);
}

void buildPicker(lv_obj_t* scr) {
  s_pick = lv_obj_create(scr);
  lv_obj_remove_style_all(s_pick);
  lv_obj_set_size(s_pick, kPickW, kPickH);
  lv_obj_align(s_pick, LV_ALIGN_CENTER, 0, -10);  // y -160..+140: inside the round safe area
  lv_obj_set_flex_flow(s_pick, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_flex_align(s_pick, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_row(s_pick, 8, 0);
  lv_obj_set_scroll_dir(s_pick, LV_DIR_VER);
  s_pickArc = scrollArc(scr, s_pick);
  s_netsVer = UINT32_MAX;
  fillPicker();
}

void update() {
  if (s_pick && !lv_obj_has_flag(s_pick, LV_OBJ_FLAG_HIDDEN)) fillPicker();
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
  s_manual = false;
  postNet(NetCmdType::WifiScan, "0");
  s_title = micro(scr, "", theme::dim());
  lv_obj_align(s_title, LV_ALIGN_CENTER, 0, -185);
  s_ta = lv_textarea_create(scr);
  lv_textarea_set_one_line(s_ta, true);
  lv_obj_set_size(s_ta, theme::scale(300), 52);
  lv_obj_align(s_ta, LV_ALIGN_CENTER, 0, -140);
  setBgColor(s_ta, theme::raised());
  setTextColor(s_ta, theme::text());
  lv_obj_set_style_text_font(s_ta, theme::sans20(), 0);
  lv_obj_set_style_border_width(s_ta, theme::kOutlineWidth, 0);
  lv_obj_set_style_border_color(s_ta, theme::control(), 0);
  lv_textarea_set_max_length(s_ta, 95);
  s_keys = lv_btnmatrix_create(scr);
  // 352 wide (x 64..415): clear of the shared left-edge back chevron's tap box (x 6..61), whose
  // y range the middle key rows share; keys stay ~55 x 61 px
  lv_obj_set_size(s_keys, 352, 196);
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
  buildPicker(scr);
  skipButton(scr, skipCb);
  prompt();
}

void leave() {
  wipeTa();
  creds::zero(s_email, sizeof s_email);
  s_ta = nullptr;
  s_pick = nullptr;
  s_pickArc = nullptr;
}
}  // namespace kbd

void setupBuild(lv_obj_t* s) { setup::build(s); }
void setupUpdate() { setup::update(); }
void setupEvent(const AppEvent& e) { setup::event(e); }
void setupLeave() { setup::leave(); }
void keyboardBuild(lv_obj_t* s) { kbd::build(s); }
void keyboardLeave() { kbd::leave(); }
void keyboardUpdate() { kbd::update(); }

}  // namespace ui
