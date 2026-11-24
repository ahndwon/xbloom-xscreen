// The shared left-edge back chevron: which screens get it and what a tap does (ui.h).
#include "ui.h"

namespace ui {

namespace {
void toCategories() { go(Scr::Categories); }
void goBack() { back(); }
}  // namespace

// '<' is the standard back affordance at the left edge, while the back GESTURE is a right swipe
// (finger left -> right, like an iOS edge swipe); the glyph shows "where you go", not the finger.
// Home has no back: there the same '<' opens Categories, the page its left swipe opens.
void attachBackChevron(lv_obj_t* scr, Scr s) {
  if (s == Scr::Home) backChevron(scr, toCategories);
  else if (ops(s).backAllowed) backChevron(scr, goBack);
}

}  // namespace ui
