// LVGL 8.3 display and touch glue, with partial draw buffers sized for the board.
#pragma once
#include <lvgl.h>

namespace hal {

bool lvglPortBegin();             // after boardBegin(); returns false if buffers fail
lv_indev_t* lvglTouchIndev();
// Last time (millis) a touch or the BOOT button was seen — drives dim / screen-off.
uint32_t lastInputMs();
void markInputActivity();

}  // namespace hal
