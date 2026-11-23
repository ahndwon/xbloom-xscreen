#include "lvgl_port.h"

#include <Arduino.h>
#include <esp_heap_caps.h>

#include "board.h"
#include "pins.h"

namespace hal {

namespace {
constexpr int kBufRows = 116;
lv_disp_draw_buf_t s_drawBuf;
lv_disp_drv_t s_dispDrv;
lv_indev_drv_t s_touchDrv;
lv_indev_t* s_touchIndev = nullptr;
volatile uint32_t s_lastInput = 0;

void flushCb(lv_disp_drv_t* drv, const lv_area_t* a, lv_color_t* px) {
  display().pushPixels(a->x1, a->y1, a->x2, a->y2, reinterpret_cast<const uint16_t*>(px));
  lv_disp_flush_ready(drv);
}

// CO5300 needs even-aligned windows. Expand (never shrink) so no pixel is dropped; 466 is even,
// so x2|1 / y2|1 never leaves the panel.
void rounderCb(lv_disp_drv_t*, lv_area_t* a) {
  a->x1 &= ~1;
  a->y1 &= ~1;
  a->x2 |= 1;
  a->y2 |= 1;
}

void touchCb(lv_indev_drv_t*, lv_indev_data_t* data) {
  int16_t x, y;
  if (touchRead(x, y)) {
    data->point.x = x;
    data->point.y = y;
    data->state = LV_INDEV_STATE_PRESSED;
    s_lastInput = millis();
  } else {
    data->state = LV_INDEV_STATE_RELEASED;
  }
}
}  // namespace

bool lvglPortBegin() {
  lv_init();
  const size_t px = size_t(XB_LCD_W) * kBufRows;
  auto* b1 = static_cast<lv_color_t*>(heap_caps_malloc(px * sizeof(lv_color_t), MALLOC_CAP_SPIRAM));
  auto* b2 = static_cast<lv_color_t*>(heap_caps_malloc(px * sizeof(lv_color_t), MALLOC_CAP_SPIRAM));
  if (!b1 || !b2) {  // release the partial allocation; no display is registered
    heap_caps_free(b1);
    heap_caps_free(b2);
    return false;
  }
  lv_disp_draw_buf_init(&s_drawBuf, b1, b2, px);
  lv_disp_drv_init(&s_dispDrv);
  s_dispDrv.hor_res = XB_LCD_W;
  s_dispDrv.ver_res = XB_LCD_H;
  s_dispDrv.flush_cb = flushCb;
  s_dispDrv.rounder_cb = rounderCb;
  s_dispDrv.draw_buf = &s_drawBuf;
  s_dispDrv.full_refresh = 0;
  lv_disp_drv_register(&s_dispDrv);

  lv_indev_drv_init(&s_touchDrv);
  s_touchDrv.type = LV_INDEV_TYPE_POINTER;
  s_touchDrv.read_cb = touchCb;
  s_touchIndev = lv_indev_drv_register(&s_touchDrv);
  s_lastInput = millis();
  return true;
}

lv_indev_t* lvglTouchIndev() { return s_touchIndev; }
uint32_t lastInputMs() { return s_lastInput; }

}  // namespace hal
