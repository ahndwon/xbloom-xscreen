#pragma once
#include <cmath>
#include <cstring>
#include <initializer_list>

#include "xb_recipe.h"

// A valid, sendable two-pour spiral recipe (SYNTHESIZED).
inline xb::RecipeInput baseInput() {
  xb::RecipeInput in;
  in.id = 7;
  in.name = "Test";
  in.dose = 16;
  in.grinder = xb::GrinderInput::On;
  in.grind = 62;
  in.rpmPresent = true;
  in.rpm = 100;
  in.cupType = 2;
  in.model = 1;
  in.pourCount = 2;
  in.pours[0].ml = 35; in.pours[0].tempC = 90; in.pours[0].pauseS = 40; in.pours[0].pattern = 2; in.pours[0].flow = 3.0;
  in.pours[1].ml = 115; in.pours[1].tempC = 90; in.pours[1].pauseS = 5; in.pours[1].pattern = 2; in.pours[1].flow = 3.0;
  return in;
}

inline xb::Recipe podWith(std::initializer_list<xb::Pour> pours, uint8_t dose = 18, bool grinder = true,
                          uint8_t grind = 50, uint8_t rpm = 100) {
  xb::Recipe r;
  std::memset(&r, 0, sizeof r);
  r.doseG = dose;
  r.grinderOn = grinder;
  r.grind = grind;
  r.rpm = rpm;
  for (const auto& p : pours) r.pours[r.pourCount++] = p;
  return r;
}
