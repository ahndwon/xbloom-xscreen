// SPDX-License-Identifier: MIT
#include "pins.h"

#if defined(XB_BOARD_TRGB21)
#include "st7701_rgb.h"

#include <Arduino.h>
#include <Wire.h>
#include <driver/gpio.h>
#include <atomic>
#include <esp_rom_sys.h>
#include <esp_timer.h>
#include <freertos/semphr.h>
#include <hal/gpio_ll.h>
#include <soc/gpio_struct.h>

#include "esp_lcd_rgb_panel_xb.h"
#include "st7701_init.h"
#include "trgb_expander.h"

// 1: before the last chunk of each LVGL refresh, wait for the panel's next frame-done (up to one
// ~30 ms frame at 10 MHz PCLK). It only orders the *last* chunk (earlier chunks are already in the
// framebuffer), so it barely reduced tearing but capped scrolling at ~16-33 fps. Off by default.
#ifndef XB_RGB_SYNC_LAST_FLUSH
#define XB_RGB_SYNC_LAST_FLUSH 0
#endif

namespace hal {
namespace {
constexpr auto kBacklight = gpio_num_t(XB_PIN_LCD_BL);
constexpr uint8_t kMaxBacklightSteps = 16;
portMUX_TYPE s_backlightMux = portMUX_INITIALIZER_UNLOCKED;

// Arduino-ESP32 2.0.x timings and GPIO order from LilyGO at 359c03f.
constexpr esp_lcd_rgb_timing_t panelTimings() {
  esp_lcd_rgb_timing_t t = {};
  t.pclk_hz = XB_RGB_PCLK_HZ;
  t.h_res = XB_LCD_W;
  t.v_res = XB_LCD_H;
  t.flags.pclk_active_neg = 1;
#ifdef XB_TRGB_PANEL_REV2
  t.hsync_pulse_width = 2;
  t.hsync_back_porch = 34;
  t.hsync_front_porch = 20;
  t.vsync_pulse_width = 2;
  t.vsync_back_porch = 20;
  t.vsync_front_porch = 50;
#else
  t.hsync_pulse_width = 1;
  t.hsync_back_porch = 30;
  t.hsync_front_porch = 50;
  t.vsync_pulse_width = 1;
  t.vsync_back_porch = 30;
  t.vsync_front_porch = 20;
#endif
  return t;
}
constexpr auto kTimings = panelTimings();
static_assert(kTimings.pclk_hz > 0, "XB_RGB_PCLK_HZ must be positive");
static_assert(XB_TRGB_INIT_I2C_HZ > 0, "XB_TRGB_INIT_I2C_HZ must be positive");

DRAM_ATTR StaticSemaphore_t s_otaVsyncStorage;
DRAM_ATTR SemaphoreHandle_t s_otaVsync;
DRAM_ATTR std::atomic<uint32_t> s_vsyncUs{0};
// Even the shortest configured back porch is over 1 ms at 10 MHz.
constexpr uint32_t kVsyncStartBudgetUs = 500;
std::atomic<bool> s_panelReady{false};

#if XB_RGB_SYNC_LAST_FLUSH
DRAM_ATTR StaticSemaphore_t s_frameSemaphoreStorage;
DRAM_ATTR SemaphoreHandle_t s_frameDone;
#endif

bool IRAM_ATTR frameDone(esp_lcd_panel_handle_t, esp_lcd_rgb_panel_event_data_t*, void*) {
  BaseType_t woke = pdFALSE;
  s_vsyncUs.store(uint32_t(esp_timer_get_time()), std::memory_order_relaxed);
  xSemaphoreGiveFromISR(s_otaVsync, &woke);
#if XB_RGB_SYNC_LAST_FLUSH
  xSemaphoreGiveFromISR(s_frameDone, &woke);
#endif
  return woke == pdTRUE;
}

#if XB_RGB_SYNC_LAST_FLUSH
constexpr uint32_t kClocksPerLine = kTimings.h_res + kTimings.hsync_pulse_width +
                                   kTimings.hsync_back_porch + kTimings.hsync_front_porch;
constexpr uint32_t kLinesPerFrame = kTimings.v_res + kTimings.vsync_pulse_width +
                                   kTimings.vsync_back_porch + kTimings.vsync_front_porch;
constexpr TickType_t kFrameTicks = uint64_t(kClocksPerLine) * kLinesPerFrame * configTICK_RATE_HZ /
                                  kTimings.pclk_hz;
constexpr TickType_t kMaxWaitTicks = pdMS_TO_TICKS(40);
#endif

template <size_t N>
bool writeInit(TrgbExpander& io, const PanelCommand (&table)[N]) {
  for (const auto& entry : table) {
    if (!io.transfer9(entry.reg)) return false;
    for (uint8_t i = 0; i < entry.size; ++i) {
      if (!io.transfer9(0x100 | entry.data[i])) return false;
    }
    // Let the idle task run during the several-second expander transfer.
    delay(entry.delayMs ? entry.delayMs : 1);
  }
  return true;
}

bool writePanelTable(TrgbExpander& io, bool use28InchPanel) {
  if (!io.reset(XB_IO_LCD_RST, 20, 10) ||
      !io.setLevel(XB_IO_LCD_CS, true) || !io.setMode(XB_IO_LCD_CS, true) ||
      !io.setLevel(XB_IO_LCD_SCK, true) || !io.setMode(XB_IO_LCD_SCK, true) ||
      !io.setMode(XB_IO_LCD_MOSI, true)) return false;
#ifdef XB_TRGB_PANEL_REV2
  (void)use28InchPanel;
  return writeInit(io, kInit21Rev2);
#else
  return use28InchPanel ? writeInit(io, kInit28) : writeInit(io, kInit21);
#endif
}

bool initRegisters(TrgbExpander& io, bool use28InchPanel) {
  Serial.printf("[lcd] initializing ST7701S over %u Hz I2C (backlight off)\n",
                unsigned(XB_TRGB_INIT_I2C_HZ));
  const bool ok = Wire.setClock(XB_TRGB_INIT_I2C_HZ) && writePanelTable(io, use28InchPanel);
  // Touch and Grove share this bus. The retry also uses the normal clock.
  if (!Wire.setClock(kTrgbI2cHz)) return false;
  if (ok) return true;
  Serial.println("[lcd] init transfer failed; resetting panel and retrying at 400 kHz");
  return writePanelTable(io, use28InchPanel);
}
}  // namespace

bool St7701Rgb::vsyncAvailable() {
  return s_panelReady.load(std::memory_order_acquire);
}

bool St7701Rgb::waitForVsync() {
  xSemaphoreTake(s_otaVsync, 0);
  const TickType_t started = xTaskGetTickCount();
  constexpr TickType_t timeout = pdMS_TO_TICKS(1000);
  TickType_t remaining = timeout;
  do {
    if (xSemaphoreTake(s_otaVsync, remaining) != pdTRUE) return false;
    const uint32_t edge = s_vsyncUs.load(std::memory_order_relaxed);
    if (uint32_t(esp_timer_get_time()) - edge <= kVsyncStartBudgetUs) return true;
    // A late wakeup can miss vertical blank on the Net task's core.
    const TickType_t elapsed = xTaskGetTickCount() - started;
    if (elapsed >= timeout) return false;
    remaining = timeout - elapsed;
  } while (true);
}

bool St7701Rgb::begin(TrgbExpander& io, bool use28InchPanel) {
  if (panel_) return true;
  if (gpio_set_level(kBacklight, 0) != ESP_OK ||
      gpio_set_direction(kBacklight, GPIO_MODE_OUTPUT) != ESP_OK) return false;
  if (!initRegisters(io, use28InchPanel)) {
    Serial.println("[lcd] ST7701S reset/SPI init failed");
    return false;
  }

  esp_lcd_rgb_panel_config_t config = {};
  config.clk_src = LCD_CLK_SRC_PLL160M;
  config.timings = kTimings;
  constexpr int dataPins[] = XB_RGB_DATA_PINS;
  config.data_width = sizeof dataPins / sizeof dataPins[0];
  memcpy(config.data_gpio_nums, dataPins, sizeof dataPins);
  config.disp_gpio_num = -1;
  config.hsync_gpio_num = XB_PIN_LCD_HSYNC;
  config.vsync_gpio_num = XB_PIN_LCD_VSYNC;
  config.de_gpio_num = XB_PIN_LCD_DE;
  config.pclk_gpio_num = XB_PIN_LCD_PCLK;
  config.psram_trans_align = 64;
  config.flags.fb_in_psram = true;
  s_otaVsync = xSemaphoreCreateBinaryStatic(&s_otaVsyncStorage);
  config.on_frame_trans_done = frameDone;
#if XB_RGB_SYNC_LAST_FLUSH
  s_frameDone = xSemaphoreCreateBinaryStatic(&s_frameSemaphoreStorage);
  if (!s_frameDone) return false;
#endif

  esp_err_t err = xb_lcd_new_rgb_panel(&config, &panel_);
  if (err == ESP_OK) {
    err = esp_lcd_panel_init(panel_);
    if (err == ESP_OK) {
      s_panelReady.store(true, std::memory_order_release);
      return true;
    }
    esp_lcd_panel_del(panel_);
    panel_ = nullptr;
  }
  Serial.printf("[lcd] RGB peripheral init failed: %s\n", esp_err_to_name(err));
  return false;
}

bool St7701Rgb::pushPixels(int x1, int y1, int x2, int y2, const uint16_t* pixels, bool last) {
  if (!panel_) return false;
#if XB_RGB_SYNC_LAST_FLUSH
  if (last && !sleeping_) {
    xSemaphoreTake(s_frameDone, 0);  // discard any notification for an earlier frame
    xSemaphoreTake(s_frameDone, min(kFrameTicks, kMaxWaitTicks));
  }
#else
  (void)last;
#endif
  // IDF 4.4 copies the rectangle to its PSRAM framebuffer and writes back the cache.
  return esp_lcd_panel_draw_bitmap(panel_, x1, y1, x2 + 1, y2 + 1, pixels) == ESP_OK;
}

void St7701Rgb::setBrightness(uint8_t level) {
  brightness_ = level;
  applyBacklight();
}

void St7701Rgb::sleep(bool on) {
  // Keep RGB scanout and touch active so the display can wake immediately.
  sleeping_ = on;
  applyBacklight();
}

void St7701Rgb::applyBacklight() {
  if (!panel_) return;
  const uint8_t target = sleeping_ ? 0 : (unsigned(brightness_) * kMaxBacklightSteps + 254) / 255;
  if (target == steps_) return;
  if (target == 0) {
    gpio_ll_set_level(&GPIO, kBacklight, 0);
    delay(5);  // AW9364 shuts down and resets its pulse counter after >3 ms low
    steps_ = 0;
    return;
  }
  if (steps_ == 0) {
    gpio_ll_set_level(&GPIO, kBacklight, 1);
    delayMicroseconds(30);  // AW9364 starts at maximum brightness
    steps_ = kMaxBacklightSteps;
  }
  const unsigned pulses = (kMaxBacklightSteps + steps_ - target) % kMaxBacklightSteps;
  if (pulses) {
    // Keep every low pulse inside the AW9364 dimming window under RTOS preemption.
    portENTER_CRITICAL(&s_backlightMux);
    for (unsigned i = 0; i < pulses; ++i) {
      gpio_ll_set_level(&GPIO, kBacklight, 0);
      esp_rom_delay_us(1);
      gpio_ll_set_level(&GPIO, kBacklight, 1);
      esp_rom_delay_us(1);
    }
    portEXIT_CRITICAL(&s_backlightMux);
  }
  steps_ = target;
}

}  // namespace hal
#endif
