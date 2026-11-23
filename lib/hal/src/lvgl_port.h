// lvgl_port.h — LVGL 8.3 display + input driver glue. Two partial draw buffers in PSRAM
// (2 x 466 x 116 RGB565), expanding even-alignment rounder, touch + BOOT button indev.
#pragma once
#include <lvgl.h>

namespace hal {

bool lvglPortBegin();             // after boardBegin(); returns false if buffers fail
lv_indev_t* lvglTouchIndev();
// Last time (millis) a touch or the BOOT button was seen — drives dim / screen-off.
uint32_t lastInputMs();

}  // namespace hal
