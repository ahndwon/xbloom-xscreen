#include "net_task.h"
#include "email_mask.h"

#include <Arduino.h>
#include <WiFi.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <time.h>

#include <new>

#include "app/actions.h"
#include "app/credential_slot.h"
#include "app/events.h"
#include "app/radio_arbiter.h"
#include "app/settings.h"
#include "cloud_client.h"
#include "ota.h"
#include "portal.h"
#include "recipe_store.h"
#include "self_update.h"
#include "wifi_mgr.h"
#include "wifi_scan.h"

namespace net {

namespace {
constexpr uint32_t kPortalIdleMs = 10UL * 60UL * 1000UL;
constexpr uint32_t kPortalMaxMs = 30UL * 60UL * 1000UL;  // hard expiry, status polling cannot extend it

xc::Session s_session;
char s_email[96] = "";
bool s_suspect = false;
bool s_syncing = false;
xc::CloudErr s_lastErr = xc::CloudErr::None;
char s_lastErrText[64] = "";
char s_apSsid[33] = "", s_apPass[17] = "";
WifiUi s_wifi = WifiUi::Off;
uint32_t s_portalCloseAt = 0;  // close the SoftAP portal shortly after a successful login

void maskEmail(const char* e, char* out, size_t cap) { emailmask::mask(e, out, cap); }

void setErr(xc::CloudErr e, const char* where, int http = 0, const char* info = nullptr) {
  s_lastErr = e;
  if (e == xc::CloudErr::None) { s_lastErrText[0] = 0; return; }
  if (e == xc::CloudErr::Http) snprintf(s_lastErrText, sizeof s_lastErrText, "%s: xBloom replied %d", where, http);
  else if (e == xc::CloudErr::Rejected && info && info[0]) snprintf(s_lastErrText, sizeof s_lastErrText, "%s: %s", where, info);
  else snprintf(s_lastErrText, sizeof s_lastErrText, "%s: %s", where, xc::cloudErrText(e));
}

bool keepWifi() { return portal::mode() != portal::Mode::Off || ota::isOpen() || ota::announcing(); }
void publish();

// Wait callback for Wi-Fi connect / SNTP while the portal is up: keeps the web server and captive
// DNS answering (the phone otherwise sees a dead network for up to 30 s). Not re-entrant into the
// server: these waits are only ever entered from queued commands, never from a request handler.
bool pump() {
  static uint32_t lastPub = 0;
  portal::loop();
  if (millis() - lastPub > 250) {
    lastPub = millis();
    publish();
  }
  return false;
}
bool pumpAborted() { return pump() || cloud::aborted(); }

void wifiDoneIfIdle() {
  if (!keepWifi()) {
    wifi::off();
    s_wifi = WifiUi::Off;
    postAppEvent(AppEvtType::WifiDown);
  }
}

bool ensureOnline(bool (*cancelled)() = nullptr) {
  if (!wifi::staUp()) {
    s_wifi = WifiUi::Connecting;
    Serial.println("[net] wifi connecting");
    if (!wifi::staConnect(20000, cancelled)) {
      Serial.printf("[net] wifi connect failed status=%d\n", int(WiFi.status()));
      s_wifi = WifiUi::Failed;
      setErr(xc::CloudErr::Network, "Wi-Fi");
      return false;
    }
    s_wifi = WifiUi::Up;
    postAppEvent(AppEvtType::WifiUp);
  }
  if (!wifi::syncTime(10000, cancelled)) {
    Serial.printf("[net] clock sync failed (time=%ld)\n", long(time(nullptr)));
    setErr(xc::CloudErr::Time, "Clock");
    return false;
  }
  Serial.printf("[net] online ip=%s time=%ld\n", wifi::staIp(), long(time(nullptr)));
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
  if (a->overflow || cloud::aborted()) return;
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
  cloud::Operation operation;  // cancellation applies as soon as the radio can be acquired
  if (!acquire("Sync")) return;
  s_syncing = true;
  publish();
  postAppEvent(AppEvtType::SyncStarted);
  auto finish = [&](bool failed) {
    if (cloud::aborted()) {
      s_lastErr = xc::CloudErr::Network;
      strlcpy(s_lastErrText, "Sync stopped", sizeof s_lastErrText);
      failed = true;
    }
    if (failed) postAppEvent(AppEvtType::SyncFailed, uint8_t(s_lastErr), 0, s_lastErrText);
    s_syncing = false;
    radio::release(radio::Owner::Net);
    wifiDoneIfIdle();
  };
  if (!ensureOnline(pumpAborted) || cloud::aborted()) { finish(true); return; }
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
  if (cloud::aborted()) {
    ok = false;
    Serial.printf("[sync] stopped by a machine brew (download %s) - previous cache kept\n",
                  o.ok ? "complete" : "incomplete");
  } else if (!o.ok) {
    char where[24];
    snprintf(where, sizeof where, "%s list", o.failedModel == 2 ? "Original" : "Studio");
    setErr(o.err, where, sa.last.http, sa.last.info);
    if (o.err == xc::CloudErr::Rejected) s_suspect = true;  // token kept until replaced/logout
  } else if (sa.overflow) {
    setErr(xc::CloudErr::NoMemory, "Sync");
  }
  const size_t syncedCount = acc->size();
  // Names are user content but not secrets; the first one's bytes show whether the server sent
  // real UTF-8 (e.g. Hangul) or already-substituted '?'.
  Serial.printf("[sync] %u recipes (unreadable %d, dupes %d)%s\n", unsigned(syncedCount), o.unreadable, sa.dupes,
                ok ? "" : " - not saved");
  for (size_t i = 0; i < syncedCount && i < 60; ++i) {
    const xb::Recipe& r = (*acc)[i];
    char hex[3 * 12 + 1] = "";
    for (size_t k = 0; k < 12 && r.name[k]; ++k) snprintf(hex + 3 * k, 4, "%02X ", (unsigned char)r.name[k]);
    // the fields the send gates read (cup / model / dose / pour temps, BP pours marked '*', RT
    // pours as "RT"), and
    // the result: "send" or the first unsendable reason
    char temps[xb::kMaxPours * 5 + 1] = "";
    for (size_t k = 0, o = 0; k < r.pourCount && k < xb::kMaxPours && o + 6 < sizeof temps; ++k)
      o += xb::isRoomTemp(r.pours[k].tempC)
               ? size_t(snprintf(temps + o, sizeof temps - o, "%sRT", k ? "," : ""))
               : size_t(snprintf(temps + o, sizeof temps - o, "%s%u%s", k ? "," : "", unsigned(r.pours[k].tempC),
                                 (r.bpPourMask >> k) & 1u ? "*" : ""));
    char byp[48] = "";
    size_t bo = 0;
    if (r.bypassMl) bo += size_t(snprintf(byp, sizeof byp, " bypass=%uml@%u", unsigned(r.bypassMl), unsigned(r.bypassTempC)));
    // the cloud ratio (grandWater) next to ours, and the tea marker (tea goes up with 4513)
    snprintf(byp + bo, sizeof byp - bo, " ml=%lu ratio=%u.%u%s", (unsigned long)xb::totalPourMl(r),
             unsigned(r.ratioDisplayX10 / 10), unsigned(r.ratioDisplayX10 % 10), r.cupType == 4 ? " tea" : "");
    Serial.printf("[sync]  #%u id=%u pours=%u grinder=%d cup=%u model=%u dose=%u temps=%s%s %s name=\"%s\" [%s]\n",
                  unsigned(i), unsigned(r.id), unsigned(r.pourCount), int(r.grinderOn), unsigned(r.cupType),
                  unsigned(r.model), unsigned(r.doseG), temps, byp,
                  xb::recipeSendable(r) ? "send" : xb::unsendableText(r.unsendable), r.name, hex);
  }
  if (ok && !store::replaceAccount(*acc, s_session.memberId, uint32_t(time(nullptr)),
                                   cloud::aborted, cloud::claimCommit)) {
    ok = false;  // storage failed: prior cache and collection kept
    setErr(xc::CloudErr::NoMemory, "Sync");
    strlcpy(s_lastErrText, "Sync: could not save recipes (storage)", sizeof s_lastErrText);
  }
  if (ok) {
    Serial.printf("[sync] saved, store v%u now lists %u recipes\n", unsigned(store::version()),
                  unsigned(store::count(settings::ui().showOriginal)));
    setErr(xc::CloudErr::None, "");
    s_suspect = false;
    postAppEvent(AppEvtType::SyncDone, 0, int16_t(syncedCount));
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
  xc::Session fresh;
  cloud::Result r;
  {
    cloud::Operation operation;
    if (!acquire("Login")) { creds::zero(pass, sizeof pass); return; }
    Serial.println("[net] login start");
    if (ensureOnline(pumpAborted)) {
      r = cloud::login(email, pass, fresh);  // zeroizes pass + body on every path
    } else {
      r.err = s_lastErr;
    }
    if (cloud::aborted()) r.err = xc::CloudErr::Network;
    radio::release(radio::Owner::Net);
  }
  creds::zero(pass, sizeof pass);
  if (r.err != xc::CloudErr::None) {
    // Rejected = wrong credentials: nothing stored, no second attempt of any kind.
    setErr(r.err, "Login", r.http, r.info);
    Serial.printf("[net] login fail err=%d http=%d %s\n", int(r.err), r.http, s_lastErrText);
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
  {
    char masked[64];
    maskEmail(s_email, masked, sizeof masked);
    Serial.printf("[net] login ok as %s (%u B)\n", masked, unsigned(strlen(s_email)));
  }
  postAppEvent(AppEvtType::LoginOk);
  portal::setStatus("Logged in, syncing recipes...");
  doSync();
  // Logged in = Wi-Fi works: the setup network has done its job either way. Close it shortly
  // (the phone gets the result first); it holds the radio and blocks the machine's BLE link.
  if (portal::mode() == portal::Mode::SoftAp) {
    portal::setStatus(s_lastErr == xc::CloudErr::None ? "Done. The setup network closes in 15 s."
                                                       : "Logged in (recipe sync failed, the device retries). Closing in 15 s.");
    s_portalCloseAt = millis() + 15000;
    Serial.println("[portal] login done: closing in 15 s");
  }
}

void doImport(const char* arg) {
  char id[xb::kShareIdBytes + 1];
  if (!xc::parseShareId(arg, id, sizeof id)) {
    postAppEvent(AppEvtType::ImportFailed, 0, 0, "Invalid share link");
    return;
  }
  cloud::Operation operation;
  if (!acquire("Import")) return;
  if (!ensureOnline(pumpAborted)) {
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
  if (portal::mode() == portal::Mode::SoftAp) {  // already up: never re-scan / restart under a phone
    postAppEvent(AppEvtType::PortalUp);
    return;
  }
  // The only scan of a portal session: before the SoftAP exists, so no phone can be dropped.
  wscan::scanBeforeAp();
  char ssid[33], pass[65];
  const bool haveSaved = settings::wifi(ssid, sizeof ssid, pass, sizeof pass);
  creds::zero(pass, sizeof pass);
  uint8_t ch = haveSaved ? wscan::channelOf(ssid) : 0;
  if (!ch) ch = wscan::strongestChannel();  // best guess for the home network
  if (!wifi::apStart(s_apSsid, s_apPass, ch)) { radio::setPortalUp(false); return; }
  portal::start(portal::Mode::SoftAp);
  s_wifi = WifiUi::Portal;
  postAppEvent(AppEvtType::PortalUp);
  if (haveSaved) wifi::staConnect(15000, pump);
}

const char* cmdName(NetCmdType t) {
  switch (t) {
    case NetCmdType::WifiConnect: return "WifiConnect";
    case NetCmdType::StartPortal: return "StartPortal";
    case NetCmdType::StopPortal: return "StopPortal";
    case NetCmdType::Login: return "Login";
    case NetCmdType::SyncRecipes: return "SyncRecipes";
    case NetCmdType::ImportShare: return "ImportShare";
    case NetCmdType::Logout: return "Logout";
    case NetCmdType::ForgetWifi: return "ForgetWifi";
    case NetCmdType::ForgetAll: return "ForgetAll";
    case NetCmdType::WebSetup: return "WebSetup";
    case NetCmdType::WebSetupOff: return "WebSetupOff";
    case NetCmdType::WifiScan: return "WifiScan";
    case NetCmdType::OtaOpen: return "OtaOpen";
    case NetCmdType::OtaClose: return "OtaClose";
    case NetCmdType::OtaNewCode: return "OtaNewCode";
    case NetCmdType::UpdateCheck: return "UpdateCheck";
    case NetCmdType::UpdateConfirm: return "UpdateConfirm";
    case NetCmdType::OtaAnnounce: return "OtaAnnounce";
  }
  return "?";
}

void stopPortal(const char* why) {
  if (portal::mode() == portal::Mode::Off && !radio::portalUp()) return;  // already closed
  Serial.printf("[portal] closing: %s (machine BLE may connect now)\n", why);
  s_portalCloseAt = 0;
  portal::stop();
  creds::wipe();
  radio::setPortalUp(false);
  memset(s_apPass, 0, sizeof s_apPass);  // the passphrase is never reused
  s_apSsid[0] = 0;
  wifi::off();
  s_wifi = WifiUi::Off;
  postAppEvent(AppEvtType::PortalDown);
  postMachine(MachineCmdType::Connect);  // try the machine now instead of after the BLE back-off
}

void publish() {
  NetSnapshot s = {};
  s.wifi = s_wifi;
  s.haveWifiCreds = settings::haveWifi();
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
  ota::fill(s);
  upd::fill(s);
  s.recipeCount = uint16_t(store::count(settings::ui().showOriginal));
  s.storeVersion = store::version();
  xQueueOverwrite(g_q.netSnap, &s);
}

void task(void*) {
  wifi::begin();
  wifi::restoreTimeFromRtc();
  settings::session(s_session, s_email, sizeof s_email);
  if (s_session.valid()) {
    char masked[64];
    maskEmail(s_email, masked, sizeof masked);
    Serial.printf("[net] saved account %s (%u B)\n", masked[0] ? masked : "(no email saved)", unsigned(strlen(s_email)));
  }
  uint32_t lastPub = 0;
  for (;;) {
    upd::loop();
    NetCmd c;
    if (xQueueReceive(g_q.netCmd, &c, pdMS_TO_TICKS(portal::mode() != portal::Mode::Off || ota::isOpen() ? 5 : 50)) == pdTRUE) {
      if (c.type != NetCmdType::WifiScan)
        Serial.printf("[net] cmd %s (uptime %lu s)\n", cmdName(c.type), (unsigned long)(millis() / 1000));
      upd::loop();  // process cancellation before another queued radio operation
      if (upd::open() && c.type != NetCmdType::UpdateConfirm && c.type != NetCmdType::UpdateCheck) {
        postAppEvent(AppEvtType::Busy, 0, 0, "Wireless update open");
        continue;
      }
      // XS-10: while the update window is open nothing else uses the network
      if (ota::isOpen() && (c.type == NetCmdType::WifiConnect || c.type == NetCmdType::StartPortal ||
                            c.type == NetCmdType::Login || c.type == NetCmdType::SyncRecipes ||
                            c.type == NetCmdType::ImportShare || c.type == NetCmdType::WebSetup ||
                            c.type == NetCmdType::OtaAnnounce)) {
        Serial.printf("[net] %s refused: wireless update window open\n", cmdName(c.type));
        postAppEvent(AppEvtType::Busy, 0, 0, "Wireless update open");
        continue;
      }
      switch (c.type) {
        case NetCmdType::WifiConnect:
          s_wifi = WifiUi::Connecting;
          publish();
          Serial.println("[net] wifi connecting (saved from setup)");
          if (wifi::staConnect(20000, pump)) {
            Serial.printf("[net] wifi up ip=%s ch=%d\n", wifi::staIp(), int(WiFi.channel()));
            s_wifi = keepWifi() ? WifiUi::Portal : WifiUi::Up;
            portal::setStatus("Wi-Fi connected");
            postAppEvent(AppEvtType::WifiUp);
            wifi::syncTime(10000, pump);
          } else {
            s_wifi = WifiUi::Failed;
            Serial.printf("[net] wifi connect failed status=%d\n", int(WiFi.status()));
            portal::setStatus("Wi-Fi connection failed");
          }
          if (!keepWifi()) { wifi::off(); s_wifi = WifiUi::Off; }
          break;
        case NetCmdType::StartPortal: startPortal(); break;
        case NetCmdType::StopPortal: stopPortal("closed on the device (left Setup)"); break;
        case NetCmdType::Login: doLogin(); break;
        case NetCmdType::SyncRecipes: doSync(); break;
        case NetCmdType::ImportShare: doImport(c.arg); break;
        case NetCmdType::Logout:
          actions::logout();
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
          stopPortal("forget all");
          actions::forgetAll();
          delay(300);
          ESP.restart();
          break;
        case NetCmdType::WebSetup: {
          // Hold Net ownership for the whole bring-up, and mark setup open atomically against a
          // machine load before releasing it (loads stay disabled while web setup is open).
          cloud::Operation operation;
          if (!acquire("Web setup")) break;
          if (!radio::tryStartPortal()) { radio::release(radio::Owner::Net); break; }
          if (ensureOnline(pumpAborted) && !cloud::aborted()) {
            portal::start(portal::Mode::StaWebSetup);
          } else {
            radio::setPortalUp(keepWifi());
            wifiDoneIfIdle();
          }
          radio::release(radio::Owner::Net);
          break;
        }
        case NetCmdType::WifiScan:
          wscan::request(c.arg[0] == '1');
          break;
        case NetCmdType::WebSetupOff:
          portal::stop();
          radio::setPortalUp(false);
          wifiDoneIfIdle();
          break;
        case NetCmdType::OtaOpen:
          ota::open(publish, pump);
          if (ota::isOpen()) s_wifi = WifiUi::Up;
          else wifiDoneIfIdle();
          break;
        case NetCmdType::OtaClose:
          ota::close("closed on the device");
          if (!keepWifi()) s_wifi = WifiUi::Off;
          break;
        case NetCmdType::OtaNewCode: {  // a new code; an open window reopens with it at once
          const bool wasOpen = ota::isOpen();
          ota::regenerate();
          if (wasOpen) ota::open(publish, pump);
          break;
        }
        case NetCmdType::UpdateCheck:
          upd::check(strtoul(c.arg, nullptr, 10), publish);
          break;
        case NetCmdType::UpdateConfirm: upd::confirm(strtoul(c.arg, nullptr, 10)); break;
        case NetCmdType::OtaAnnounce: ota::announce(pump); break;
      }
    }
    portal::loop();
    if (!upd::open()) ota::loop();
    wscan::poll();
    if (portal::mode() == portal::Mode::SoftAp &&
        (portal::idleMs() > kPortalIdleMs || portal::ageMs() > kPortalMaxMs || (s_portalCloseAt && int32_t(millis() - s_portalCloseAt) >= 0))) {
      stopPortal(s_portalCloseAt && int32_t(millis() - s_portalCloseAt) >= 0 ? "login + sync done"
                 : portal::idleMs() > kPortalIdleMs ? "idle timeout" : "max age");
    }
    if (portal::staExpired()) {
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
