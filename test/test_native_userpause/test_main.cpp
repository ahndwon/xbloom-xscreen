// XS-11: the user's machine-disconnect pause (lib/xbloom_proto/src/xb_userpause.h) and what the
// FSM does on the drop: an armed recipe is left on the machine, no cancel / no frame is sent.
#include <unity.h>
#include "../fixtures/fsm_harness.h"
#include "xb_commands.h"
#include "xb_userpause.h"

using namespace xb;
using Cmd = UserPause::Cmd;
using Act = UserPause::Act;

void setUp() {}
void tearDown() {}

static void test_boot_is_unpaused_and_connects() {
  UserPause p;  // every boot (RAM only): reconnects as before
  TEST_ASSERT_FALSE(p.paused());
  TEST_ASSERT_TRUE(p.mayScan(true));
  TEST_ASSERT_FALSE(p.mayScan(false));
  for (Cmd c : {Cmd::Send, Cmd::Replace, Cmd::LeaveCancel, Cmd::SystemConnect, Cmd::Refresh, Cmd::Reconnect,
                Cmd::LongPress, Cmd::Forget})
    TEST_ASSERT_EQUAL(int(Act::Proceed), int(p.on(c)));  // unpaused: everything as before
}

static void test_disconnect_drops_and_stops_scanning() {
  UserPause p;
  TEST_ASSERT_EQUAL(int(Act::DropLink), int(p.on(Cmd::Disconnect)));
  TEST_ASSERT_TRUE(p.paused());
  TEST_ASSERT_FALSE(p.mayScan(true));  // no scan, no auto-reconnect / backoff
  TEST_ASSERT_EQUAL(int(Act::AlreadyPaused), int(p.on(Cmd::Disconnect)));
  // a "reboot": a fresh flag
  UserPause after;
  TEST_ASSERT_TRUE(after.mayScan(true));
}

static void test_disconnect_refused_while_our_send_stages() {
  UserPause p;
  TEST_ASSERT_EQUAL(int(Act::RefusedStaging), int(p.on(Cmd::Disconnect, /*staging=*/true)));
  TEST_ASSERT_FALSE(p.paused());
}

static void test_send_and_replace_refused_while_paused() {
  UserPause p;
  p.on(Cmd::Disconnect);
  TEST_ASSERT_EQUAL(int(Act::ReconnectFirst), int(p.on(Cmd::Send)));
  TEST_ASSERT_EQUAL(int(Act::ReconnectFirst), int(p.on(Cmd::Replace)));
  TEST_ASSERT_TRUE(p.paused());  // a refused SEND never resumes on its own
  TEST_ASSERT_FALSE(p.mayScan(true));
  TEST_ASSERT_EQUAL(int(Act::Ignore), int(p.on(Cmd::LeaveCancel)));  // nothing to cancel, no scan
  TEST_ASSERT_FALSE(p.mayScan(true));
}

static void test_user_actions_resume() {
  for (Cmd c : {Cmd::Reconnect, Cmd::Refresh, Cmd::LongPress, Cmd::Forget}) {
    UserPause p;
    p.on(Cmd::Disconnect);
    TEST_ASSERT_EQUAL(int(Act::Resume), int(p.on(c)));
    TEST_ASSERT_FALSE(p.paused());
    TEST_ASSERT_TRUE(p.mayScan(true));
    TEST_ASSERT_EQUAL(int(Act::Proceed), int(p.on(Cmd::Send)));
  }
}

// OTA window / Wi-Fi setup: they drop the link on their own (radio::portalUp) and send a system
// Connect when they close. That never clears the user's pause, and never sets it.
static void test_ota_and_portal_compose() {
  UserPause paused;
  paused.on(Cmd::Disconnect);
  TEST_ASSERT_EQUAL(int(Act::StayPaused), int(paused.on(Cmd::SystemConnect)));  // OTA closed
  TEST_ASSERT_TRUE(paused.paused());
  TEST_ASSERT_FALSE(paused.mayScan(true));
  UserPause running;  // not paused: the OTA close reconnects as today, and is not a pause
  TEST_ASSERT_EQUAL(int(Act::Proceed), int(running.on(Cmd::SystemConnect)));
  TEST_ASSERT_FALSE(running.paused());
  TEST_ASSERT_TRUE(running.mayScan(true));
}

// The drop itself: our armed recipe stays on the machine - no 40519, no 8022, no frame at all.
static void test_armed_drop_sends_nothing() {
  Harness h;
  h.connectIdle();
  LoadFail why;
  TEST_ASSERT_TRUE(h.fsm.requestLoad(sendable(), h.now, why));
  h.state(0x01); h.advance(550); h.state(0x01); h.advance(2000); h.info(); h.advance(50);
  h.ack(CMD_BYPASS_DOSE); h.advance(400);
  h.ack(CMD_SET_CUP); h.advance(400);
  h.ack(CMD_POURS_GRIND);
  h.state(0x1D);
  h.state(0x1F);
  h.advance(100);
  TEST_ASSERT_EQUAL(int(LoadState::Armed), int(h.fsm.loadState()));
  UserPause p;
  TEST_ASSERT_EQUAL(int(Act::DropLink), int(p.on(Cmd::Disconnect, /*staging=*/false)));
  const size_t before = h.t.sent.size();
  h.fsm.onLinkDown(h.now);  // what the BLE disconnect does
  h.advance(5000);
  TEST_ASSERT_EQUAL(before, h.t.sent.size());
  TEST_ASSERT_EQUAL(0u, h.countCode(CMD_CANCEL));
  TEST_ASSERT_FALSE(h.anyForbiddenSent());
  // a leave-cancel afterwards is ignored by the pause (no link): nothing to send either
  TEST_ASSERT_EQUAL(int(Act::Ignore), int(p.on(Cmd::LeaveCancel)));
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_boot_is_unpaused_and_connects);
  RUN_TEST(test_disconnect_drops_and_stops_scanning);
  RUN_TEST(test_disconnect_refused_while_our_send_stages);
  RUN_TEST(test_send_and_replace_refused_while_paused);
  RUN_TEST(test_user_actions_resume);
  RUN_TEST(test_ota_and_portal_compose);
  RUN_TEST(test_armed_drop_sends_nothing);
  return UNITY_END();
}
