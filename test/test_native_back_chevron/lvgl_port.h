#pragma once
#include <lvgl.h>
namespace hal {
lv_indev_t* lvglTouchIndev();
uint32_t lastInputMs();
void markInputActivity();
}  // namespace hal
