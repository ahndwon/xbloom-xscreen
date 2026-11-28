#include <unity.h>

#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "Preferences.h"
#include "app/settings.h"
#include "app/update_gate.h"
#include "app/update_ticket.h"
#include "esp_wifi.h"
#include "net/wifi_mgr.h"
#include "xb_http_body.h"
#include "xb_http_headers.h"

using namespace upd;

void setUp() {}
void tearDown() {}

static int compareText(View first, View second) {
  Version a, b;
  TEST_ASSERT_TRUE(semver(first, a));
  TEST_ASSERT_TRUE(semver(second, b));
  return compare(a, b);
}

static void test_semver() {
  TEST_ASSERT_EQUAL(0, compareText("v0.1.0", "0.1.0"));
  TEST_ASSERT_EQUAL(-1, compareText("v0.9.9", "0.10.0"));
  TEST_ASSERT_EQUAL(1, compareText("1.0.0", "0.10.0"));
  TEST_ASSERT_EQUAL(-1, compareText("1.0.0-alpha", "1.0.0-alpha.1"));
  TEST_ASSERT_EQUAL(-1, compareText("1.0.0-alpha.2", "1.0.0-alpha.10"));
  TEST_ASSERT_EQUAL(-1, compareText("1.0.0-4", "1.0.0-beta"));
  TEST_ASSERT_EQUAL(-1, compareText("1.0.0-rc.1", "1.0.0"));
  Version v;
  TEST_ASSERT_TRUE(orderedBuild("1.0.0-rc.1", v));
  for (const char* bad : {"", "dev", "01.0.0", "0.01.0", "0.1.0.", "1.0.0-0.01", "1.0.0-rc.", "1.0.0-",
                          "1.0.0+meta", "1.0.1000000000", "1.0.0-3-gabc", "0.1.0-3-gabc-dirty", "0.1.0-dirty"})
    TEST_ASSERT_FALSE_MESSAGE(orderedBuild(bad, v), bad);
}

const std::string kReleaseBase = "https://github.com/ahndwon/xbloom-xscreen/releases/download/v0.2.0/";
static void test_real_manifest_and_firmware_url() {
  std::ifstream fixture("test/test_native_self_update/fixtures/manifest-v0.1.1.json", std::ios::binary);
  TEST_ASSERT_TRUE(fixture.good());
  const std::string json((std::istreambuf_iterator<char>(fixture)), {});
  Manifest m;
  const char* missing;
  TEST_ASSERT_NULL(parseManifest(json, 6553600, m, missing));
  TEST_ASSERT_EQUAL_UINT32(4594448, m.size);
  TEST_ASSERT_EQUAL_HEX8(0xd7, m.sha[0]);
  TEST_ASSERT_EQUAL_HEX8(0x24, m.sha[31]);
  char firmware[128];
  TEST_ASSERT_TRUE(firmwareUrl(m.tag, firmware));
  TEST_ASSERT_EQUAL_STRING("https://github.com/ahndwon/xbloom-xscreen/releases/download/v0.1.1/firmware.bin", firmware);
  for (const auto* tag : {"0.1.1", "v0.1.1-rc.1", "v0.1.1/../x", "v0.1.1?x", "v0.1.1%0a", "v0.1.1\r\n", "v0.1.1#x"})
    TEST_ASSERT_FALSE_MESSAGE(firmwareUrl(tag, firmware), tag);
}

struct FragmentedBody {
  View input;
  HttpBody body;
  bool clean = true;
  bool cleanEof() const { return clean && input.empty(); }
  int read() {
    if (input.empty()) return -1;
    const unsigned char ch = input.front();
    input.remove_prefix(1);
    return ch;
  }
  int read(uint8_t* out, size_t cap) {
    const size_t n = std::min({cap, input.size(), size_t(2)});
    if (n) memcpy(out, input.data(), n);
    input.remove_prefix(n);
    return n;
  }
  struct Reader {
    FragmentedBody& stream;
    int read(uint8_t* out, size_t cap) { return stream.body.read(stream, out, cap); }
  };
};

