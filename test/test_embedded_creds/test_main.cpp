// Credential lifetime (PLAN.md §6) through the PRODUCTION paths: actions::requestLogin (portal
// + keyboard), creds::take, and cloud::login's cleanup. No network is contacted: the device
// clock is unset at test time, so cloud::login stops at its clock check, which must still wipe
// the caller's password and the body buffer.
#include <Arduino.h>
#include <unity.h>

#include "../../src/app/actions.cpp"
#include "../../src/app/credential_slot.cpp"
#include "../../src/app/events.cpp"
#include "../../src/app/radio_arbiter.cpp"
#include "../../src/app/settings.cpp"
#include "../../src/net/cloud_client.cpp"
#include "../../src/net/cloud_tls.cpp"
#include "../../src/net/update_wifi.cpp"
#include "../../src/net/recipe_store.cpp"
#include "../../src/net/rsa.cpp"

void setUp() {}
void tearDown() {}

static const char* kPw = "test-only-password-Zq7";

static bool allZero(const void* p, size_t n) {
  const uint8_t* b = static_cast<const uint8_t*>(p);
  for (size_t i = 0; i < n; ++i)
    if (b[i]) return false;
  return true;
}

static void test_request_login_success_then_take_wipes() {
  g_q.netCmd = xQueueCreate(1, sizeof(NetCmd));
  TEST_ASSERT_TRUE(actions::requestLogin("a@b.invalid", kPw));
  TEST_ASSERT_FALSE(creds::empty());
  NetCmd c;
  TEST_ASSERT_TRUE(xQueueReceive(g_q.netCmd, &c, 0) == pdTRUE);
  TEST_ASSERT_EQUAL(int(NetCmdType::Login), int(c.type));
  TEST_ASSERT_TRUE(allZero(c.arg, sizeof c.arg));  // the queue item carries no credentials
  char e[96], p[128];
  TEST_ASSERT_TRUE(creds::take(e, sizeof e, p, sizeof p));
  TEST_ASSERT_TRUE(creds::empty());
  creds::zero(p, sizeof p);
  vQueueDelete(g_q.netCmd);
  g_q.netCmd = nullptr;
}

static void test_request_login_queue_full_rolls_back() {
  g_q.netCmd = xQueueCreate(1, sizeof(NetCmd));
  postNet(NetCmdType::SyncRecipes);  // fill it
  TEST_ASSERT_FALSE(actions::requestLogin("a@b.invalid", kPw));
  TEST_ASSERT_TRUE(creds::empty());
  vQueueDelete(g_q.netCmd);
  g_q.netCmd = nullptr;
  TEST_ASSERT_FALSE(actions::requestLogin("a@b.invalid", kPw));  // no queue at all
  TEST_ASSERT_TRUE(creds::empty());
}

static void test_rejected_input_leaves_slot_empty() {
  char big[200];
  memset(big, 'x', sizeof big - 1);
  big[sizeof big - 1] = 0;
  TEST_ASSERT_FALSE(actions::requestLogin("a@b.invalid", big));
  TEST_ASSERT_TRUE(creds::empty());
}

static void test_production_login_cleanup_on_early_return() {
  TEST_ASSERT_FALSE(cloud::clockValid());  // precondition: no network, no wall clock
  char email[96] = "a@b.invalid";
  char pw[128];
  strcpy(pw, kPw);
  xc::Session s;
  const cloud::Result r = cloud::login(email, pw, s);
  TEST_ASSERT_EQUAL(int(xc::CloudErr::Time), int(r.err));
  TEST_ASSERT_TRUE(allZero(pw, strlen(kPw)));
  TEST_ASSERT_TRUE(cloud::loginBufferIsZero());
  TEST_ASSERT_FALSE(s.valid());
}

static void test_login_body_buffer_wiped_on_overflow() {
  char small[24];
  TEST_ASSERT_EQUAL(0, xc::buildLoginJson(small, sizeof small, "a@b.invalid", kPw));
  TEST_ASSERT_TRUE(allZero(small, sizeof small));
}

void setup() {
  delay(2000);
  radio::begin();
  UNITY_BEGIN();
  RUN_TEST(test_request_login_success_then_take_wipes);
  RUN_TEST(test_request_login_queue_full_rolls_back);
  RUN_TEST(test_rejected_input_leaves_slot_empty);
  RUN_TEST(test_production_login_cleanup_on_early_return);
  RUN_TEST(test_login_body_buffer_wiped_on_overflow);
  UNITY_END();
}
void loop() {}
