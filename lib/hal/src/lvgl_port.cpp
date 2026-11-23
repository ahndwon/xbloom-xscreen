#include "lvgl_port.h"

#include <Arduino.h>
#include <esp_heap_caps.h>

#include "board.h"
#include "pins.h"

namespace hal {

namespace {
#if defined(XB_BOARD_TRGB21)
constexpr int kBufRows = 24;
#else
constexpr int kBufRows = 116;
#endif
lv_disp_draw_buf_t s_drawBuf;
lv_disp_drv_t s_dispDrv;
lv_indev_drv_t s_touchDrv;
lv_indev_t* s_touchIndev = nullptr;
uint32_t s_lastInput = 0;
constexpr size_t kDrawPixels = size_t(XB_LCD_W) * kBufRows;

struct DrawBuffers {
  lv_color_t* first;
  lv_color_t* second;
};

DrawBuffers allocateDrawBuffers(uint32_t caps) {
  constexpr size_t bytes = kDrawPixels * sizeof(lv_color_t);
  auto* first = static_cast<lv_color_t*>(heap_caps_malloc(bytes, caps));
#if defined(XB_BOARD_TRGB21)
  // The RGB flush copies synchronously into the scanout framebuffer.
  return {first, nullptr};
#else
  if (!first) return {};
  auto* second = static_cast<lv_color_t*>(heap_caps_malloc(bytes, caps));
  if (second) return {first, second};
  heap_caps_free(first);
  return {};
#endif
}

void flushCb(lv_disp_drv_t* drv, const lv_area_t* a, lv_color_t* px) {
  display().pushPixels(a->x1, a->y1, a->x2, a->y2, reinterpret_cast<const uint16_t*>(px),
                       lv_disp_flush_is_last(drv));
  lv_disp_flush_ready(drv);
}

#if defined(XB_BOARD_AMOLED175)
// CO5300 needs even-aligned windows. Expand (never shrink) so no pixel is dropped; 466 is even,
// so x2|1 / y2|1 never leaves the panel.
void rounderCb(lv_disp_drv_t*, lv_area_t* a) {
  a->x1 &= ~1;
  a->y1 &= ~1;
  a->x2 |= 1;
  a->y2 |= 1;
}
#endif

void touchCb(lv_indev_drv_t*, lv_indev_data_t* data) {
  int16_t x, y;
  if (touchRead(x, y)) {
    data->point.x = x;
    data->point.y = y;
    data->state = LV_INDEV_STATE_PRESSED;
    markInputActivity();
  } else {
    data->state = LV_INDEV_STATE_RELEASED;
  }
}
}  // namespace

bool lvglPortBegin() {
  lv_init();
  DrawBuffers buffers = {};
#if defined(XB_BOARD_TRGB21)
  buffers = allocateDrawBuffers(MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA);
  if (!buffers.first) Serial.println("[lcd] internal LVGL buffer unavailable; using PSRAM");
#endif
  if (!buffers.first) buffers = allocateDrawBuffers(MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (!buffers.first) return false;

  lv_disp_draw_buf_init(&s_drawBuf, buffers.first, buffers.second, kDrawPixels);
  lv_disp_drv_init(&s_dispDrv);
  s_dispDrv.hor_res = XB_LCD_W;
  s_dispDrv.ver_res = XB_LCD_H;
  s_dispDrv.flush_cb = flushCb;
#if defined(XB_BOARD_AMOLED175)
  s_dispDrv.rounder_cb = rounderCb;
#endif
  s_dispDrv.draw_buf = &s_drawBuf;
  s_dispDrv.full_refresh = 0;
  if (!lv_disp_drv_register(&s_dispDrv)) {
    heap_caps_free(buffers.first);
    if (buffers.second) heap_caps_free(buffers.second);
    return false;
  }

  lv_indev_drv_init(&s_touchDrv);
  s_touchDrv.type = LV_INDEV_TYPE_POINTER;
  s_touchDrv.read_cb = touchCb;
  s_touchIndev = lv_indev_drv_register(&s_touchDrv);
  markInputActivity();
  return true;
}

lv_indev_t* lvglTouchIndev() { return s_touchIndev; }
uint32_t lastInputMs() { return s_lastInput; }
void markInputActivity() { s_lastInput = millis(); }

}  // namespace hal