static void test_fragmented_http_bodies() {
  uint8_t buffer[6];
  size_t got;
  const auto expect = [&](FragmentedBody stream, BodyResult result, size_t count) {
    FragmentedBody::Reader reader{stream};
    TEST_ASSERT_EQUAL(int(result), int(readBounded(reader, buffer, 5, got)));
    TEST_ASSERT_EQUAL(count, got);
  };
  expect({"2;ext=value\r\nhe\r\n3\r\nllo\r\n0\r\nX-Test: OK\r\n\r\n", HttpBody(Framing::Chunked)}, BodyResult::Complete, 5);
  TEST_ASSERT_EQUAL_MEMORY("hello", buffer, 5);
  expect({"hello", HttpBody(Framing::Length, 5)}, BodyResult::Complete, 5);
  expect({"hello", HttpBody()}, BodyResult::Complete, 5);
  expect({"hello", HttpBody(), false}, BodyResult::Truncated, 5);
  expect({"hello", HttpBody(Framing::Length, 6)}, BodyResult::Truncated, 5);
  expect({"5\r\nhello\r\n", HttpBody(Framing::Chunked)}, BodyResult::Truncated, 5);
  expect({"5\r\nhello\r\n0\r\n", HttpBody(Framing::Chunked)}, BodyResult::Truncated, 5);
  expect({"6\r\nhello!\r\n0\r\n\r\n", HttpBody(Framing::Chunked)}, BodyResult::Oversized, 6);
  expect({"hello!", HttpBody(Framing::Length, 6)}, BodyResult::Oversized, 6);
}

static void test_github_header_chain() {
  const std::string tagged = "https://github.com/ahndwon/xbloom-xscreen/releases/download/v0.1.2/manifest.json";
  std::string cdn = "https://release-assets.githubusercontent.com/github-production-release-asset/";
  cdn.resize(124, 'a');
  cdn += '?' + std::string(790, 'x');
  TEST_ASSERT_EQUAL(80, tagged.size());
  TEST_ASSERT_EQUAL(915, cdn.size());
  const std::string csp = "Content-Security-Policy: ";
  const std::string cookie = "Set-Cookie: ";
  const std::string body(341, 'b');
  const std::string replies[] = {
    "HTTP/1.1 302 Found\r\nContent-Type: text/html\r\nLocation: " + tagged + "\r\n" +
      csp + std::string(4203 - csp.size(), 'x') + "\r\n" +
      cookie + std::string(415 - cookie.size(), 'x') + "\r\nContent-Length: 0\r\n\r\n",
    "HTTP/1.1 302 Found\r\nLocation: " + cdn + "\r\nContent-Length: 0\r\n\r\n",
    "HTTP/1.1 200 OK\r\nContent-Length: 341\r\n\r\n" + body,
  };

  const View targets[] = {kLatest, tagged, cdn};
  Redirects redirects;
  char line[kMaxUrl + 32], location[kMaxUrl + 1], next[kMaxUrl + 1];
  std::string current = kLatest;
  unsigned hops = 0;
  for (const auto& reply : replies) {
    TEST_ASSERT_TRUE(targets[hops] == current);
    ++hops;
    FragmentedBody stream{reply, HttpBody()};
    HttpHeaders headers;
    TEST_ASSERT_NULL(headers.read(stream, line, location));
    if (headers.redirect()) {
      TEST_ASSERT_EQUAL(302, headers.code);
      TEST_ASSERT_LESS_THAN(3, hops);
      TEST_ASSERT_EQUAL(targets[hops].size(), headers.locationLength);
      View rejectedHost;
      TEST_ASSERT_NULL(redirects.resolve(current, location, next, rejectedHost));
      current = next;
      continue;
    }
    TEST_ASSERT_EQUAL(200, headers.code);
    TEST_ASSERT_TRUE(headers.lengthSeen);
    TEST_ASSERT_EQUAL(341, headers.length);
    stream.body = HttpBody(Framing::Length, headers.length);
    FragmentedBody::Reader reader{stream};
    uint8_t received[341];
    size_t bytes;
    TEST_ASSERT_EQUAL(int(BodyResult::Complete), int(readBounded(reader, received, sizeof received, bytes)));
    TEST_ASSERT_EQUAL(body.size(), bytes);
    TEST_ASSERT_EQUAL_MEMORY(body.data(), received, bytes);
    break;
  }
  TEST_ASSERT_EQUAL(3, hops);

  View rejectedHost;
  TEST_ASSERT_EQUAL_STRING("Disallowed redirect host",
      redirects.resolve(current, "https://example.org/file?dummy", next, rejectedHost));
  TEST_ASSERT_TRUE(rejectedHost == "example.org");
  rejectedHost = {};
  TEST_ASSERT_EQUAL_STRING("Disallowed redirect host",
      redirects.resolve(current, "https://dummy@example.org/file", next, rejectedHost));
  TEST_ASSERT_TRUE(rejectedHost.empty());
}

