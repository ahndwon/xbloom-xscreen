#include "ota.h"

#include <Arduino.h>
#include <ArduinoOTA.h>
#include <ESPmDNS.h>
#include <MD5Builder.h>
#include <WiFi.h>
#include <esp_ota_ops.h>
#include <esp_random.h>

#include <memory>

#include "app/events.h"
#include "app/ota_secret.h"
#include "app/radio_arbiter.h"
#include "app/version.h"
#include "ota_flash_scope.h"
#include "portal.h"
#include "wifi_mgr.h"

// Rollback (CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE is on in the Arduino 2.0.14 SDK and our
// bootloader): keep Arduino's initArduino() from confirming a fresh OTA app at once; we confirm it
// after kHealthyMs of normal running (markValidIfPending).
extern "C" bool verifyRollbackLater() { return true; }

namespace ota {

namespace {
std::unique_ptr<ArduinoOTAClass> s_ota;  // one per window: ArduinoOTA keeps its password for life
St s_st = St::Off;
uint32_t s_deadline = 0;
uint8_t s_pct = 0;
int s_authFails = 0;
bool s_restart = false;
uint32_t s_restartAt = 0;
char s_msg[48] = "";
void (*s_publish)() = nullptr;
bool s_bootPending = false;     // this boot started as "pending verify" (a fresh OTA app)
uint32_t s_announceUntil = 0;
bool s_announcing = false;
bool s_ownsPortal = false;      // we raised radio::portalUp() for this window (web setup did not)

uint32_t rng() { return esp_random(); }

void setMsg(const char* m) { strlcpy(s_msg, m ? m : "", sizeof s_msg); }

const char* stateName(esp_ota_img_states_t st) {
  switch (st) {
    case ESP_OTA_IMG_NEW: return "new";
    case ESP_OTA_IMG_PENDING_VERIFY: return "pending verify";
    case ESP_OTA_IMG_VALID: return "valid";
    case ESP_OTA_IMG_INVALID: return "invalid";
    case ESP_OTA_IMG_ABORTED: return "aborted";
    default: return "undefined";
  }
}
}  // namespace

void begin() { otasecret::begin(); }

bool isOpen() { return s_st != St::Off && s_st != St::Failed; }

void open(void (*publish)(), bool (*pump)()) {
  s_publish = publish;
  if (isOpen()) return;
  if (s_announcing) {  // the post-update advert gives way to the window (same mDNS host)
    MDNS.end();
    s_announcing = false;
  }
  if (portal::mode() != portal::Mode::Off) {
    s_st = St::Failed;
    setMsg("Close Wi-Fi / web setup first");
    return;
  }
  // Same rule as web setup: refused while the machine holds the radio (staged / armed /
  // brewing); from here on loads are refused and the machine link is dropped.
  if (!radio::tryStartPortal()) {
    Serial.println("[ota] window refused: machine busy (staged / armed / brewing)");
    s_st = St::Failed;
    setMsg("Machine busy");
    return;
  }
  s_ownsPortal = true;
  s_st = St::Connecting;
  s_pct = 0;
  s_authFails = 0;
  setMsg("");
  if (publish) publish();
  Serial.println("[ota] window: connecting Wi-Fi");
  if (!wifi::staConnect(20000, pump)) {
    Serial.printf("[ota] window: Wi-Fi failed (status %d)\n", int(WiFi.status()));
    close("Wi-Fi connection failed");
    s_st = St::Failed;
    setMsg("Wi-Fi connection failed");
    return;
  }
  const char* code = otasecret::get(rng);
  MD5Builder md5;
  md5.begin();
  md5.add(code);
  md5.calculate();
  s_ota.reset(new ArduinoOTAClass());
  s_ota->setHostname(kHost);
  s_ota->setPort(kPort);
  s_ota->setPasswordHash(md5.toString().c_str());  // never unauthenticated
  s_ota->setRebootOnSuccess(false);                 // we restart after the screen said so
  s_ota->onStart([]() {
    s_st = St::Receiving;
    s_pct = 0;
    setMsg("");
    Serial.println("[ota] upload started (authenticated)");
    if (s_publish) s_publish();
  });
  s_ota->onProgress([](unsigned int done, unsigned int total) {
    // one tick per chunk (<= 1460 B): the upload runs in the Net task on core 0, and core 0's
    // idle task is watched by the task watchdog (5 s, panic) - never starve it
    vTaskDelay(1);
    const uint8_t p = total ? uint8_t(uint64_t(done) * 100 / total) : 0;
    if (p != s_pct) {
      s_pct = p;
      if (p % 10 == 0) Serial.printf("[ota] %u%%\n", unsigned(p));
      if (s_publish) s_publish();  // the Net task is inside the upload: publish from here
    }
  });
  s_ota->onEnd([]() {
    s_st = St::Done;
    s_pct = 100;
    Serial.println("[ota] upload complete, image verified - restarting into the new app");
    if (s_publish) s_publish();
  });
  s_ota->onError([](ota_error_t e) {
    if (e == OTA_AUTH_ERROR) {
      ++s_authFails;
      Serial.printf("[ota] wrong code (%d of %d)\n", s_authFails, kMaxAuthFails);
      setMsg("Wrong code");
      return;
    }
    Serial.printf("[ota] upload failed (error %d) - the running app is unchanged\n", int(e));
    s_st = St::Waiting;  // the window stays open for another try
    setMsg("Update failed - try again");
  });
  s_ota->begin();
  s_st = St::Waiting;
  s_deadline = millis() + kWindowMs;
  Serial.printf("[ota] window open: %s.local (%s) port %u for %lu min - code on the device screen\n", kHost,
                wifi::staIp(), unsigned(kPort), (unsigned long)(kWindowMs / 60000));
  if (publish) publish();
}

void close(const char* why) {
  if (s_ota) {
    s_ota->end();  // stops UDP and mDNS
    s_ota.reset();
  }
  if (!s_ownsPortal) {  // never opened (refused): nothing of ours to undo - web setup stays as it is
    if (s_st != St::Failed) s_st = St::Off;
    return;
  }
  s_ownsPortal = false;
  Serial.printf("[ota] window closed: %s\n", why);
  s_st = St::Off;
  s_pct = 0;
  setMsg(why);
  radio::setPortalUp(false);
  wifi::off();
  postAppEvent(AppEvtType::WifiDown);
  postMachine(MachineCmdType::Connect);
}

void announceLoop();
void loop() {
  announceLoop();
  if (!s_ota) return;
  if (s_restart) {
    if (int32_t(millis() - s_restartAt) >= 0) {
      Serial.println("[ota] restart");
      Serial.flush();
      ESP.restart();
    }
    return;
  }
  {
    [[maybe_unused]] otaflash::Scope flashPacing;
    s_ota->handle();  // blocks for the whole upload once one is authenticated
  }
  if (s_st == St::Done) {
    s_restart = true;
    s_restartAt = millis() + 1500;  // the screen shows "restarting" first
    return;
  }
  if (s_authFails >= kMaxAuthFails) {
    close("Wrong code too many times");
    return;
  }
  if (int32_t(millis() - s_deadline) >= 0) close("Window closed (10 min)");
}

void regenerate() {
  otasecret::begin();  // re-open is harmless; keeps the handle valid if begin() was skipped
  otasecret::regenerate(rng);
  Serial.println("[ota] new code made (the old one no longer works)");
  if (isOpen()) close("New code");
}

void fill(NetSnapshot& s) {
  s.otaState = uint8_t(s_st);
  s.otaPct = s_pct;
  s.otaLeftS = s_st == St::Waiting && int32_t(s_deadline - millis()) > 0 ? uint16_t((s_deadline - millis()) / 1000) : 0;
  s.otaCode[0] = 0;
  if (s_st == St::Waiting || s_st == St::Receiving) otasecret::format(otasecret::get(rng), s.otaCode);
  strlcpy(s.otaMsg, s_msg, sizeof s.otaMsg);
}

bool bootedFromOta() { return s_bootPending; }
bool announcing() { return s_announcing; }

void elfShort(char out[17]) {
  const esp_app_desc_t* d = esp_ota_get_app_description();
  for (int i = 0; i < 8; ++i) snprintf(out + 2 * i, 3, "%02x", d ? d->app_elf_sha256[i] : 0);
}

void announce(bool (*pump)()) {
  if (isOpen() || s_announcing) return;
  if (!radio::tryAcquire(radio::Owner::Net)) {
    Serial.println("[ota] announce skipped: machine busy");
    return;
  }
  if (!wifi::staConnect(20000, pump)) {
    radio::release(radio::Owner::Net);
    wifi::off();
    Serial.println("[ota] announce skipped: Wi-Fi failed");
    return;
  }
  char elf[17];
  elfShort(elf);
  MDNS.begin(kHost);
  MDNS.addService("xbloom", "tcp", kPort);
  MDNS.addServiceTxt("xbloom", "tcp", "ver", XB_FW_VERSION);
  MDNS.addServiceTxt("xbloom", "tcp", "elf", (const char*)elf);
  s_announcing = true;
  s_announceUntil = millis() + kAnnounceMs;
  radio::release(radio::Owner::Net);  // advertising only: the machine may take the radio back
  Serial.printf("[ota] back after the update: %s.local (%s) elf %s, announced for %lu s\n", kHost, wifi::staIp(), elf,
                (unsigned long)(kAnnounceMs / 1000));
}

void announceLoop() {
  if (s_announcing && int32_t(millis() - s_announceUntil) >= 0) {
    s_announcing = false;
    MDNS.end();
    if (!isOpen() && portal::mode() == portal::Mode::Off) wifi::off();  // web setup keeps its Wi-Fi
    Serial.println("[ota] announce over");
  }
}

void markValidIfPending() {
  const esp_partition_t* run = esp_ota_get_running_partition();
  esp_ota_img_states_t st;
  if (!run || esp_ota_get_state_partition(run, &st) != ESP_OK || st != ESP_OTA_IMG_PENDING_VERIFY) return;
  if (esp_ota_mark_app_valid_cancel_rollback() == ESP_OK)
    Serial.printf("[ota] new app on %s confirmed after %lu s of running (no rollback)\n", run->label,
                  (unsigned long)(kHealthyMs / 1000));
  else
    Serial.println("[ota] could not confirm the new app");
}

void logBootPartition() {
  const esp_partition_t* run = esp_ota_get_running_partition();
  esp_ota_img_states_t st = ESP_OTA_IMG_UNDEFINED;
  if (run) esp_ota_get_state_partition(run, &st);
  s_bootPending = st == ESP_OTA_IMG_PENDING_VERIFY;
  Serial.printf("[ota] running %s @0x%06lx (%s)%s\n", run ? run->label : "?", run ? (unsigned long)run->address : 0ul,
                stateName(st), st == ESP_OTA_IMG_PENDING_VERIFY ? " - confirmed after 20 s, else rolled back" : "");
}

}  // namespace ota
