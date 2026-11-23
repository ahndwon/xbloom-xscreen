// samples.h — built-in sample recipes (PLAN.md §5.5 fallback 4), so BLE can be exercised before any
// cloud work. Converted from xbloom-ble recipes/example-*.yaml (MIT, (c) 2026 Janczykkkko) into the
// manual schema; "agitation: true" on a spiral pour = vibration byte 02 (after), as xbloom-ble encodes it.
#pragma once

static const char* const kSampleRecipes[] = {
    R"({"name":"Example Washed","dose_g":16,"grind":62,"rpm":100,"cup":"omni","accent":0,"pours":[
      {"ml":45,"temp_c":93,"pattern":"spiral","agitate":"after","pause_s":40,"flow":3.0},
      {"ml":100,"temp_c":91,"pattern":"spiral","pause_s":10,"flow":3.2},
      {"ml":95,"temp_c":90,"pattern":"spiral","pause_s":5,"flow":3.2}]})",
    R"({"name":"Example Natural","dose_g":15,"grind":55,"rpm":110,"cup":"omni","accent":1,"pours":[
      {"ml":50,"temp_c":94,"pattern":"spiral","agitate":"after","pause_s":45,"flow":3.0},
      {"ml":100,"temp_c":92,"pattern":"spiral","pause_s":5,"flow":3.0},
      {"ml":90,"temp_c":90,"pattern":"spiral","pause_s":5,"flow":3.0}]})",
    R"({"name":"Example Iced","dose_g":18,"grind":58,"rpm":110,"cup":"omni","accent":3,"pours":[
      {"ml":50,"temp_c":94,"pattern":"spiral","agitate":"after","pause_s":35,"flow":3.0},
      {"ml":130,"temp_c":92,"pattern":"spiral","pause_s":5,"flow":3.0}]})",
};
#include "xb_recipe.h"
static constexpr uint32_t kSampleIdBase = xb::kSampleIdBase;