static void test_github_header_errors() {
  char line[kMaxUrl + 32], location[kMaxUrl + 1];
  const auto expect = [&](View reply, const char* error, size_t locationLength = 0) {
    FragmentedBody stream{reply, HttpBody()};
    HttpHeaders headers;
    TEST_ASSERT_EQUAL_STRING(error, headers.read(stream, line, location));
    TEST_ASSERT_EQUAL(locationLength, headers.locationLength);
  };
  expect("HTTP/1.1 302 Found\r\nLocation: https://github.com/partial", "Redirect Location truncated");
  expect("HTTP/1.1 302 Found\r\nLocation: " + std::string(3000, 'x') + "\r\n\r\n", "Redirect too long", 3000);
  expect("HTTP/1.1 302 Found\r\n\r\n", "Redirect Location missing");
  expect("HTTP/1.1 200 OK\r\nContent-Length: " + std::string(3000, '0') + "\r\n\r\n", "HTTP header truncated");
  expect("HTTP/1.1 200 OK\r\nTransfer-Encoding: " + std::string(3000, 'x') + "\r\n\r\n", "HTTP header truncated");
  expect("HTTP/1.1 200 " + std::string(3000, 'x') + "\r\n\r\n", "HTTP status line truncated");
  expect("HTTP/1.1 404 Not Found\r\n\r\n", "GitHub HTTP error");
}

std::string manifestJson(std::string size = "4096", std::string sha = std::string(64, 'a'),
                         std::string board = "t_rgb_21", std::string image = "app-only") {
  return "{\"size\":" + size + ",\"sha256\":\"" + sha + "\",\"board\":\"" + board +
         "\",\"image_type\":\"" + image + "\",\"name\":\"xbloom-xscreen\",\"version\":\"0.2.0\","
         "\"tag\":\"v0.2.0\",\"file\":\"firmware.bin\",\"chip\":\"esp32s3\",\"app_slot_bytes\":6553600}";
}

static void test_manifest_contract() {
  Manifest m;
  const char* missingField;
  const auto parse = [&](const std::string& json) { return !parseManifest(json, 6553600, m, missingField); };
  TEST_ASSERT_TRUE(parse(manifestJson()));
  TEST_ASSERT_EQUAL_UINT32(4096, m.size);
  for (unsigned b : m.sha) TEST_ASSERT_EQUAL_HEX8(0xaa, b);
  TEST_ASSERT_TRUE(parse(manifestJson("6553600", std::string(64, 'A'))));
  TEST_ASSERT_FALSE(parse(manifestJson("6553601")));
  TEST_ASSERT_FALSE(parse(manifestJson("255")));
  TEST_ASSERT_FALSE(parse(manifestJson("-1")));
  TEST_ASSERT_FALSE(parse(manifestJson("1e4")));
  TEST_ASSERT_FALSE(parse(manifestJson("\"4096\"")));
  TEST_ASSERT_FALSE(parse(manifestJson("4096", std::string(63, 'a'))));
  TEST_ASSERT_FALSE(parse(manifestJson("4096", std::string(64, 'z'))));
  TEST_ASSERT_FALSE(parse(manifestJson("4096", std::string(64, 'a'), "other")));
  TEST_ASSERT_FALSE(parse(manifestJson("4096", std::string(64, 'a'), "t_rgb_21", "merged")));
  auto wrongVersion = manifestJson();
  wrongVersion.replace(wrongVersion.find("v0.2.0"), 6, "v0.3.0");
  TEST_ASSERT_EQUAL_STRING("Invalid manifest version", parseManifest(wrongVersion, 6553600, m, missingField));
  TEST_ASSERT_EQUAL_STRING("Invalid manifest JSON", parseManifest("{", 6553600, m, missingField));
  TEST_ASSERT_EQUAL_STRING("Update board mismatch", parseManifest(manifestJson("4096", std::string(64, 'a'), "other"), 6553600, m, missingField));
  TEST_ASSERT_EQUAL_STRING("Invalid manifest SHA-256", parseManifest(manifestJson("4096", "bad"), 6553600, m, missingField));
  TEST_ASSERT_FALSE(parse("{}"));
  TEST_ASSERT_FALSE(parse(manifestJson().substr(1)));
  TEST_ASSERT_FALSE(parse(manifestJson() + std::string(2048, ' ')));
  auto missing = manifestJson();
  missing.erase(missing.find(",\"chip\""));
  TEST_ASSERT_EQUAL_STRING("Manifest field missing", parseManifest(missing + '}', 6553600, m, missingField));
  TEST_ASSERT_EQUAL_STRING("chip", missingField);
}

