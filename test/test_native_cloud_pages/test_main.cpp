#include <unity.h>

#include <string>
#include <vector>

#include "../fixtures/cloud_json.h"
#include "xc_forms.h"
#include "xc_map.h"

using namespace xb;
using namespace xc;

void setUp() {}
void tearDown() {}

static void collect(void* ctx, const Recipe& r) { static_cast<std::vector<Recipe>*>(ctx)->push_back(r); }

static std::string pageJson(int rows, int idBase = 1) {
  std::string j = "{\"result\":\"success\",\"list\":[";
  for (int i = 0; i < rows; ++i) {
    if (i) j += ",";
    j += "{\"tableId\":" + std::to_string(idBase + i) +
         ",\"theName\":\"R\",\"dose\":15,\"cupType\":2,\"podsVo\":{\"x\":[1,2,3]},"
         "\"pourList\":[{\"volume\":100,\"temperature\":92,\"flowRate\":3.0,\"pausing\":5,\"pattern\":2}]}";
  }
  return j + "]}";
}

static PageResult parse(const std::string& json, int http, std::vector<Recipe>& out, int model = 1) {
  JsonDocument filter, doc;
  makeListFilter(filter);
  const bool ok = deserializeJson(doc, json, DeserializationOption::Filter(filter)) == DeserializationError::Ok;
  return parseListPage(http, ok, doc.as<JsonVariantConst>(), model, collect, &out);
}

static void test_filter_drops_pods_and_maps_rows() {
  std::vector<Recipe> out;
  PageResult r = parse(pageJson(3), 200, out);
  TEST_ASSERT_EQUAL(int(CloudErr::None), int(r.env.err));
  TEST_ASSERT_EQUAL(3, r.rows);
  TEST_ASSERT_EQUAL(3, out.size());
  TEST_ASSERT_EQUAL(1, out[0].model);
}

static void test_cancel_during_page_mapping_skips_remaining_rows() {
  JsonDocument doc;
  TEST_ASSERT_TRUE(deserializeJson(doc, pageJson(3)) == DeserializationError::Ok);
  static unsigned calls;
  calls = 0;
  std::vector<Recipe> out;
  const PageResult r = parseListPage(200, true, doc.as<JsonVariantConst>(), 1, collect, &out, {},
                                     [] { return ++calls > 1; });
  TEST_ASSERT_EQUAL(1, out.size());
  TEST_ASSERT_EQUAL(int(CloudErr::Network), int(r.env.err));
}

static void test_walk_short_page_ends() {
  PartitionWalk w(1);
  std::vector<Recipe> out;
  TEST_ASSERT_EQUAL(int(PartitionWalk::Next::Done), int(w.onPage(parse(pageJson(42), 200, out))));
  TEST_ASSERT_EQUAL(42, w.collected());
}

static void test_walk_exactly_full_then_empty() {
  PartitionWalk w(1);
  std::vector<Recipe> out;
  TEST_ASSERT_EQUAL(int(PartitionWalk::Next::Fetch), int(w.onPage(parse(pageJson(100), 200, out))));
  TEST_ASSERT_EQUAL(2, w.page());
  TEST_ASSERT_EQUAL(int(PartitionWalk::Next::Done), int(w.onPage(parse("{\"result\":\"success\",\"list\":[]}", 200, out))));
  TEST_ASSERT_EQUAL(100, w.collected());
}

static void test_walk_missing_list_page1_empty_vs_midwalk_error() {
  std::vector<Recipe> out;
  PartitionWalk a(2);
  TEST_ASSERT_EQUAL(int(PartitionWalk::Next::Done), int(a.onPage(parse("{\"result\":\"success\"}", 200, out))));
  TEST_ASSERT_EQUAL(0, a.collected());
  PartitionWalk b(1);
  b.onPage(parse(pageJson(100), 200, out));
  TEST_ASSERT_EQUAL(int(PartitionWalk::Next::Error), int(b.onPage(parse("{\"result\":\"success\"}", 200, out))));
  TEST_ASSERT_EQUAL(int(CloudErr::Shape), int(b.error()));
}

static void test_walk_page_cap() {
  PartitionWalk w(1);
  PageResult full;
  full.rows = 100;
  for (int i = 1; i < kPageCap; ++i) TEST_ASSERT_EQUAL(int(PartitionWalk::Next::Fetch), int(w.onPage(full)));
  TEST_ASSERT_EQUAL(int(PartitionWalk::Next::Error), int(w.onPage(full)));
  TEST_ASSERT_EQUAL(int(CloudErr::Shape), int(w.error()));
}

