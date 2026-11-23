#include "net_task.h"

#include <Arduino.h>
#include <WiFi.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <time.h>

#include <new>

#include "app/credential_slot.h"
#include "app/events.h"
#include "app/radio_arbiter.h"
#include "app/settings.h"
#include "cloud_client.h"
#include "portal.h"
#include "recipe_store.h"
#include "wifi_mgr.h"

namespace net {

namespace {
constexpr uint32_t kPortalIdleMs = 10UL * 60UL * 1000UL;
constexpr uint32_t kPortalMaxMs = 30UL * 60UL * 1000UL;  // hard expiry, status polling cannot extend it
constexpr uint32_t kWebSetupMs = 10UL * 60UL * 1000UL;

xc::Session s_session;
char s_email[96] = "";
bool s_suspect = false;
bool s_syncing = false;
xc::CloudErr s_lastErr = xc::CloudErr::None;
char s_lastErrText[64] = "";
char s_apSsid[33] = "", s_apPass[17] = "";
uint32_t s_webSetupAt = 0;
WifiUi s_wifi = WifiUi::Off;
uint32_t s_portalCloseAt = 0;  // close the SoftAP portal shortly after a successful login

void maskEmail(const char* e, char* out, size_t cap) {
  const char* at = strchr(e, '@');
  if (!e[0]) { out[0] = 0; return; }
  if (!at || at == e) { strlcpy(out, "***", cap); return; }
  snprintf(out, cap, "%c***%s", e[0], at);
}

void setErr(xc::CloudErr e, const char* where, int http = 0, const char* info = nullptr) {
  s_lastErr = e;
  if (e == xc::CloudErr::None) { s_lastErrText[0] = 0; return; }
  if (e == xc::CloudErr::Http) snprintf(s_lastErrText, sizeof s_lastErrText, "%s: xBloom replied %d", where, http);
  else if (e == xc::CloudErr::Rejected && info && info[0]) snprintf(s_lastErrText, sizeof s_lastErrText, "%s: %s", where, info);
  else snprintf(s_lastErrText, sizeof s_lastErrText, "%s: %s", where, xc::cloudErrText(e));
}

bool keepWifi() { return portal::mode() != portal::Mode::Off; }

void wifiDoneIfIdle() {
  if (!keepWifi()) {
    wifi::off();
    s_wifi = WifiUi::Off;
    postAppEvent(AppEvtType::WifiDown);
  }
}

bool ensureOnline() {
  if (!wifi::staUp()) {
    s_wifi = WifiUi::Connecting;
    if (!wifi::staConnect(20000)) {
      s_wifi = WifiUi::Failed;
      setErr(xc::CloudErr::Network, "Wi-Fi");
      return false;
    }
    s_wifi = WifiUi::Up;
    postAppEvent(AppEvtType::WifiUp);
  }
  if (!wifi::syncTime(10000)) {
    setErr(xc::CloudErr::Time, "Clock");
    return false;
  }
  return true;
}

bool acquire(const char* what) {
  if (!radio::tryAcquire(radio::Owner::Net)) {
    postAppEvent(AppEvtType::Busy, 3, 0, "Busy brewing");
    char m[48];
    snprintf(m, sizeof m, "%s refused: busy brewing", what);
    portal::setStatus(m);
    return false;
  }
  return true;
}

// Bounded, allocation-checked collection of one sync (review #9). Duplicate ids keep the first
// row (review #7): an id names exactly one recipe.
struct SyncAcc {
  store::RecipeVec* v;
  bool overflow = false;
  int dupes = 0;
  const xc::Session* session;
  cloud::Result last;
};
void collect(void* ctx, const xb::Recipe& r) {
  SyncAcc* a = static_cast<SyncAcc*>(ctx);
  if (a->overflow) return;
  for (const auto& x : *a->v)
    if (x.id == r.id) { ++a->dupes; return; }
  if (a->v->size() >= store::kMaxAccountRecipes) { a->overflow = true; return; }
  try {
    a->v->push_back(r);
  } catch (...) {
    a->overflow = true;
  }
}

xc::PageResult fetchPage(void* ctx, int model, int page) {
  SyncAcc* a = static_cast<SyncAcc*>(ctx);
  xc::PageResult pr;
  if (a->overflow) {
    pr.env.err = xc::CloudErr::NoMemory;
    return pr;
  }
  a->last = cloud::listPage(*a->session, model, page, collect, a, pr);
  if (a->last.err != xc::CloudErr::None) {
    pr.env.err = a->last.err;
    pr.env.http = a->last.http;
  }
  if (a->overflow) pr.env.err = xc::CloudErr::NoMemory;
  return pr;
}

// Both partitions must complete or the previous cache stays (PLAN.md §5.3).
void doSync() {
  if (!s_session.valid()) { setErr(xc::CloudErr::Shape, "Sync", 0, nullptr); return; }
  cloud::clearAbort();  // before acquiring: an abort raised after this point always counts
  if (!acquire("Sync")) return;
  s_syncing = true;
  postAppEvent(AppEvtType::SyncStarted);
  auto finish = [&](bool failed) {
    if (failed) postAppEvent(AppEvtType::SyncFailed, uint8_t(s_lastErr), 0, s_lastErrText);
    s_syncing = false;
    radio::release(radio::Owner::Net);
    wifiDoneIfIdle();
  };
  if (!ensureOnline()) { finish(true); return; }
  if (cloud::aborted()) { setErr(xc::CloudErr::Network, "Sync", 0, nullptr); strlcpy(s_lastErrText, "Sync stopped: machine in use", sizeof s_lastErrText); finish(true); return; }
  store::RecipeVec* acc = new (std::nothrow) store::RecipeVec();
  if (!acc) { setErr(xc::CloudErr::NoMemory, "Sync"); finish(true); return; }
  SyncAcc sa{acc};
  sa.session = &s_session;
  xc::SyncOutcome o;
  try {
    o = xc::walkPartitions(fetchPage, &sa);
  } catch (...) {
    o = xc::SyncOutcome();
    o.err = xc::CloudErr::NoMemory;
  }
  bool ok = o.ok && !sa.overflow;
  if (!o.ok) {
    char where[24];
    snprintf(where, sizeof where, "%s list", o.failedModel == 2 ? "Original" : "Studio");
    setErr(o.err, where, sa.last.http, sa.last.info);
    if (o.err == xc::CloudErr::Rejected) s_suspect = true;  // token kept until replaced/logout
  } else if (sa.overflow) {
    setErr(xc::CloudErr::NoMemory, "Sync");
  }
  // A machine start during the final request/parse must not commit a "successful" sync.
  if (ok && cloud::aborted()) {
    ok = false;
    setErr(xc::CloudErr::Network, "Sync");
    strlcpy(s_lastErrText, "Sync stopped: machine in use", sizeof s_lastErrText);
  }
  if (ok && !store::replaceAccount(*acc, s_session.memberId, uint32_t(time(nullptr)))) {
    ok = false;  // storage failed: prior cache and collection kept
    setErr(xc::CloudErr::NoMemory, "Sync");
    strlcpy(s_lastErrText, "Sync: could not save recipes (storage)", sizeof s_lastErrText);
  }
  if (ok) {
    setErr(xc::CloudErr::None, "");
    s_suspect = false;
    postAppEvent(AppEvtType::SyncDone, 0, int16_t(acc->size()));
    const int skipped = o.unreadable + sa.dupes;
    if (skipped) {
      char m[48];
      snprintf(m, sizeof m, "%d recipes could not be read", skipped);
      postAppEvent(AppEvtType::Toast, 0, 0, m);
    }
    postAppEvent(AppEvtType::RecipesChanged);
  }
  delete acc;
  finish(!ok);
}

void doLogin() {
  char email[creds::kEmailMax + 1], pass[creds::kPassMax + 1];
  if (!creds::take(email, sizeof email, pass, sizeof pass)) {
    creds::zero(pass, sizeof pass);
    postAppEvent(AppEvtType::LoginFailed, uint8_t(xc::CloudErr::Format), 0, "No credentials");
    return;
  }
  if (!acquire("Login")) { creds::zero(pass, sizeof pass); return; }
  if (!ensureOnline()) {
    creds::zero(pass, sizeof pass);
    radio::release(radio::Owner::Net);
    postAppEvent(AppEvtType::LoginFailed, uint8_t(s_lastErr), 0, s_lastErrText);
    portal::setStatus(s_lastErrText);
    wifiDoneIfIdle();
    return;
  }
  xc::Session fresh;
  cloud::Result r = cloud::login(email, pass, fresh);  // zeroizes pass + body on every path
  creds::zero(pass, sizeof pass);
  radio::release(radio::Owner::Net);
  if (r.err != xc::CloudErr::None) {
    // Rejected = wrong credentials: nothing stored, no second attempt of any kind.
    setErr(r.err, "Login", r.http, r.info);
    postAppEvent(AppEvtType::LoginFailed, uint8_t(r.err), 0, s_lastErrText);
    portal::setStatus(s_lastErrText);
    creds::zero(email, sizeof email);
    wifiDoneIfIdle();
    return;
  }
  if (s_session.memberId && s_session.memberId != fresh.memberId) {
    store::clearAccount();  // a different account: as Logout first
  }
  s_session = fresh;
  strlcpy(s_email, email, sizeof s_email);
  creds::zero(email, sizeof email);
  settings::setSession(s_session, s_email);
  s_suspect = false;
  setErr(xc::CloudErr::None, "");
  postAppEvent(AppEvtType::LoginOk);
  portal::setStatus("Logged in, syncing recipes...");
  doSync();
  if (portal::mode() == portal::Mode::SoftAp && s_lastErr == xc::CloudErr::None) {
    portal::setStatus("Done. The setup network closes in 15 s.");
    s_portalCloseAt = millis() + 15000;
  }
}

void doImport(const char* arg) {
  char id[xb::kShareIdBytes + 1];
  if (!xc::parseShareId(arg, id, sizeof id)) {
    postAppEvent(AppEvtType::ImportFailed, 0, 0, "Invalid share link");
    return;
  }
  if (!acquire("Import")) return;
  if (!ensureOnline()) {
    radio::release(radio::Owner::Net);
    postAppEvent(AppEvtType::ImportFailed, uint8_t(s_lastErr), 0, s_lastErrText);
    wifiDoneIfIdle();
    return;
  }
  xb::Recipe r;
  cloud::Result res = cloud::detail(id, r);
  radio::release(radio::Owner::Net);
  if (res.err == xc::CloudErr::None) {
    r.id = store::nextLocalId();
    strlcpy(r.shareId, id, sizeof r.shareId);
    if (store::addLocal(r)) {
      postAppEvent(AppEvtType::ImportDone, 0, 0, r.name);
      postAppEvent(AppEvtType::RecipesChanged);
      portal::setStatus("Imported");
    } else {
      postAppEvent(AppEvtType::ImportFailed, 0, 0, "Could not save (storage)");
      portal::setStatus("Import failed: could not save");
    }
  } else {
    setErr(res.err, "Import", res.http, res.info);
    postAppEvent(AppEvtType::ImportFailed, uint8_t(res.err), 0, s_lastErrText);
    portal::setStatus(s_lastErrText);
  }
  wifiDoneIfIdle();
}

void startPortal() {
  // One synchronized transition: refused while the machine owns the radio, and from here on the
  // machine's load acquisition is refused (radio::tryAcquireForLoad) — no window between them.
  if (!radio::tryStartPortal()) {
    postAppEvent(AppEvtType::Busy, 3, 0, "Busy brewing");
    return;
  }
  if (!wifi::apStart(s_apSsid, s_apPass)) { radio::setPortalUp(false); return; }
  portal::start(portal::Mode::SoftAp);
  s_wifi = WifiUi::Portal;
  postAppEvent(AppEvtType::PortalUp);
  char ssid[33], pass[65];
  if (settings::wifi(ssid, sizeof ssid, pass, sizeof pass)) wifi::staConnect(15000);
  creds::zero(pass, sizeof pass);
}

void stopPortal() {
  portal::stop();
  creds::wipe();
  radio::setPortalUp(false);
  memset(s_apPass, 0, sizeof s_apPass);  // the passphrase is never reused
  s_apSsid[0] = 0;
  wifi::off();
  s_wifi = WifiUi::Off;
  postAppEvent(AppEvtType::PortalDown);
}

void publish() {
  NetSnapshot s = {};
  s.wifi = s_wifi;
  char ssid[33], pass[65];
  s.haveWifiCreds = settings::wifi(ssid, sizeof ssid, pass, sizeof pass);
  creds::zero(pass, sizeof pass);
  s.loggedIn = s_session.valid();
  s.sessionSuspect = s_suspect;
  maskEmail(s_email, s.emailMasked, sizeof s.emailMasked);
  s.syncing = s_syncing;
  s.lastSyncEpoch = store::lastSync();
  s.lastErr = uint8_t(s_lastErr);
  strlcpy(s.lastErrText, s_lastErrText, sizeof s.lastErrText);
  strlcpy(s.portalSsid, s_apSsid, sizeof s.portalSsid);
  strlcpy(s.portalPass, s_apPass, sizeof s.portalPass);
  strlcpy(s.staIp, wifi::staIp(), sizeof s.staIp);
  s.webSetup = portal::mode() == portal::Mode::StaWebSetup;
  strlcpy(s.webPin, portal::pin(), sizeof s.webPin);
  s.recipeCount = uint16_t(store::count(settings::ui().showOriginal));
  s.storeVersion = store::version();
  xQueueOverwrite(g_q.netSnap, &s);
}

void task(void*) {
  wifi::begin();
  wifi::restoreTimeFromRtc();
  settings::session(s_session, s_email, sizeof s_email);
  uint32_t lastPub = 0;
  for (;;) {
    NetCmd c;
    if (xQueueReceive(g_q.netCmd, &c, pdMS_TO_TICKS(portal::mode() != portal::Mode::Off ? 5 : 50)) == pdTRUE) {
      switch (c.type) {
        case NetCmdType::WifiConnect:
          s_wifi = WifiUi::Connecting;
          publish();
          if (wifi::staConnect(20000)) {
            s_wifi = keepWifi() ? WifiUi::Portal : WifiUi::Up;
            portal::setStatus("Wi-Fi connected");
            postAppEvent(AppEvtType::WifiUp);
            wifi::syncTime(10000);
          } else {
            s_wifi = WifiUi::Failed;
            portal::setStatus("Wi-Fi connection failed");
          }
          if (!keepWifi()) { wifi::off(); s_wifi = WifiUi::Off; }
          break;
        case NetCmdType::StartPortal: startPortal(); break;
        case NetCmdType::StopPortal: stopPortal(); break;
        case NetCmdType::Login: doLogin(); break;
        case NetCmdType::SyncRecipes: doSync(); break;
        case NetCmdType::AbortSync: cloud::abort(); break;
        case NetCmdType::ImportShare: doImport(c.arg); break;
        case NetCmdType::Logout:
          settings::logout();
          store::clearAccount();
          s_session = xc::Session();
          s_email[0] = 0;
          s_suspect = false;
          postAppEvent(AppEvtType::RecipesChanged);
          break;
        case NetCmdType::ForgetWifi:
          settings::forgetWifi();
          WiFi.disconnect(true, true);
          wifiDoneIfIdle();
          break;
        case NetCmdType::ForgetAll:
          if (radio::owner() == radio::Owner::Machine) {  // never reboot mid-brew
            postAppEvent(AppEvtType::Busy, 3, 0, "Busy brewing");
            break;
          }
          stopPortal();
          creds::wipe();
          settings::forgetEverything();
          store::clearAll();
          delay(300);
          ESP.restart();
          break;
        case NetCmdType::WebSetup:
          // Hold Net ownership for the whole bring-up, and mark setup open atomically against a
          // machine load before releasing it (loads stay disabled while web setup is open).
          if (!acquire("Web setup")) break;
          if (!radio::tryStartPortal()) { radio::release(radio::Owner::Net); break; }
          if (ensureOnline()) {
            portal::start(portal::Mode::StaWebSetup);
            s_webSetupAt = millis();
          } else {
            radio::setPortalUp(false);
            wifiDoneIfIdle();
          }
          radio::release(radio::Owner::Net);
          break;
        case NetCmdType::WebSetupOff:
          portal::stop();
          radio::setPortalUp(false);
          wifiDoneIfIdle();
          break;
      }
    }
    portal::loop();
    if (portal::mode() == portal::Mode::SoftAp &&
        (portal::idleMs() > kPortalIdleMs || portal::ageMs() > kPortalMaxMs || (s_portalCloseAt && int32_t(millis() - s_portalCloseAt) >= 0))) {
      s_portalCloseAt = 0;
      stopPortal();
    }
    if (portal::mode() == portal::Mode::StaWebSetup && millis() - s_webSetupAt > kWebSetupMs) {
      portal::stop();
      radio::setPortalUp(false);
      wifiDoneIfIdle();
    }
    if (millis() - lastPub > 250) {
      lastPub = millis();
      publish();
    }
  }
}
}  // namespace

void start() { xTaskCreatePinnedToCore(task, "net", 16384, nullptr, 1, nullptr, 0); }

}  // namespace net
