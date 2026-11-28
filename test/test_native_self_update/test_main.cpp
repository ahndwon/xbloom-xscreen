#include <unity.h>

#include <string>
#include <vector>

#include "Preferences.h"
#include "app/settings.h"
#include "app/update_gate.h"
#include "app/update_ticket.h"
#include "esp_wifi.h"
#include "net/wifi_mgr.h"
#include "xb_update.h"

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
std::string releaseJson(std::string assets) {
  return "{\"tag_name\":\"v0.2.0\",\"extra\":{\"ok\":[true,null,42.5e+2]},\"assets\":[" + assets + "]}";
}
std::string asset(std::string name, std::string url) {
  return "{\"name\":\"" + name + "\",\"browser_download_url\":\"" + url + "\"}";
}

static void test_release_assets() {
  const auto manifest = asset("manifest.json", kReleaseBase + "manifest.json");
  const auto firmware = asset("firmware.bin", kReleaseBase + "firmware.bin");
  Release release;
  TEST_ASSERT_TRUE(parseRelease(releaseJson(manifest + ',' + firmware + ',' + asset("notes.txt", "ignored")), release));
  TEST_ASSERT_EQUAL_STRING("v0.2.0", release.tag);
  TEST_ASSERT_EQUAL_STRING((kReleaseBase + "firmware.bin").c_str(), release.firmware);
  TEST_ASSERT_EQUAL_STRING((kReleaseBase + "manifest.json").c_str(), release.manifest);
  TEST_ASSERT_FALSE(parseRelease(releaseJson(manifest), release));
  TEST_ASSERT_FALSE(parseRelease(releaseJson(firmware), release));
  TEST_ASSERT_FALSE(parseRelease(releaseJson(manifest + ',' + firmware + ',' + firmware), release));
  TEST_ASSERT_FALSE(parseRelease(releaseJson(manifest + ',' + asset("firmware.bin", kReleaseBase + "manifest.json")), release));
  TEST_ASSERT_FALSE(parseRelease(releaseJson(manifest + ',' + asset("firmware.bin", "https://example.org/firmware.bin")), release));
  TEST_ASSERT_FALSE(parseRelease(releaseJson(manifest + ',' + asset("firmware.bin", std::string(19000, 'a'))), release));
  TEST_ASSERT_FALSE(parseRelease(releaseJson(manifest + ',' + firmware) + "\n{}", release));
  TEST_ASSERT_FALSE(parseRelease("{tag_name:'v0.2.0',\"assets\":[]}", release));
  TEST_ASSERT_FALSE(parseRelease("{\"assets\":{}}", release));
  std::string many = manifest + ',' + firmware;
  for (int i = 0; i < 31; ++i) many += ',' + asset("notes.txt", "ignored");
  TEST_ASSERT_FALSE(parseRelease(releaseJson(many), release));
}

std::string manifestJson(std::string size = "4096", std::string sha = std::string(64, 'a'),
                         std::string board = "t_rgb_21", std::string image = "app-only") {
  return "{\"size\":" + size + ",\"sha256\":\"" + sha + "\",\"board\":\"" + board +
         "\",\"image_type\":\"" + image + "\",\"name\":\"xbloom-xscreen\",\"version\":\"0.2.0\","
         "\"tag\":\"v0.2.0\",\"file\":\"firmware.bin\",\"chip\":\"esp32s3\",\"app_slot_bytes\":6553600}";
}

static void test_manifest_contract() {
  Manifest m;
  const auto parse = [&](const std::string& json) { return parseManifest(json, "v0.2.0", 6553600, m); };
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
  TEST_ASSERT_FALSE(parseManifest(manifestJson(), "v0.3.0", 6553600, m));
  TEST_ASSERT_FALSE(parse("{}"));
  TEST_ASSERT_FALSE(parse(manifestJson().substr(1)));
  TEST_ASSERT_FALSE(parse(manifestJson() + std::string(2048, ' ')));
  auto missing = manifestJson();
  missing.erase(missing.find(",\"chip\""));
  TEST_ASSERT_FALSE(parse(missing + '}'));
}

static void test_redirects_relative_absolute_and_limit() {
  char next[kMaxUrl + 1];
  Redirects redirects;
  TEST_ASSERT_TRUE(redirects.follow(kReleaseBase + "manifest.json", "https://objects.githubusercontent.com/a/file?q=x", next));
  TEST_ASSERT_TRUE(redirects.follow("https://objects.githubusercontent.com/a/file?q=x", "next?q=y", next));
  TEST_ASSERT_EQUAL_STRING("https://objects.githubusercontent.com/a/next?q=y", next);
  TEST_ASSERT_TRUE(redirects.follow("https://objects.githubusercontent.com/a/next?q=y", "/asset?id=x", next));
  TEST_ASSERT_EQUAL_STRING("https://objects.githubusercontent.com/asset?id=x", next);
  TEST_ASSERT_TRUE(redirects.follow("https://objects.githubusercontent.com/asset?id=x", "?id=y", next));
  TEST_ASSERT_FALSE(redirects.follow("https://objects.githubusercontent.com/asset?id=y", "/one-too-many", next));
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
  RUN_TEST(test_release_assets);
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