static void test_error_classification() {
  std::vector<Recipe> out;
  TEST_ASSERT_EQUAL(int(CloudErr::Http), int(parse(pageJson(1), 502, out).env.err));
  TEST_ASSERT_EQUAL(int(CloudErr::Format), int(parse("<html>captive portal</html>", 200, out).env.err));
  TEST_ASSERT_EQUAL(int(CloudErr::Format), int(parse("{\"foo\":1}", 200, out).env.err));
  PageResult r = parse("{\"result\":\"fail\",\"info\":\"token invalid\"}", 200, out);
  TEST_ASSERT_EQUAL(int(CloudErr::Rejected), int(r.env.err));
  TEST_ASSERT_EQUAL_STRING("token invalid", r.env.info);
  PartitionWalk w(1);
  TEST_ASSERT_EQUAL(int(PartitionWalk::Next::Error), int(w.onPage(r)));
  TEST_ASSERT_EQUAL(int(CloudErr::Rejected), int(w.error()));
}

static void test_detail_envelope_unwraps() {
  JsonDocument filter, doc;
  makeDetailFilter(filter);
  deserializeJson(doc, J_DETAIL, DeserializationOption::Filter(filter));
  Recipe r;
  Envelope e = parseDetail(200, true, doc.as<JsonVariantConst>(), r);
  TEST_ASSERT_EQUAL(int(CloudErr::None), int(e.err));
  TEST_ASSERT_EQUAL_STRING("Shared", r.name);
  TEST_ASSERT_EQUAL(int(Source::Share), r.source);
  TEST_ASSERT_TRUE(recipeSendable(r));
  // a bare row is NOT a detail envelope
  JsonDocument bare;
  deserializeJson(bare, "{\"result\":\"success\",\"theName\":\"x\"}");
  TEST_ASSERT_EQUAL(int(CloudErr::Shape), int(parseDetail(200, true, bare.as<JsonVariantConst>(), r).err));
}

static void test_login_parse_and_token_verbatim() {
  JsonDocument d;
  deserializeJson(d, J_LOGIN_OK);
  Session s;
  TEST_ASSERT_EQUAL(int(CloudErr::None), int(parseLogin(d.as<JsonVariantConst>(), s)));
  TEST_ASSERT_EQUAL(777, s.memberId);
  TEST_ASSERT_EQUAL_STRING("tok%2Fen%2Bxyz", s.token);  // never URL-decoded
  std::string form = buildListForm(s, 2, 100, 1);
  TEST_ASSERT_NOT_NULL(strstr(form.c_str(), "\"token\":\"tok%2Fen%2Bxyz\""));
  TEST_ASSERT_EQUAL_STRING(
      "{\"interfaceVersion\":20240918,\"skey\":\"testskey\",\"phoneType\":\"Android\",\"clientType\":2,"
      "\"languageType\":1,\"memberId\":777,\"token\":\"tok%2Fen%2Bxyz\",\"pageNumber\":2,\"countPerPage\":100,"
      "\"adaptedModel\":1}",
      form.c_str());
  JsonDocument n;
  deserializeJson(n, J_LOGIN_NOTOKEN);
  TEST_ASSERT_EQUAL(int(CloudErr::Shape), int(parseLogin(n.as<JsonVariantConst>(), s)));
  JsonDocument b;
  deserializeJson(b, J_LOGIN_BAD);
  Envelope e = classify(200, true, b.as<JsonVariantConst>());
  TEST_ASSERT_EQUAL(int(CloudErr::Rejected), int(e.err));
}

static void test_login_json_fixed_buffer_and_escaping() {
  char buf[256];
  size_t n = buildLoginJson(buf, sizeof buf, "a@b.invalid", "p\"w\\d");
  TEST_ASSERT_TRUE(n > 0);
  TEST_ASSERT_EQUAL_STRING(
      "{\"email\":\"a@b.invalid\",\"password\":\"p\\\"w\\\\d\",\"jpushId\":\"\",\"interfaceVersion\":20240918,"
      "\"skey\":\"testskey\",\"phoneType\":\"Android\",\"clientType\":2,\"languageType\":1}",
      buf);
  JsonDocument d;
  TEST_ASSERT_EQUAL(int(DeserializationError::Ok), int(deserializeJson(d, buf).code()));
  TEST_ASSERT_EQUAL_STRING("p\"w\\d", d["password"].as<const char*>());
  char small[40];
  TEST_ASSERT_EQUAL(0, buildLoginJson(small, sizeof small, "a@b.invalid", "secret-password"));
  for (char c : small) TEST_ASSERT_EQUAL(0, c);  // wiped on the early return
}

