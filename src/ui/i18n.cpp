#include "i18n.h"

#include <Arduino.h>
#include <WiFi.h>
#include <esp_wifi.h>
#include <string.h>

#include "app/settings.h"
#include "net/recipe_store.h"
#include "ui.h"

namespace i18n {

namespace {
Lang s_lang = Lang::En;
Pref s_pref = Pref::Auto;

bool hasGlyph(uint32_t cp, void* ctx) {
  const lv_font_t* f = static_cast<const lv_font_t*>(ctx);
  if (!f) return true;
  lv_font_glyph_dsc_t d;
  return lv_font_get_glyph_dsc(f, &d, cp, 0) && !d.is_placeholder;
}

bool wifiCountry(char* cc) {
  cc[0] = 0;
  if (WiFi.status() != WL_CONNECTED) return false;
  wifi_country_t c;
  if (esp_wifi_get_country(&c) != ESP_OK) return false;
  if (!c.cc[0] || !c.cc[1]) return false;
  cc[0] = c.cc[0];
  cc[1] = c.cc[1];
  cc[2] = 0;
  // "CN" is the driver default and "01" the world-safe mode: neither says where we are.
  if (!strcmp(cc, "CN") || !strcmp(cc, "01")) { cc[0] = 0; return false; }
  return true;
}

bool hangulInRecipes() {
  const size_t n = store::count(false);
  xb::Recipe r;
  for (size_t i = 0; i < n && i < 80; ++i)
    if (store::at(i, false, r) && r.source == uint8_t(xb::Source::Cloud) && containsHangul(r.name)) return true;
  return false;
}
}  // namespace

Lang lang() { return s_lang; }
Pref pref() { return s_pref; }
const char* tr(const char* en) { return translate(s_lang, en); }

bool reevaluate(const char* trigger) {
  const Lang was = s_lang;
  if (s_pref == Pref::En) {
    s_lang = Lang::En;
  } else if (s_pref == Pref::Ko) {
    s_lang = Lang::Ko;
  } else {
    char acc[24] = {0}, wcc[4] = {0}, dom[48] = {0};
    settings::region(acc, sizeof acc);
    wifiCountry(wcc);
    if (ui::g.haveN) {
      const char* at = strchr(ui::g.n.emailMasked, '@');
      if (at) strlcpy(dom, at + 1, sizeof dom);
    }
    RegionSignals s;
    s.accountCc = acc;
    s.wifiCc = wcc;
    s.hangulRecipes = hangulInRecipes();
    s.emailDomain = dom;
    const char* via = "";
    s_lang = decide(s, &via);
    static Lang lastLogged = Lang(0xFF);
    static const char* lastVia = nullptr;
    if (lastLogged != s_lang || lastVia != via) {
      const char* val = s.accountCc[0] && !strcmp(via, "xBloom account region") ? s.accountCc
                        : s.wifiCc[0] && !strcmp(via, "Wi-Fi country code")     ? s.wifiCc
                        : !strcmp(via, "account email domain")                 ? s.emailDomain
                                                                                : "";
      Serial.printf("[i18n] auto -> %s via %s%s%s%s (trigger: %s)\n", s_lang == Lang::Ko ? "ko" : "en", via,
                    val[0] ? " (" : "", val, val[0] ? ")" : "", trigger);
      lastLogged = s_lang;
      lastVia = via;
    }
  }
  if (s_pref != Pref::Auto && was != s_lang)
    Serial.printf("[i18n] manual -> %s\n", s_lang == Lang::Ko ? "ko" : "en");
  return was != s_lang;
}

void begin() {
  const uint8_t p = settings::ui().lang;
  s_pref = p == 1 ? Pref::En : p == 2 ? Pref::Ko : Pref::Auto;
  reevaluate("boot");
}

void setPref(Pref p) {
  s_pref = p;
  settings::Ui u = settings::ui();
  u.lang = uint8_t(p);
  settings::setUi(u);
}

const char* display(const char* txt, const lv_font_t* font, char* buf, size_t cap) {
  const char* t = tr(txt ? txt : "");
  const size_t dropped = sanitize(t, buf, cap, hasGlyph, const_cast<lv_font_t*>(font));
  // Diagnostics: which on-screen text lost glyphs (or carries literal '?' runs), first 24 only.
  static uint8_t logged = 0;
  if ((dropped || strstr(buf, "??")) && logged < 24) {
    ++logged;
    Serial.printf("[i18n] glyphs: %u replaced/dropped, font line_height %d: \"%s\" -> \"%s\"\n", unsigned(dropped),
                  font ? int(font->line_height) : -1, t, buf);
  }
  return buf;
}

}  // namespace i18n
