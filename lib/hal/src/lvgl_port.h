// LVGL 8.3 display and touch glue, with partial draw buffers sized for the board.
#pragma once
#include <lvgl.h>

namespace hal {

bool lvglPortBegin();             // after boardBegin(); returns false if buffers fail
lv_indev_t* lvglTouchIndev();
// Last time (millis) a touch or the BOOT button was seen — drives dim / screen-off.
uint32_t lastInputMs();
void markInputActivity();
// While the screen is dimmed or off the next touch only wakes it: that whole press (down..up) is
// reported to LVGL as released, so nothing under the finger is clicked.
void setTouchWakeOnly(bool on);

}  // namespace hal