static void test_redirects_relative_absolute_and_limit() {
  char next[kMaxUrl + 1];
  for (auto location : {"/ahndwon/xbloom-xscreen/releases/download/v0.2.0/manifest.json",
                        "https://github.com/ahndwon/xbloom-xscreen/releases/download/v0.2.0/manifest.json"}) {
    Redirects redirects;
    const auto tagged = kReleaseBase + "manifest.json";
    TEST_ASSERT_TRUE(redirects.follow(kLatest, location, next));
    TEST_ASSERT_EQUAL_STRING(tagged.c_str(), next);
    TEST_ASSERT_TRUE(redirects.follow(tagged, "https://release-assets.githubusercontent.com/a/file?q=x", next));
    TEST_ASSERT_TRUE(redirects.follow("https://release-assets.githubusercontent.com/a/file?q=x", "next?q=y", next));
    TEST_ASSERT_EQUAL_STRING("https://release-assets.githubusercontent.com/a/next?q=y", next);
    TEST_ASSERT_TRUE(redirects.follow("https://release-assets.githubusercontent.com/a/next?q=y", "/asset?id=x", next));
    TEST_ASSERT_EQUAL_STRING("https://release-assets.githubusercontent.com/asset?id=x", next);
    View rejectedHost;
    TEST_ASSERT_EQUAL_STRING("Too many redirects",
        redirects.resolve("https://release-assets.githubusercontent.com/asset?id=x", "?id=y", next, rejectedHost));
  }
}

static void test_redirects_rejects_bad_locations_and_loops() {
  char next[kMaxUrl + 1];
  const char* cdn = "https://release-assets.githubusercontent.com/asset?q=one";
  auto start = kReleaseBase + "firmware.bin";
  for (const auto& loc : std::vector<std::string>{"http://github.com/unsafe", "https://example.org/fw", "//github.com/unsafe",
      "https://github.com@example.org/fw", "https://objects.githubusercontent.com.evil.invalid/fw",
      "https://objects.githubusercontent.com:443/fw", "/someone/else/releases/download/v0.2.0/firmware.bin",
      "https://api.github.com/repos/ahndwon/xbloom-xscreen/releases/latest", "https://github.com/other",
      "https://objects.githubusercontent.com/a/../b", "https://objects.githubusercontent.com/a#x",
      "https://objects.githubusercontent.com/a\r\nBad: header", kReleaseBase + "manifest.json",
      "https://objects.githubusercontent.com/" + std::string(kMaxUrl, 'x')}) {
    Redirects rejected;
    TEST_ASSERT_FALSE_MESSAGE(rejected.follow(start, loc, next), loc.c_str());
  }
  Redirects loop;
  TEST_ASSERT_TRUE(loop.follow(start, cdn, next));
  TEST_ASSERT_FALSE(loop.follow(cdn, start, next));
  TEST_ASSERT_TRUE(loop.follow(cdn, "?q=two", next));
  const std::string last = next;
  TEST_ASSERT_FALSE(loop.follow(last, cdn, next));
}

