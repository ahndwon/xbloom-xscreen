// i18n.h — UI language on the device: preference (Auto/EN/KO in NVS), Auto resolution from region
// signals, translation and glyph sanitizing for every label (widgets.cpp label()/setText()).
#pragma once
#include <lvgl.h>
#include <stddef.h>

#include "i18n_core.h"

namespace i18n {

void begin();                     // after settings::begin(); resolves once (logs the decision)
Lang lang();
Pref pref();
void setPref(Pref p);             // persists; returns via reevaluate()
// Re-resolves Auto from the current signals. Returns true when the language changed (the caller
// rebuilds the visible screen). `trigger` is only for the log line.
bool reevaluate(const char* trigger);
const char* tr(const char* en);   // EN literal -> current language
// Translated + sanitized copy for a label drawn in `font` (drops/replaces undrawable glyphs).
const char* display(const char* txt, const lv_font_t* font, char* buf, size_t cap);

}  // namespace i18n
