// i18n_core.h — pure language logic (native-testable): translation lookup, the "Auto (region)"
// decision, and a UTF-8 sanitizer that replaces/drops codepoints the fonts cannot draw.
#pragma once
#include <cstddef>
#include <cstdint>

namespace i18n {

enum class Lang : uint8_t { En = 0, Ko = 1 };
enum class Pref : uint8_t { Auto = 0, En = 1, Ko = 2 };  // stored in NVS key "lang"

// Returns the Korean text for an exact English UI string, or `en` itself (also for En / unknown).
const char* translate(Lang l, const char* en);

// Signals for Auto, strongest first. Any may be null/empty/false.
struct RegionSignals {
  const char* accountCc = nullptr;   // country/area from the xBloom login response, if it has one
  const char* wifiCc = nullptr;      // 802.11d country of the AP we joined (esp_wifi_get_country)
  bool hangulRecipes = false;        // the synced account's recipe names contain Hangul
  const char* emailDomain = nullptr; // e.g. "naver.com"
};
// Korea -> Ko, anything else (or nothing known) -> En. `*via` names the deciding signal.
Lang decide(const RegionSignals& s, const char** via);
bool isKoreaCode(const char* cc);           // "KR", "KOR", "82", "+82", "Korea", "한국", "대한민국"
bool isKoreanEmailDomain(const char* domain);
bool containsHangul(const char* utf8);

// Decodes one UTF-8 codepoint at s (advances *len). Invalid bytes decode as U+FFFD, len 1.
uint32_t decodeUtf8(const char* s, size_t* len);

// Copies `in` to `out`, keeping every codepoint for which has(cp) is true. Unrenderable ones are
// replaced by an ASCII look-alike when one exists (dashes, quotes, ellipsis, fullwidth forms, ℃,
// NBSP), joiners/variation selectors are dropped, anything else (emoji, ...) is dropped.
// Returns the number of codepoints that were replaced or dropped.
using HasGlyph = bool (*)(uint32_t cp, void* ctx);
size_t sanitize(const char* in, char* out, size_t cap, HasGlyph has, void* ctx);

}  // namespace i18n