static void test_gating_matrix() {
  using otagate::Refuse;
  MachineSnapshot m{};
  auto check = [&] { return gate(m, true, false, false, false); };
  TEST_ASSERT_EQUAL(int(Refuse::None), int(check()));
  TEST_ASSERT_EQUAL(int(Refuse::NoWifi), int(gate(m, false, false, false, false)));
  TEST_ASSERT_EQUAL(int(Refuse::MachineBusy), int(gate(m, true, true, false, false)));
  TEST_ASSERT_EQUAL(int(Refuse::SetupOpen), int(gate(m, true, false, true, false)));
  TEST_ASSERT_EQUAL(int(Refuse::WindowOpen), int(gate(m, true, false, false, true)));
  m.brew.active = true;
  TEST_ASSERT_EQUAL(int(Refuse::Brewing), int(check()));
  m.brew.active = false;
  m.brew.paused = true;
  TEST_ASSERT_EQUAL(int(Refuse::Brewing), int(check()));
  m.brew.paused = false;
  m.preparingSend = true;
  TEST_ASSERT_EQUAL(int(Refuse::Sending), int(check()));
  m.preparingSend = false;
  m.load = xb::LoadState::ArmWait;
  TEST_ASSERT_EQUAL(int(Refuse::Sending), int(check()));
  m.load = xb::LoadState::Armed;
  TEST_ASSERT_EQUAL(int(Refuse::Armed), int(check()));
  m.load = xb::LoadState::None;
  m.link = LinkUi::Ready;
  TEST_ASSERT_EQUAL(int(Refuse::LinkUnknown), int(check()));
  TEST_ASSERT_EQUAL(int(Refuse::None), int(gate(m, true, false, false, false, true)));
  m.stateKnown = true;
  m.state = xb::ST_ARMED;
  TEST_ASSERT_EQUAL(int(Refuse::Armed), int(check()));
  m.state = xb::ST_BREWING_23;
  TEST_ASSERT_EQUAL(int(Refuse::MachineBusy), int(check()));
  m.state = 0xff;
  TEST_ASSERT_EQUAL(int(Refuse::MachineBusy), int(check()));
  m.state = xb::ST_IDLE_PRO;
  TEST_ASSERT_EQUAL(int(Refuse::None), int(check()));
  m.stateKnown = false;
  m.userPaused = true;
  m.link = LinkUi::Paused;
  TEST_ASSERT_EQUAL(int(Refuse::None), int(check()));
}

struct Reader {
  explicit Reader(size_t bytes) : size(bytes) {}
  int read(uint8_t* dest, size_t max) {
    if (calls++ == failAt) return -1;  // the transport reports expired idle time
    const size_t n = std::min({size - pos, max, size_t(64)});
    memset(dest, 1, n);
    pos += n;
    return int(n);
  }
  size_t size, pos = 0;
  int calls = 0, failAt = -1;
};

struct Writer {
  bool begin(uint32_t bytes) { expected = bytes; return true; }
  bool write(const uint8_t*, size_t n) { written += n; return true; }
  bool finish() { finished = written == expected; return finished && validImage; }
  bool setBoot() { ++boots; return true; }
  void abort() { aborted = true; }
  bool validImage = true, finished = false, aborted = false;
  size_t written = 0, expected = 0;
  int boots = 0;
};

struct Digest {
  // Fake digest records every byte it receives and distinguishes different payload lengths.
  bool add(const uint8_t* data, size_t n) {
    for (size_t j = 0; j < n; ++j) sum += data[j];
    return true;
  }
  bool finish(uint8_t* out) { memset(out, 0, 32); out[0] = uint8_t(sum); return true; }
  unsigned sum = 0;
};

static Result stream(Reader& reader, Writer& writer, Manifest m, Ticket* cancel = nullptr, uint32_t id = 0,
                     bool abortBeforeCommit = false) {
  uint8_t buffer[67];
  Digest digest;
  return install(m, buffer, sizeof buffer, reader, writer, digest, [&] {
    return cancel && !cancel->pending(id);
  }, [](uint32_t, uint32_t) {}, [&] {
    if (!cancel) return true;
    if (abortBeforeCommit) cancel->cancel(id);
    return cancel->claim(id);
  });
}

static void test_stream_success() {
  Manifest m{271, {15}};
  Reader reader(271);
  Writer writer;
  TEST_ASSERT_EQUAL(int(Result::Ok), int(stream(reader, writer, m)));
  TEST_ASSERT_TRUE(writer.finished);
  TEST_ASSERT_EQUAL(271, writer.written);
  TEST_ASSERT_EQUAL(1, writer.boots);
  TEST_ASSERT_FALSE(writer.aborted);
}

static void test_size_checksum_and_flash_fail_closed() {
  const Manifest valid{271, {15}};
  const Manifest wrongHash{271, {16}};
  for (size_t length : {size_t(270), size_t(272)}) {
    Reader reader(length);
    Writer writer;
    TEST_ASSERT_EQUAL(int(Result::Size), int(stream(reader, writer, valid)));
    TEST_ASSERT_EQUAL(0, writer.boots);
    TEST_ASSERT_TRUE(writer.aborted);
  }
  Reader complete(271);
  Writer wrong;
  TEST_ASSERT_EQUAL(int(Result::Checksum), int(stream(complete, wrong, wrongHash)));
  TEST_ASSERT_FALSE(wrong.finished);
  TEST_ASSERT_EQUAL(0, wrong.boots);
  TEST_ASSERT_TRUE(wrong.aborted);
  Reader completeAgain(271);
  Writer invalidImage;
  invalidImage.validImage = false;
  TEST_ASSERT_EQUAL(int(Result::Flash), int(stream(completeAgain, invalidImage, valid)));
  TEST_ASSERT_EQUAL(0, invalidImage.boots);
}

