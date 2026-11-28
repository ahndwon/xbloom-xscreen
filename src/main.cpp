// xbloom-screen — firmware entry: bring-up order, queues and tasks (PLAN.md §1, §3).
//
// Safety invariant (PLAN.md §0): this firmware never starts a brew. Loading only arms the machine;
// brewing starts only when the user presses the control on the machine. Every outbound BLE byte
// passes the TxGate allowlist in lib/xbloom_proto/src/xb_txgate.cpp.
#include <Arduino.h>
#include <esp_system.h>
#include <esp_heap_caps.h>
#include <freertos/FreeRTOS.h>

#include "app/events.h"
#include "app/favorites.h"
#include "app/version.h"
#include "net/ota.h"
#include "app/radio_arbiter.h"
#include "app/settings.h"
#include "board.h"
#include "lvgl_port.h"
#include "machine/machine_task.h"
#include "net/net_task.h"
#include "net/recipe_store.h"
#include "ui/theme.h"
#include "ui/ui.h"

#ifdef XB_DEV_SEED
#if __has_include("secrets.h")
#include "secrets.h"
#else
#error "env:dev needs include/secrets.h (copy include/secrets.example.h)"
#endif
#endif

static void heapReport(const char* tag) {
  Serial.printf("[heap] %s internal free %u largest %u dma-largest %u psram free %u\n", tag,
                (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
                (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
                (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_DMA),
                (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
}

// Bring-up failed: never continue into code that depends on the failed part. With a working
// panel the reason is shown on screen; otherwise only on serial. No radio task is started.
[[noreturn]] static void haltDiagnostic(const char* why, bool uiUp) {
  if (uiUp) {
    lv_obj_t* scr = lv_obj_create(nullptr);
    lv_obj_set_style_bg_color(scr, lv_color_black(), 0);
    lv_obj_t* l = lv_label_create(scr);
    lv_obj_set_style_text_color(l, lv_color_white(), 0);
    lv_obj_set_width(l, theme::scale(320));
    lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_text_fmt(l, "BOOT FAILED\n%s\n\nBLE and Wi-Fi are off.\nSee serial log.", why);
    lv_obj_center(l);
    lv_scr_load(scr);
    hal::display().setBrightness(160);
  }
  for (;;) {
    Serial.printf("[boot] DIAGNOSTIC MODE: %s (radios off)\n", why);
    for (int i = 0; i < 200; ++i) {
      if (uiUp) lv_timer_handler();
      delay(10);
    }
  }
}

static const char* resetReasonName(esp_reset_reason_t r) {
  switch (r) {
    case ESP_RST_POWERON: return "power-on";
    case ESP_RST_SW: return "software restart";
    case ESP_RST_PANIC: return "PANIC (crash)";
    case ESP_RST_INT_WDT: return "interrupt watchdog";
    case ESP_RST_TASK_WDT: return "task watchdog";
    case ESP_RST_WDT: return "watchdog";
    case ESP_RST_BROWNOUT: return "brownout";
    case ESP_RST_DEEPSLEEP: return "deep sleep";
    default: return "other";
  }
}

void setup() {
  Serial.begin(115200);
  Serial.printf("[boot] xbloom-screen %s, reset reason: %s (%d)\n", XB_FW_VERSION, resetReasonName(esp_reset_reason()),
                int(esp_reset_reason()));
  settings::begin();
  favs::begin();  // XS-8: NVS namespace "xbfav", nothing else
  ota::begin();   // XS-10: NVS namespace "xbota" (the update code), nothing else
  ota::logBootPartition();
#ifdef XB_DEV_SEED
  {
    char ssid[33], pass[65];
    if (!settings::wifi(ssid, sizeof ssid, pass, sizeof pass)) settings::setWifi(XB_WIFI_SSID, XB_WIFI_PASS);
  }
#endif
  const settings::Ui u = settings::ui();

  const hal::BoardStatus bs = hal::boardBegin(u.noBattery);
  Serial.printf("[boot] psram=%d power=%d display=%d touch=%d\n", bs.psram, bs.power, bs.display, bs.touch);
  if (!bs.psram) haltDiagnostic("PSRAM not found", false);   // LVGL buffers and caches live there
  if (!bs.display) haltDiagnostic(bs.power ? "display init failed" : hal::powerFailureReason(u.noBattery), false);
  if (!hal::lvglPortBegin()) haltDiagnostic("LVGL buffers failed", false);
#if defined(XB_BOARD_TRGB21)
  heapReport("LVGL init");
#endif
  if (!bs.power) haltDiagnostic(hal::powerFailureReason(u.noBattery), true);
  theme::apply();
  lv_obj_t* scr = ui::screenBase();
  ui::ops(ui::Scr::Boot).build(scr);
  lv_scr_load(scr);
  lv_timer_handler();
  const uint8_t bright = dispcfg::activeBrightness(u.brightLevel);
  for (int b = 0; b <= bright; b += 16) {  // gentle ramp
    hal::display().setBrightness(uint8_t(b));
    delay(8);
  }
  hal::display().setBrightness(bright);
  ui::logDisplay("boot");

  ui::bootStep(1, "STORAGE");
  g_q.machineCmd = xQueueCreate(8, sizeof(MachineCmd));
  g_q.netCmd = xQueueCreate(8, sizeof(NetCmd));
  g_q.appEvt = xQueueCreate(24, sizeof(AppEvent));
  g_q.machineSnap = xQueueCreate(1, sizeof(MachineSnapshot));
  g_q.netSnap = xQueueCreate(1, sizeof(NetSnapshot));
  g_q.bleRx = xMessageBufferCreate(8192);  // weight streams ~20 frames/s at idle too
  if (!g_q.machineCmd || !g_q.netCmd || !g_q.appEvt || !g_q.machineSnap || !g_q.netSnap || !g_q.bleRx)
    haltDiagnostic("out of memory (queues)", true);
  radio::begin();
  {
    xc::Session s;
    char email[96];
    settings::session(s, email, sizeof email);
    store::begin(s.memberId);
  }

  ui::bootStep(2, "WI-FI");
  net::start();
  ui::bootStep(3, "BLE");
  machine::start();
  ui::bootStep(4, "READY");
  delay(400);
  heapReport("boot");

  char ssid[33], pass[65];
  const bool haveWifi = settings::wifi(ssid, sizeof ssid, pass, sizeof pass);
  memset(pass, 0, sizeof pass);
  xc::Session s;
  char email[96];
  const bool loggedIn = settings::session(s, email, sizeof email);
  // First run: no Wi-Fi and no account -> Setup; otherwise Home (samples always exist).
  if (!haveWifi && !loggedIn) {
    ui::home();
    ui::go(ui::Scr::Setup);
  } else {
    ui::home();
    // Saved Wi-Fi (NVS) + account: refresh recipes once at boot; Wi-Fi switches off again after.
    if (haveWifi && loggedIn) {
      Serial.println("[boot] saved Wi-Fi + account: one recipe sync at boot");
      postNet(NetCmdType::SyncRecipes);
    }
  }
  ui::start();
}

void loop() {
  static uint32_t last = 0;
  if (millis() - last > 5000) {  // bench visibility of the §3 thresholds
    last = millis();
#ifdef XB_BENCH
    heapReport("run");
#endif
  }
  vTaskDelay(pdMS_TO_TICKS(100));
}