static void test_share_id_parsing() {
  char id[65];
  TEST_ASSERT_TRUE(parseShareId("https://share-h5.xbloom.com/?id=Ab%2Bc%3D&lang=en", id, sizeof id));
  TEST_ASSERT_EQUAL_STRING("Ab+c=", id);
  TEST_ASSERT_TRUE(parseShareId("  XyZ123 ", id, sizeof id));
  TEST_ASSERT_EQUAL_STRING("XyZ123", id);
  TEST_ASSERT_FALSE(parseShareId("", id, sizeof id));
  std::string body = buildDetailBody("Ab+c=");
  TEST_ASSERT_EQUAL_STRING("{\"tableIdOfRSA\":\"Ab+c=\",\"interfaceVersion\":19700101,\"skey\":\"testskey\"}",
                           body.c_str());
}

// A present but wrong-typed "list" is a shape error through the production filter (review #18).
static void test_malformed_list_is_error_not_empty() {
  std::vector<Recipe> out;
  for (const char* j : {"{\"result\":\"success\",\"list\":{\"a\":1}}", "{\"result\":\"success\",\"list\":\"x\"}",
                        "{\"result\":\"success\",\"list\":7}", "{\"result\":\"success\",\"list\":null}"}) {
    PageResult r = parse(j, 200, out);
    TEST_ASSERT_EQUAL_MESSAGE(int(CloudErr::Shape), int(r.env.err), j);
    PartitionWalk w(1);
    TEST_ASSERT_EQUAL(int(PartitionWalk::Next::Error), int(w.onPage(r)));
  }
}

struct FakeCloud {
  const char* p1[3];  // per model: page-1 JSON
  std::vector<Recipe> got;
};
static PageResult fakeFetch(void* ctx, int model, int page) {
  FakeCloud* f = static_cast<FakeCloud*>(ctx);
  return parse(page == 1 ? f->p1[model] : "{\"result\":\"success\",\"list\":[]}", 200, f->got, model);
}

// The both-partition commit path: malformed lists never yield an "ok" (empty) collection.
static void test_both_partition_commit_path() {
  const std::string good = pageJson(3);
  FakeCloud a{{nullptr, "{\"result\":\"success\",\"list\":{}}", "{\"result\":\"success\",\"list\":\"x\"}"}, {}};
  SyncOutcome o = walkPartitions(fakeFetch, &a);
  TEST_ASSERT_FALSE(o.ok);
  TEST_ASSERT_EQUAL(1, o.failedModel);
  FakeCloud b{{nullptr, good.c_str(), "{\"result\":\"success\",\"list\":7}"}, {}};
  o = walkPartitions(fakeFetch, &b);
  TEST_ASSERT_FALSE(o.ok);
  TEST_ASSERT_EQUAL(2, o.failedModel);
  TEST_ASSERT_EQUAL(int(CloudErr::Shape), int(o.err));
  FakeCloud c{{nullptr, good.c_str(), "{\"result\":\"success\"}"}, {}};  // absent = empty partition
  o = walkPartitions(fakeFetch, &c);
  TEST_ASSERT_TRUE(o.ok);
  TEST_ASSERT_EQUAL(3, c.got.size());
}

static void test_cert_time_window() {
  const CertTime from = {2025, 1, 10, 0, 0, 0}, to = {2026, 2, 10, 23, 59, 59};
  TEST_ASSERT_TRUE(certTimeValid(from, to, CertTime{2025, 6, 1, 12, 0, 0}));
  TEST_ASSERT_TRUE(certTimeValid(from, to, CertTime{2025, 1, 10, 0, 0, 0}));     // first second
  TEST_ASSERT_TRUE(certTimeValid(from, to, CertTime{2026, 2, 10, 23, 59, 59}));  // last second
  TEST_ASSERT_FALSE(certTimeValid(from, to, CertTime{2026, 2, 11, 0, 0, 0}));    // expired
  TEST_ASSERT_FALSE(certTimeValid(from, to, CertTime{2025, 1, 9, 23, 59, 59}));  // not yet valid
  TEST_ASSERT_FALSE(certTimeValid(from, to, CertTime{1970, 1, 1, 0, 0, 0}));     // clock unset
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_filter_drops_pods_and_maps_rows);
  RUN_TEST(test_cancel_during_page_mapping_skips_remaining_rows);
  RUN_TEST(test_walk_short_page_ends);
  RUN_TEST(test_walk_exactly_full_then_empty);
  RUN_TEST(test_walk_missing_list_page1_empty_vs_midwalk_error);
  RUN_TEST(test_walk_page_cap);
  RUN_TEST(test_error_classification);
  RUN_TEST(test_detail_envelope_unwraps);
  RUN_TEST(test_login_parse_and_token_verbatim);
  RUN_TEST(test_login_json_fixed_buffer_and_escaping);
  RUN_TEST(test_share_id_parsing);
  RUN_TEST(test_malformed_list_is_error_not_empty);
  RUN_TEST(test_both_partition_commit_path);
  RUN_TEST(test_cert_time_window);
  return UNITY_END();
}
