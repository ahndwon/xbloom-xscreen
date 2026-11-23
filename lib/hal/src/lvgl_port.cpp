#include "lvgl_port.h"

#include <Arduino.h>
#include <esp_heap_caps.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/task.h>

#include "lv_mem_psram.h"

#include "board.h"
#include "pins.h"

namespace hal {

namespace {
#if defined(XB_BOARD_TRGB21)
// Two 20-row internal buffers (2 x 19 KB): LVGL renders the next band while a core-0 task copies
// the previous one into the PSRAM framebuffer. Falls back to one 32-row buffer and a synchronous
// copy if internal RAM is short.
constexpr int kBufRows = 20;
constexpr int kSingleBufRows = 32;
#else
constexpr int kBufRows = 116;
#endif
lv_disp_draw_buf_t s_drawBuf;
lv_disp_drv_t s_dispDrv;
lv_indev_drv_t s_touchDrv;
lv_indev_t* s_touchIndev = nullptr;
uint32_t s_lastInput = 0;
constexpr size_t kDrawPixels = size_t(XB_LCD_W) * kBufRows;
size_t s_drawPixels = kDrawPixels;

struct DrawBuffers {
  lv_color_t* first;
  lv_color_t* second;
};

DrawBuffers allocateDrawBuffers(uint32_t caps) {
  constexpr size_t bytes = kDrawPixels * sizeof(lv_color_t);
#if defined(XB_BOARD_TRGB21)
  // Double buffering only with a comfortable internal reserve left for Wi-Fi + TLS + BLE.
  constexpr size_t kReserve = 160 * 1024;
  if ((caps & MALLOC_CAP_INTERNAL) && heap_caps_get_free_size(MALLOC_CAP_INTERNAL) >= 2 * bytes + kReserve) {
    auto* a = static_cast<lv_color_t*>(heap_caps_malloc(bytes, caps));
    auto* b = a ? static_cast<lv_color_t*>(heap_caps_malloc(bytes, caps)) : nullptr;
    if (a && b) {
      s_drawPixels = kDrawPixels;
      return {a, b};
    }
    heap_caps_free(a);
    heap_caps_free(b);
  }
  constexpr size_t singleBytes = size_t(XB_LCD_W) * kSingleBufRows * sizeof(lv_color_t);
  auto* first = static_cast<lv_color_t*>(heap_caps_malloc(singleBytes, caps));
  s_drawPixels = size_t(XB_LCD_W) * kSingleBufRows;
  return {first, nullptr};
#else
  auto* first = static_cast<lv_color_t*>(heap_caps_malloc(bytes, caps));
  if (!first) return {};
  auto* second = static_cast<lv_color_t*>(heap_caps_malloc(bytes, caps));
  if (second) return {first, second};
  heap_caps_free(first);
  return {};
#endif
}

// Optional render statistics: "[lvgl] fps ..." every 2 s while frames are being drawn (silent when
// the screen is static). Build with -D XB_LVGL_PERF_LOG=0 to remove.
#ifndef XB_LVGL_PERF_LOG
#define XB_LVGL_PERF_LOG 1
#endif
#if XB_LVGL_PERF_LOG
struct Perf {
  uint32_t windowStart = 0, lastFrame = 0, frames = 0, renderMs = 0, renderMax = 0, flushUs = 0, flushes = 0, px = 0;
} s_perf;

void monitorCb(lv_disp_drv_t*, uint32_t timeMs, uint32_t px) {
  xb_lv_render_end();
  Perf& p = s_perf;
  const uint32_t now = millis();
  // Idle gaps do not count: a window starts with the first frame after >0.5 s of no drawing.
  if (!p.windowStart || now - p.lastFrame > 500) { p = Perf(); p.windowStart = now; }
  p.lastFrame = now;
  ++p.frames;
  p.renderMs += timeMs;
  if (timeMs > p.renderMax) p.renderMax = timeMs;
  p.px += px;
  const uint32_t span = now - p.windowStart;
  if (span >= 2000) {
    Serial.printf("[lvgl] %.1f fps | refresh avg %lu ms max %lu ms | flush %lu us x%lu | %lu kpx/frame | %s, "
                  "lv internal %u B, free internal %u\n",
                  p.frames * 1000.0f / float(span), (unsigned long)(p.renderMs / p.frames),
                  (unsigned long)p.renderMax, (unsigned long)(p.flushes ? p.flushUs / p.flushes : 0),
                  (unsigned long)p.flushes, (unsigned long)(p.px / p.frames / 1000),
                  s_drawBuf.buf2 ? "2 bufs async" : "1 buf sync", unsigned(xb_lv_internal_used()),
                  unsigned(heap_caps_get_free_size(MALLOC_CAP_INTERNAL)));
    p = Perf();
    p.windowStart = p.lastFrame = now;
  }
}
#endif

void renderStartCb(lv_disp_drv_t*) { xb_lv_render_begin(); }

// Copy one rendered band into the scanout framebuffer, then hand the buffer back to LVGL.
void pushBand(lv_disp_drv_t* drv, const lv_area_t& a, const lv_color_t* px, bool last) {
#if XB_LVGL_PERF_LOG
  const uint32_t t0 = micros();
#endif
  display().pushPixels(a.x1, a.y1, a.x2, a.y2, reinterpret_cast<const uint16_t*>(px), last);
#if XB_LVGL_PERF_LOG
  s_perf.flushUs += micros() - t0;
  ++s_perf.flushes;
#endif
  lv_disp_flush_ready(drv);  // only clears draw_buf->flushing: safe from another task
}

#if defined(XB_BOARD_TRGB21)
struct FlushJob {
  lv_disp_drv_t* drv;
  lv_area_t area;
  const lv_color_t* px;
  bool last;
};
QueueHandle_t s_flushQ = nullptr;

void flushTask(void*) {
  FlushJob j;
  for (;;)
    if (xQueueReceive(s_flushQ, &j, portMAX_DELAY) == pdTRUE) pushBand(j.drv, j.area, j.px, j.last);
}
#endif

void flushCb(lv_disp_drv_t* drv, const lv_area_t* a, lv_color_t* px) {
#if defined(XB_BOARD_TRGB21)
  // Double-buffered: LVGL keeps rendering into the other buffer while core 0 copies this one.
  // LVGL never reuses a buffer before lv_disp_flush_ready, so this cannot tear the band.
  if (s_flushQ) {
    const FlushJob j = {drv, *a, px, lv_disp_flush_is_last(drv)};
    if (xQueueSend(s_flushQ, &j, pdMS_TO_TICKS(100)) == pdTRUE) return;
  }
#endif
  pushBand(drv, *a, px, lv_disp_flush_is_last(drv));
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

bool s_wakeOnly = false;  // set by the UI when it dims / turns off the screen (same task as LVGL)
bool s_swallow = false;   // the current press woke the screen: never deliver it

void touchCb(lv_indev_drv_t*, lv_indev_data_t* data) {
  int16_t x, y;
  if (touchRead(x, y)) {
    markInputActivity();
    if (s_wakeOnly) {
      s_wakeOnly = false;
      s_swallow = true;
    }
    if (s_swallow) {
      data->state = LV_INDEV_STATE_RELEASED;
      return;
    }
    data->point.x = x;
    data->point.y = y;
    data->state = LV_INDEV_STATE_PRESSED;
  } else {
    s_swallow = false;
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

  lv_disp_draw_buf_init(&s_drawBuf, buffers.first, buffers.second, s_drawPixels);
#if defined(XB_BOARD_TRGB21)
  if (buffers.second) {
    s_flushQ = xQueueCreate(1, sizeof(FlushJob));
    // Core 0 (LVGL runs on core 1); above the Net task, below the Wi-Fi/BLE stacks.
    if (!s_flushQ || xTaskCreatePinnedToCore(flushTask, "lvflush", 3072, nullptr, 4, nullptr, 0) != pdPASS) {
      if (s_flushQ) vQueueDelete(s_flushQ);
      s_flushQ = nullptr;  // flushCb copies synchronously instead (still correct)
    }
  }
  Serial.printf("[lcd] LVGL draw buffers: %s x %u rows, internal free after %u\n", buffers.second ? "2" : "1",
                unsigned(s_drawPixels / XB_LCD_W), unsigned(heap_caps_get_free_size(MALLOC_CAP_INTERNAL)));
#endif
  lv_disp_drv_init(&s_dispDrv);
  s_dispDrv.hor_res = XB_LCD_W;
  s_dispDrv.ver_res = XB_LCD_H;
  s_dispDrv.flush_cb = flushCb;
#if defined(XB_BOARD_AMOLED175)
  s_dispDrv.rounder_cb = rounderCb;
#endif
  s_dispDrv.draw_buf = &s_drawBuf;
  s_dispDrv.full_refresh = 0;
  s_dispDrv.render_start_cb = renderStartCb;
#if XB_LVGL_PERF_LOG
  s_dispDrv.monitor_cb = monitorCb;
#else
  s_dispDrv.monitor_cb = [](lv_disp_drv_t*, uint32_t, uint32_t) { xb_lv_render_end(); };
#endif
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
void setTouchWakeOnly(bool on) {
  s_wakeOnly = on;
  if (!on) return;
  s_swallow = false;
}

}  // namespace hal
