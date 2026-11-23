#include "portal.h"

#include <DNSServer.h>
#include <ESPmDNS.h>
#include <WebServer.h>
#include <WiFi.h>
#include <esp_random.h>

#include "app/credential_slot.h"
#include "app/events.h"
#include "app/settings.h"
#include "portal_html.h"
#include "psram_alloc.h"
#include "recipe_store.h"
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
char s_sess[33] = "";
IPAddress s_sessIp;

// Fixed buffer for credential uploads; wiped after every use.
char s_up[256];
size_t s_upLen = 0;
bool s_upOverflow = false;
bool s_upReject = false;

bool onApInterface() {
  return s_mode == Mode::SoftAp && s_srv->client().localIP() == WiFi.softAPIP();
}

void reply(int code, bool ok, const char* msg) {
  char b[128];
  snprintf(b, sizeof b, "{\"ok\":%s,\"msg\":\"%s\"}", ok ? "true" : "false", msg);
  s_srv->send(code, "application/json", b);
}

bool pinOk() {
  if (s_mode == Mode::SoftAp && onApInterface()) return true;  // inside the WPA2 setup network
  if (s_mode != Mode::StaWebSetup || !s_sess[0]) return false;
  return s_srv->client().remoteIP() == s_sessIp && s_srv->hasHeader("X-Session") &&
         s_srv->header("X-Session") == s_sess;
}

// POST /api/session with X-PIN: one exchange per web-setup period. The PIN is consumed so a
// second LAN client cannot reuse it; the token only works from the IP that obtained it.
void handleSession() {
  s_lastReq = millis();
  if (s_mode != Mode::StaWebSetup || !s_pin[0] || !s_srv->hasHeader("X-PIN") || s_srv->header("X-PIN") != s_pin) {
    reply(403, false, "Wrong or used PIN");
    return;
  }
  uint8_t rnd[16];
  esp_fill_random(rnd, sizeof rnd);
  for (int i = 0; i < 16; ++i) snprintf(s_sess + 2 * i, 3, "%02x", rnd[i]);
  s_sessIp = s_srv->client().remoteIP();
  creds::zero(s_pin, sizeof s_pin);  // single use
  char b[96];
  snprintf(b, sizeof b, "{\"ok\":true,\"msg\":\"Unlocked\",\"session\":\"%s\"}", s_sess);
  s_srv->send(200, "application/json", b);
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
  s_lastReq = millis();
  if (!onApInterface()) { creds::zero(s_up, sizeof s_up); s_srv->send(404, "text/plain", "Not found"); return; }
  char *ssid, *pass;
  const bool ok = !s_upReject && splitUpload(ssid, pass) && strlen(ssid) <= 32 && strlen(pass) <= 63;
  if (ok) settings::setWifi(ssid, pass);
  uploadWipe();
  const bool queued = ok && postNet(NetCmdType::WifiConnect);
  if (ok && !queued) { reply(503, false, "Busy, saved - try again"); return; }
  reply(ok ? 200 : 400, ok, ok ? "Saved, connecting..." : "Invalid Wi-Fi data");
}

void handleLogin() {
  s_lastReq = millis();
  if (!onApInterface()) { creds::zero(s_up, sizeof s_up); s_srv->send(404, "text/plain", "Not found"); return; }
  char *email, *pass;
  const bool ok = !s_upReject && splitUpload(email, pass) && creds::put(email, pass);
  uploadWipe();
  // Slot reservation and the Login enqueue succeed or roll back together.
  if (ok && !postNet(NetCmdType::Login)) {  // carries no data
    creds::wipe();
    reply(503, false, "Busy - try again");
    return;
  }
  reply(ok ? 200 : 400, ok, ok ? "Logging in..." : "Invalid login data");
}

void handleImport() {
  s_lastReq = millis();
  if (!pinOk()) { reply(403, false, "PIN required"); return; }
  JsonDocument d;
  if (deserializeJson(d, s_srv->arg("plain")) != DeserializationError::Ok || !d["share"].is<const char*>()) {
    reply(400, false, "Invalid request");
    return;
  }
  if (!postNet(NetCmdType::ImportShare, d["share"].as<const char*>())) { reply(503, false, "Busy - try again"); return; }
  reply(200, true, "Importing...");
}

void handleRecipe() {
  s_lastReq = millis();
  if (!pinOk()) { reply(403, false, "PIN required"); return; }
  const String& body = s_srv->arg("plain");
  if (body.length() > 8192) { reply(413, false, "Too large"); return; }
  JsonDocument d(SpiRamJsonAllocator::instance());
  if (deserializeJson(d, body) != DeserializationError::Ok) { reply(400, false, "Not valid JSON"); return; }
  xb::Recipe r;
  xc::parseManualRecipe(d.as<JsonVariantConst>(), store::nextLocalId(), xb::Source::Manual, r);
  if (r.unsendable == xb::Unsendable::Unreadable) { reply(400, false, "Recipe needs a name and pours"); return; }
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
  NetSnapshot ns = {};
  xQueuePeek(g_q.netSnap, &ns, 0);
  JsonDocument d;
  d["wifi"] = ns.wifi == WifiUi::Up ? "connected" : ns.haveWifiCreds ? "saved" : "not set";
  d["loggedIn"] = ns.loggedIn;
  d["email"] = static_cast<const char*>(ns.emailMasked);
  d["recipes"] = ns.recipeCount;
  d["msg"] = static_cast<const char*>(s_status);
  d["ap"] = s_mode == Mode::SoftAp && onApInterface();
  d["locked"] = !pinOk();
  String out;
  serializeJson(d, out);
  s_srv->send(200, "application/json", out);
}
}  // namespace

bool start(Mode m) {
  stop();
  s_srv = new WebServer(80);
  const char* hdrs[] = {"X-PIN", "X-Session"};
  s_srv->collectHeaders(hdrs, 2);
  s_srv->on("/", HTTP_GET, [] { s_lastReq = millis(); s_srv->send_P(200, "text/html", kPortalHtml); });
  s_srv->on("/api/state", HTTP_GET, handleState);
  s_srv->on("/api/import", HTTP_POST, handleImport);
  s_srv->on("/api/recipe", HTTP_POST, handleRecipe);
  if (m == Mode::SoftAp) {
    // Credential routes exist only for the SoftAP portal, and check the arrival interface.
    s_srv->on("/api/wifi", HTTP_POST, handleWifi, uploadCb);
    s_srv->on("/api/login", HTTP_POST, handleLogin, uploadCb);
    s_dns = new DNSServer();
    s_dns->start(53, "*", WiFi.softAPIP());  // captive: answer everything
    s_srv->onNotFound([] {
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
  s_mode = m;
  s_lastReq = s_startedAt = millis();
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
  uploadWipe();
  creds::zero(s_pin, sizeof s_pin);
  creds::zero(s_sess, sizeof s_sess);
  s_mode = Mode::Off;
}

Mode mode() { return s_mode; }

void loop() {
  if (s_dns) s_dns->processNextRequest();
  if (s_srv) s_srv->handleClient();
}

uint32_t idleMs() { return millis() - s_lastReq; }
uint32_t ageMs() { return s_mode == Mode::Off ? 0 : millis() - s_startedAt; }
const char* pin() { return s_pin; }
void setStatus(const char* msg) { strlcpy(s_status, msg ? msg : "", sizeof s_status); }

}  // namespace portal
