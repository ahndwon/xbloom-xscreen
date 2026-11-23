// xbloom-screen — firmware entry: bring-up order, queues and tasks (PLAN.md §1, §3).
//
// Safety invariant (PLAN.md §0): this firmware never starts a brew. Loading only arms the machine;
// brewing starts only when the user presses the control on the machine. Every outbound BLE byte
// passes the TxGate allowlist in lib/xbloom_proto/src/xb_txgate.cpp.
#include <Arduino.h>
#include <esp_heap_caps.h>
#include <freertos/FreeRTOS.h>

#include "app/events.h"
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

void setup() {
  Serial.begin(115200);
  settings::begin();
#ifdef XB_DEV_SEED
  {
    char ssid[33], pass[65];
    if (!settings::wifi(ssid, sizeof ssid, pass, sizeof pass)) settings::setWifi(XB_WIFI_SSID, XB_WIFI_PASS);
  }
#endif
  const settings::Ui u = settings::ui();

  // 1. power before any radio, 2. LCD_EN + panel, 3. touch
  const hal::BoardStatus bs = hal::boardBegin(u.noBattery);
  Serial.printf("[boot] psram=%d power=%d display=%d touch=%d\n", bs.psram, bs.power, bs.display, bs.touch);
  if (!hal::lvglPortBegin()) Serial.println("[boot] LVGL buffers failed");
  theme::apply();
  lv_obj_t* scr = ui::screenBase();
  ui::ops(ui::Scr::Boot).build(scr);
  lv_scr_load(scr);
  lv_timer_handler();
  for (int b = 0; b <= u.brightness; b += 16) {  // gentle ramp
    hal::display().setBrightness(uint8_t(b));
    delay(8);
  }
  hal::display().setBrightness(u.brightness);

  ui::bootStep(1, "STORAGE");
  g_q.machineCmd = xQueueCreate(8, sizeof(MachineCmd));
  g_q.netCmd = xQueueCreate(8, sizeof(NetCmd));
  g_q.appEvt = xQueueCreate(24, sizeof(AppEvent));
  g_q.machineSnap = xQueueCreate(1, sizeof(MachineSnapshot));
  g_q.netSnap = xQueueCreate(1, sizeof(NetSnapshot));
  g_q.bleRx = xMessageBufferCreate(4096);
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