static void test_timeout_and_cancel_before_commit() {
  Manifest m{271, {15}};
  Reader stalled(271);
  stalled.failAt = 2;
  Writer partial;
  TEST_ASSERT_EQUAL(int(Result::Network), int(stream(stalled, partial, m)));
  TEST_ASSERT_EQUAL(128, partial.written);
  TEST_ASSERT_EQUAL(0, partial.boots);
  TEST_ASSERT_TRUE(partial.aborted);
  Ticket local;
  uint32_t id = local.start();
  Reader reader(271);
  Writer writer;
  TEST_ASSERT_EQUAL(int(Result::Cancelled), int(stream(reader, writer, m, &local, id, true)));
  TEST_ASSERT_EQUAL(0, writer.boots);
  TEST_ASSERT_TRUE(writer.aborted);
  id = local.start();
  TEST_ASSERT_TRUE(local.claim(id));
  local.cancel(id);
  TEST_ASSERT_TRUE(local.committing());
  local.unclaim(id);
  TEST_ASSERT_TRUE(local.pending(id));
}

static bool phyInitialized = false;
static unsigned wifiInits = 0;
bool esp_phy_is_initialized() { return phyInitialized; }
extern "C" esp_err_t __wrap_esp_wifi_init(const wifi_init_config_t*);
extern "C" esp_err_t __real_esp_wifi_init(const wifi_init_config_t* config) {
  ++wifiInits;
  TEST_ASSERT_EQUAL(4, config->rx_buffers);
  if (config->nvs_enable) {
    Preferences prefs;
    prefs.begin("dummy_driver", false);
    prefs.putBool("boot", true);
  }
  return 0;
}
bool wifi::staConnect(uint32_t, bool (*stop)()) {
  if (stop && stop()) return false;
  char ssid[33], pass[65];
  if (!settings::wifi(ssid, sizeof ssid, pass, sizeof pass)) return false;
  const wifi_init_config_t config{1, 4};
  return __wrap_esp_wifi_init(&config) == 0;
}

static void test_update_credentials_and_wifi_have_zero_nvs_writes() {
  settings::begin("dummy_update");
  TEST_ASSERT_FALSE(settings::haveWifi());
  settings::setWifi("example-network", "example-pass");
  const auto before = fakeNvs().ns;
  fakeNvs().writes.clear();
  TEST_ASSERT_TRUE(settings::haveWifi());
  TEST_ASSERT_FALSE(wifi::staConnectForUpdate(15000, nullptr));
  TEST_ASSERT_EQUAL(0, wifiInits);
  phyInitialized = true;
  TEST_ASSERT_TRUE(wifi::staConnectForUpdate(15000, nullptr));
  TEST_ASSERT_EQUAL(1, wifiInits);
  TEST_ASSERT_TRUE(fakeNvs().writes.empty());
  TEST_ASSERT_TRUE(fakeNvs().ns == before);
  TEST_ASSERT_TRUE(wifi::staConnect(15000));
  TEST_ASSERT_EQUAL(1, fakeNvs().writes.size());  // the spy detects ordinary Wi-Fi init
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_semver);
  RUN_TEST(test_real_manifest_and_firmware_url);
  RUN_TEST(test_fragmented_http_bodies);
  RUN_TEST(test_github_header_chain);
  RUN_TEST(test_github_header_errors);
  RUN_TEST(test_manifest_contract);
  RUN_TEST(test_redirects_relative_absolute_and_limit);
  RUN_TEST(test_redirects_rejects_bad_locations_and_loops);
  RUN_TEST(test_gating_matrix);
  RUN_TEST(test_stream_success);
  RUN_TEST(test_size_checksum_and_flash_fail_closed);
  RUN_TEST(test_timeout_and_cancel_before_commit);
  RUN_TEST(test_update_credentials_and_wifi_have_zero_nvs_writes);
  return UNITY_END();
}
