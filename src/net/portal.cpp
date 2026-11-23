#include "portal.h"

#include <DNSServer.h>
#include <ESPmDNS.h>
#include <WebServer.h>
#include <WiFi.h>
#include <esp_random.h>

#include "app/actions.h"
#include "app/credential_slot.h"
#include "app/events.h"
#include "app/settings.h"
#include "portal_html.h"
#include "psram_alloc.h"
#include "recipe_store.h"
#include "sta_setup_session.h"
#include "wifi_mgr.h"
#include "wifi_scan.h"
#include "xc_map.h"

namespace portal {

namespace {
WebServer* s_srv = nullptr;
DNSServer* s_dns = nullptr;
Mode s_mode = Mode::Off;
uint32_t s_lastReq = 0;     // last deliberate setup action (status polls do not count)
uint32_t s_startedAt = 0;   // session expiry is independent of activity
char s_pin[7] = "";
char s_status[64] = "";
// STA web setup: the PIN is exchanged once for a random session token bound to the client IP.
StaSetupSession s_staSession;

// Fixed buffer for credential uploads; wiped after every use.
char s_up[256];
size_t s_upLen = 0;
bool s_upOverflow = false;
bool s_upReject = false;

bool onApInterface() {
  return s_mode == Mode::SoftAp && s_srv->client().localIP() == WiFi.softAPIP();
}

bool onStaInterface() {
  return s_mode == Mode::StaWebSetup && WiFi.status() == WL_CONNECTED &&
         s_srv->client().localIP() == WiFi.localIP();
}

void noStore() { s_srv->sendHeader("Cache-Control", "no-store"); }

void reply(int code, bool ok, const char* msg) {
  noStore();
  char b[128];
  snprintf(b, sizeof b, "{\"ok\":%s,\"msg\":\"%s\"}", ok ? "true" : "false", msg);
  s_srv->send(code, "application/json; charset=utf-8", b);
}

bool authorized() {
  if (onApInterface()) return true;
  if (!onStaInterface() || !s_srv->hasHeader("X-Session")) return false;
  const String token = s_srv->header("X-Session");
  return s_staSession.accepts(millis(), uint32_t(s_srv->client().remoteIP()), token.c_str(), token.length());
}

void handleSession() {
  if (!onStaInterface()) { reply(403, false, "Web setup unavailable"); return; }
  const uint32_t now = millis();
  const bool matches = s_pin[0] && s_srv->hasHeader("X-PIN") && s_srv->header("X-PIN") == s_pin;
  switch (s_staSession.attempt(now, matches)) {
    case StaSetupSession::Attempt::Closed: reply(403, false, "Turn Web Setup off and back on for a new PIN"); return;
    case StaSetupSession::Attempt::Wait: reply(429, false, "Wait a second before retrying"); return;
    case StaSetupSession::Attempt::Wrong:
      if (s_staSession.expired(now)) reply(429, false, "Too many attempts. Turn Web Setup back on.");
      else reply(403, false, "Wrong PIN");
      return;
    case StaSetupSession::Attempt::Granted: break;
  }
  uint8_t rnd[StaSetupSession::kTokenChars / 2];
  char token[StaSetupSession::kTokenChars + 1];
  esp_fill_random(rnd, sizeof rnd);
  for (size_t i = 0; i < sizeof rnd; ++i) snprintf(token + 2 * i, 3, "%02x", rnd[i]);
  s_staSession.grant(now, uint32_t(s_srv->client().remoteIP()), token);
  creds::zero(s_pin, sizeof s_pin);
  char b[96];
  snprintf(b, sizeof b, "{\"ok\":true,\"msg\":\"Unlocked\",\"session\":\"%s\"}", token);
  noStore();
  s_srv->send(200, "application/json; charset=utf-8", b);
  creds::zero(rnd, sizeof rnd);
  creds::zero(token, sizeof token);
  creds::zero(b, sizeof b);
}

void uploadWipe() {
  creds::zero(s_up, sizeof s_up);
  s_upLen = 0;
}

void uploadCb() {
  HTTPUpload& up = s_srv->upload();
  if (up.status == UPLOAD_FILE_START) {
    uploadWipe();
    s_upOverflow = false;
    s_upReject = !onApInterface();  // wrong interface: never buffered
  } else if (up.status == UPLOAD_FILE_ABORTED) {
    uploadWipe();  // the phone went away mid-request: nothing stays resident
    s_upReject = true;
    creds::zero(up.buf, sizeof up.buf);
  } else if (up.status == UPLOAD_FILE_WRITE) {
    if (s_upReject) {
      // dropped
    } else if (s_upLen + up.currentSize < sizeof s_up) {
      memcpy(s_up + s_upLen, up.buf, up.currentSize);
      s_upLen += up.currentSize;
    } else {
      s_upOverflow = true;
    }
    creds::zero(up.buf, up.currentSize);  // the server's chunk buffer
  }
}

// "a\nb" in s_up -> two pointers into s_up.
bool splitUpload(char*& a, char*& b) {
  if (s_upOverflow || s_upLen == 0) return false;
  s_up[s_upLen] = 0;
  char* nl = strchr(s_up, '\n');
  if (!nl) return false;
  *nl = 0;
  a = s_up;
  b = nl + 1;
  return a[0] != 0;
}

void handleWifi() {
  if (!onApInterface()) { creds::zero(s_up, sizeof s_up); s_srv->send(404, "text/plain", "Not found"); return; }
  s_lastReq = millis();
  char *ssid, *pass;
  const bool ok = !s_upReject && splitUpload(ssid, pass) && strlen(ssid) <= 32 && strlen(pass) <= 63;
  if (ok) settings::setWifi(ssid, pass);
  // The single radio follows the home network's channel: if that differs from ours, the setup
  // network moves when the device connects and the phone has to rejoin (it usually does by itself).
  const uint8_t want = ok ? wscan::channelOf(ssid) : 0, have = wifi::apChannel();
  uploadWipe();  // after channelOf(): ssid points into s_up
  const bool queued = ok && postNet(NetCmdType::WifiConnect);
  if (ok && !queued) { reply(503, false, "Busy, saved - try again"); return; }
  if (ok && want && have && want != have) {
    setStatus("Connecting... the setup network changes channel - your phone may reconnect");
    reply(200, true, "Saved, connecting... your phone may briefly reconnect");
    return;
  }
  if (ok) setStatus("Wi-Fi saved, connecting...");
  reply(ok ? 200 : 400, ok, ok ? "Saved, connecting..." : "Invalid Wi-Fi data");
}

// GET /api/scan[?rescan=1] — nearby networks for the Wi-Fi picker (SoftAP only). Serves the list
// scanned just before the SoftAP came up. A rescan is refused while a station is associated (a scan
// leaves the channel and drops the phone): the cached list is returned with a note instead.
// Not a "deliberate action": does not renew the idle timer.
void handleScan() {
  if (!onApInterface()) { s_srv->send(404, "text/plain", "Not found"); return; }
  const bool force = s_srv->hasArg("rescan") && s_srv->arg("rescan") == "1";
  bool refused = false;
  wscan::State st = force ? wscan::request(true, &refused) : wscan::State::Idle;
  static wscan::List list;  // ~700 B: keep it off the Net task stack
  uint32_t age = 0, ver = 0;
  st = wscan::snapshot(list, age, ver);
  JsonDocument d;
  d["scanning"] = st == wscan::State::Scanning;
  d["ok"] = st != wscan::State::Failed;
  if (refused) d["msg"] = "List from when setup started (rescanning would disconnect your phone)";
  else if (st == wscan::State::Failed) d["msg"] = "Scan failed - type the network name";
  d["age"] = st == wscan::State::Done ? int(age / 1000) : -1;
  JsonArray a = d["nets"].to<JsonArray>();
  for (uint8_t i = 0; i < list.n; ++i) {
    JsonObject o = a.add<JsonObject>();
    o["ssid"] = static_cast<const char*>(list.v[i].ssid);
    o["rssi"] = list.v[i].rssi;
    o["bars"] = wscan::bars(list.v[i].rssi);
    o["secured"] = list.v[i].secured;
  }
  String out;
  serializeJson(d, out);
  noStore();
  s_srv->send(200, "application/json; charset=utf-8", out);
}

void handleLogin() {
  if (!onApInterface()) { creds::zero(s_up, sizeof s_up); s_srv->send(404, "text/plain", "Not found"); return; }
  s_lastReq = millis();
  char *email, *pass;
  const bool parsed = !s_upReject && splitUpload(email, pass);
  // Slot reservation and the (data-less) Login enqueue succeed or roll back together.
  const bool ok = parsed && actions::requestLogin(email, pass);
  uploadWipe();
  if (ok) setStatus("Logging in...");
  reply(ok ? 200 : parsed ? 503 : 400, ok, ok ? "Logging in..." : parsed ? "Busy - try again" : "Invalid login data");
}

void handleImport() {
  if (!authorized()) { reply(403, false, "Setup session required"); return; }
  s_lastReq = millis();
  JsonDocument d;
  if (deserializeJson(d, s_srv->arg("plain")) != DeserializationError::Ok || !d["share"].is<const char*>()) {
    reply(400, false, "Invalid request");
    return;
  }
  if (!authorized()) { reply(403, false, "Setup session expired"); return; }
  if (!postNet(NetCmdType::ImportShare, d["share"].as<const char*>())) { reply(503, false, "Busy - try again"); return; }
  reply(200, true, "Importing...");
}

void handleRecipe() {
  if (!authorized()) { reply(403, false, "Setup session required"); return; }
  s_lastReq = millis();
  const String& body = s_srv->arg("plain");
  if (body.length() > 8192) { reply(413, false, "Too large"); return; }
  JsonDocument d(SpiRamJsonAllocator::instance());
  if (deserializeJson(d, body) != DeserializationError::Ok) { reply(400, false, "Not valid JSON"); return; }
  xb::Recipe r;
  xc::parseManualRecipe(d.as<JsonVariantConst>(), 0, xb::Source::Manual, r);
  if (r.unsendable == xb::Unsendable::Unreadable) { reply(400, false, "Recipe needs a name and pours"); return; }
  if (!authorized()) { reply(403, false, "Setup session expired"); return; }
  r.id = store::nextLocalId();
  if (!store::addLocal(r)) { reply(507, false, "Could not save (storage)"); return; }
  postAppEvent(AppEvtType::RecipesChanged);
  char msg[96];
  snprintf(msg, sizeof msg, "Added%s%s", r.unsendable == xb::Unsendable::None ? "" : " (view only: ",
           r.unsendable == xb::Unsendable::None ? "" : xb::unsendableText(r.unsendable));
  if (r.unsendable != xb::Unsendable::None) strlcat(msg, ")", sizeof msg);
  reply(200, true, msg);
}

void handleState() {
  // Passive status polling does not renew the inactivity deadline (review #19).
  JsonDocument d;
  const bool allowed = authorized();
  d["ap"] = onApInterface();
  d["locked"] = !allowed;
  if (allowed) {
    NetSnapshot ns = {};
    xQueuePeek(g_q.netSnap, &ns, 0);
    const bool staUp = WiFi.status() == WL_CONNECTED;  // in portal mode ns.wifi says "Portal"
    d["wifi"] = (ns.wifi == WifiUi::Up || staUp) ? "connected"
                : ns.wifi == WifiUi::Connecting ? "connecting"
                : ns.wifi == WifiUi::Failed ? "failed"
                : ns.haveWifiCreds ? "saved" : "not set";
    if (onApInterface()) {
      // The saved network name (not the password) so the page can show "Saved: <ssid>".
      char ssid[33] = "", pass[65];
      if (settings::wifi(ssid, sizeof ssid, pass, sizeof pass)) d["ssid"] = static_cast<const char*>(ssid);
      creds::zero(pass, sizeof pass);
    }
    d["loggedIn"] = ns.loggedIn;
    d["email"] = static_cast<const char*>(ns.emailMasked);
    d["recipes"] = ns.recipeCount;
    d["msg"] = static_cast<const char*>(s_status);
  }
  String out;
  serializeJson(d, out);
  noStore();
  s_srv->send(200, "application/json; charset=utf-8", out);
}
}  // namespace

bool start(Mode m) {
  stop();
  s_srv = new WebServer(80);
  const char* hdrs[] = {"X-PIN", "X-Session"};
  s_srv->collectHeaders(hdrs, 2);
  s_srv->on("/", HTTP_GET, [] {
    Serial.printf("[portal] GET / from %s\n", s_srv->client().remoteIP().toString().c_str());
    noStore();
    s_srv->send_P(200, "text/html; charset=utf-8", kPortalHtml);
  });
  s_srv->on("/api/state", HTTP_GET, handleState);
  s_srv->on("/api/import", HTTP_POST, handleImport);
  s_srv->on("/api/recipe", HTTP_POST, handleRecipe);
  if (m == Mode::SoftAp) {
    // Credential routes exist only for the SoftAP portal, and check the arrival interface.
    s_srv->on("/api/wifi", HTTP_POST, handleWifi, uploadCb);
    s_srv->on("/api/scan", HTTP_GET, handleScan);
    s_srv->on("/api/login", HTTP_POST, handleLogin, uploadCb);
    s_dns = new DNSServer();
    s_dns->start(53, "*", WiFi.softAPIP());  // captive: answer everything
    s_srv->onNotFound([] {
      Serial.printf("[portal] %s%s -> 302\n", s_srv->hostHeader().c_str(), s_srv->uri().c_str());
      s_srv->sendHeader("Location", "http://192.168.4.1/");
      s_srv->send(302, "text/plain", "");
    });
  } else {
    snprintf(s_pin, sizeof s_pin, "%06u", unsigned(esp_random() % 1000000));
    s_srv->on("/api/session", HTTP_POST, handleSession);
    MDNS.begin("xbloom-screen");
    s_srv->onNotFound([] { s_srv->send(404, "text/plain", "Not found"); });
  }
  s_srv->begin();
  Serial.printf("[portal] started mode=%d ap=%s\n", int(m), WiFi.softAPIP().toString().c_str());
  s_mode = m;
  s_lastReq = s_startedAt = millis();
  if (m == Mode::StaWebSetup) s_staSession.open(s_startedAt);
  return true;
}

void stop() {
  if (s_srv) {
    s_srv->stop();
    delete s_srv;
    s_srv = nullptr;
  }
  if (s_dns) {
    s_dns->stop();
    delete s_dns;
    s_dns = nullptr;
  }
  if (s_mode == Mode::StaWebSetup) MDNS.end();
  if (s_mode == Mode::SoftAp) wscan::reset();
  uploadWipe();
  creds::zero(s_pin, sizeof s_pin);
  s_staSession.clear();
  s_mode = Mode::Off;
}

Mode mode() { return s_mode; }

void loop() {
  if (s_dns) s_dns->processNextRequest();
  if (s_srv && !staExpired()) s_srv->handleClient();
}

uint32_t idleMs() { return millis() - s_lastReq; }
uint32_t ageMs() { return s_mode == Mode::Off ? 0 : millis() - s_startedAt; }
bool staExpired() { return s_mode == Mode::StaWebSetup && s_staSession.expired(millis()); }
const char* pin() { return staExpired() ? "" : s_pin; }
void setStatus(const char* msg) { strlcpy(s_status, msg ? msg : "", sizeof s_status); }

}  // namespace portal
