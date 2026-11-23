#include <unity.h>

#include "../../src/net/sta_setup_session.h"
#include "xc_ca_bundle.h"
#include "xc_cancel.h"

void setUp() {}
void tearDown() {}

namespace {
constexpr uint8_t kCaData[] = {
    0, 2,
    0, 3, 0, 1, 0x30, 1, 'A', 0x11,
    0, 3, 0, 1, 0x30, 1, 'B', 0x22,
    0x07, 0xE4, 1, 1, 0, 0, 0, 0x07, 0xE8, 12, 31, 23, 59, 59,  // 2020 through 2024
    0x07, 0xE9, 1, 1, 0, 0, 0, 0x07, 0xEE, 12, 31, 23, 59, 59,  // 2025 through 2030
};

void test_anchor_lookup_uses_the_matching_issuers_dates() {
  const xc::CaBundle bundle(kCaData, sizeof kCaData);
  TEST_ASSERT_EQUAL(18, bundle.trustSize());
  constexpr uint8_t a[] = {0x30, 1, 'A'};
  constexpr uint8_t b[] = {0x30, 1, 'B'};
  xc::CertValidity dates{};
  TEST_ASSERT_TRUE(bundle.validityForIssuer(a, sizeof a, dates));
  TEST_ASSERT_TRUE(xc::certTimeValid(dates.from, dates.to, {2024, 12, 31, 23, 59, 59}));
  TEST_ASSERT_FALSE(xc::certTimeValid(dates.from, dates.to, {2025, 1, 1, 0, 0, 0}));
  TEST_ASSERT_TRUE(bundle.validityForIssuer(b, sizeof b, dates));
  TEST_ASSERT_FALSE(xc::certTimeValid(dates.from, dates.to, {2024, 12, 31, 23, 59, 59}));
  TEST_ASSERT_TRUE(xc::certTimeValid(dates.from, dates.to, {2025, 1, 1, 0, 0, 0}));
  TEST_ASSERT_FALSE(bundle.validityForIssuer(b, sizeof b - 1, dates));
  constexpr uint8_t unlisted[] = {0x30, 1, 'C'};
  TEST_ASSERT_FALSE(bundle.validityForIssuer(unlisted, sizeof unlisted, dates));
}

void test_anchor_by_subject_needs_the_pinned_key() {
  const xc::CaBundle bundle(kCaData, sizeof kCaData);
  constexpr uint8_t b[] = {0x30, 1, 'B'};
  constexpr uint8_t keyB[] = {0x22}, keyA[] = {0x11}, longKey[] = {0x22, 0x00};
  xc::CertValidity dates{};
  TEST_ASSERT_TRUE(bundle.anchorForSubjectKey(b, sizeof b, keyB, sizeof keyB, dates));
  TEST_ASSERT_TRUE(xc::certTimeValid(dates.from, dates.to, {2025, 1, 1, 0, 0, 0}));
  TEST_ASSERT_FALSE(bundle.anchorForSubjectKey(b, sizeof b, keyA, sizeof keyA, dates));      // other key
  TEST_ASSERT_FALSE(bundle.anchorForSubjectKey(b, sizeof b, longKey, sizeof longKey, dates));  // prefix only
  constexpr uint8_t c[] = {0x30, 1, 'C'};
  TEST_ASSERT_FALSE(bundle.anchorForSubjectKey(c, sizeof c, keyB, sizeof keyB, dates));
  TEST_ASSERT_FALSE(bundle.anchorForSubjectKey(b, sizeof b - 1, keyB, sizeof keyB, dates));
}

void test_anchor_bundle_rejects_missing_dates_and_ambiguous_subject() {
  const xc::CaBundle truncated(kCaData, sizeof kCaData - 1);
  TEST_ASSERT_EQUAL(0, truncated.trustSize());
  uint8_t dup[sizeof kCaData];
  std::memcpy(dup, kCaData, sizeof dup);
  dup[16] = 'A';  // same DER subject, different key
  const xc::CaBundle ambiguous(dup, sizeof dup);
  TEST_ASSERT_EQUAL(0, ambiguous.trustSize());
}

void test_cancellation_and_commit_have_one_winner() {
  xc::Cancellation cancellation;
  cancellation.request();
  TEST_ASSERT_FALSE(cancellation.requested());  // no operation to cancel
  cancellation.begin();
  cancellation.request();
  TEST_ASSERT_TRUE(cancellation.requested());
  TEST_ASSERT_FALSE(cancellation.claimCommit());
  cancellation.end();

  cancellation.begin();
  TEST_ASSERT_FALSE(cancellation.requested());
  TEST_ASSERT_TRUE(cancellation.claimCommit());
  cancellation.request();
  TEST_ASSERT_FALSE(cancellation.requested());  // commit already claimed
  TEST_ASSERT_FALSE(cancellation.claimCommit());
  cancellation.end();
}

using Session = portal::StaSetupSession;
using Attempt = Session::Attempt;
constexpr char kToken[] = "12345678901234567890123456789012";

void test_sta_session_binds_to_ip_and_token_and_expires() {
  Session session;
  session.open(100);
  TEST_ASSERT_FALSE(session.accepts(100, 42, kToken, Session::kTokenChars));
  TEST_ASSERT_EQUAL(Attempt::Granted, session.attempt(200, true));
  session.grant(200, 42, kToken);
  TEST_ASSERT_EQUAL(Attempt::Closed, session.attempt(200, true));
  TEST_ASSERT_TRUE(session.accepts(201, 42, kToken, Session::kTokenChars));
  TEST_ASSERT_FALSE(session.accepts(201, 43, kToken, Session::kTokenChars));
  TEST_ASSERT_FALSE(session.accepts(201, 42, kToken, Session::kTokenChars - 1));
  TEST_ASSERT_FALSE(session.accepts(201, 42, "12345678901234567890123456789013", Session::kTokenChars));
  TEST_ASSERT_TRUE(session.accepts(200 + Session::kSessionMs - 1, 42, kToken, Session::kTokenChars));
  TEST_ASSERT_FALSE(session.accepts(200 + Session::kSessionMs, 42, kToken, Session::kTokenChars));
  session.open(300);
  TEST_ASSERT_FALSE(session.accepts(301, 42, kToken, Session::kTokenChars));
}

void test_sta_pin_rate_limit_and_lockout() {
  Session session;
  session.open(100);
  uint32_t now = 100;
  for (unsigned i = 0; i < Session::kMaxFailures; ++i) {
    TEST_ASSERT_EQUAL(Attempt::Wrong, session.attempt(now, false));
    if (i + 1 < Session::kMaxFailures) {
      TEST_ASSERT_EQUAL(Attempt::Wait, session.attempt(now + Session::kRetryMs - 1, true));
      TEST_ASSERT_EQUAL(Attempt::Wait, session.attempt(now + Session::kRetryMs - 1, false));
    }
    now += Session::kRetryMs;
  }
  TEST_ASSERT_TRUE(session.expired(now));
  TEST_ASSERT_EQUAL(Attempt::Closed, session.attempt(now, true));
  session.open(now);
  TEST_ASSERT_EQUAL(Attempt::Granted, session.attempt(now, true));
}

void test_sta_hard_deadline_overrides_late_grant_across_millis_wrap() {
  Session session;
  const uint32_t start = UINT32_MAX - 500;
  const uint32_t expires = start + Session::kWindowMs;
  session.open(start);
  TEST_ASSERT_EQUAL(Attempt::Granted, session.attempt(expires - 2, true));
  session.grant(expires - 2, 42, kToken);
  TEST_ASSERT_TRUE(session.accepts(expires - 1, 42, kToken, Session::kTokenChars));
  TEST_ASSERT_FALSE(session.accepts(expires, 42, kToken, Session::kTokenChars));
  TEST_ASSERT_EQUAL(Attempt::Closed, session.attempt(expires, true));
}
}  // namespace

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_anchor_lookup_uses_the_matching_issuers_dates);
  RUN_TEST(test_anchor_by_subject_needs_the_pinned_key);
  RUN_TEST(test_anchor_bundle_rejects_missing_dates_and_ambiguous_subject);
  RUN_TEST(test_cancellation_and_commit_have_one_winner);
  RUN_TEST(test_sta_session_binds_to_ip_and_token_and_expires);
  RUN_TEST(test_sta_pin_rate_limit_and_lockout);
  RUN_TEST(test_sta_hard_deadline_overrides_late_grant_across_millis_wrap);
  return UNITY_END();
}
