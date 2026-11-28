// xb_userpause.h — XS-11: the user's "disconnect machine" pause, so the official phone app can take
// the single BLE link. Pure policy (the Machine task applies it). RAM only: a reboot / power cycle
// starts unpaused and reconnects as before.
//
// Rules:
//  - Disconnect drops the link (never a cancel or any other frame: an armed recipe stays on the
//    machine for the phone or the machine's button) and stops scanning / auto-reconnect. Refused
//    while our own SEND is staging (finish or leave first).
//  - Only the user resumes: the Settings RECONNECT button, the Home pull-down and the Home
//    long-press, and FORGET / RE-PAIR (it asks for a machine) clear the pause.
//  - A system reconnect (Wi-Fi setup / web setup / OTA window closed) never clears it; while not
//    paused it reconnects as before. The OTA / portal radio drop is separate and never sets it.
//  - SEND / REPLACE while paused: refused with "Reconnect first" — no auto-reconnect, no pre-send
//    recovery. Leave-cancel while paused: nothing to cancel, no scan.
#pragma once
#include <stdint.h>

namespace xb {

class UserPause {
 public:
  enum class Cmd : uint8_t {
    Disconnect,      // Settings: DISCONNECT MACHINE
    Reconnect,       // Settings: RECONNECT, Detail's RECONNECT pill
    Refresh,         // Home pull-down
    LongPress,       // Home long-press on the machine glyph
    Forget,          // Settings: FORGET / RE-PAIR
    SystemConnect,   // portal / web setup / OTA window closed
    Send,            // SEND / NO GRIND
    Replace,         // REPLACE (XS-6)
    LeaveCancel,     // back from detail / progress (XS-6 follow-up 2)
  };
  enum class Act : uint8_t {
    Proceed,         // not paused: the command runs exactly as before
    DropLink,        // paused now: disconnect, stop scanning, send nothing
    AlreadyPaused,   // a second Disconnect: nothing to do
    RefusedStaging,  // our SEND is staging: not paused
    Resume,          // pause cleared: scan + connect now through the normal path
    StayPaused,      // a system reconnect while paused: ignored
    ReconnectFirst,  // SEND / REPLACE while paused: refused, nothing sent, no recovery
    Ignore,          // leave-cancel while paused: nothing to cancel, no scan
  };

  Act on(Cmd c, bool staging = false) {
    switch (c) {
      case Cmd::Disconnect:
        if (paused_) return Act::AlreadyPaused;
        if (staging) return Act::RefusedStaging;
        paused_ = true;
        return Act::DropLink;
      case Cmd::Reconnect:
      case Cmd::Refresh:
      case Cmd::LongPress:
      case Cmd::Forget:
        if (!paused_) return Act::Proceed;
        paused_ = false;
        return Act::Resume;
      case Cmd::SystemConnect: return paused_ ? Act::StayPaused : Act::Proceed;
      case Cmd::Send:
      case Cmd::Replace: return paused_ ? Act::ReconnectFirst : Act::Proceed;
      case Cmd::LeaveCancel: return paused_ ? Act::Ignore : Act::Proceed;
    }
    return Act::Proceed;
  }
  bool paused() const { return paused_; }
  // The scan / connect / backoff path may run (want: the task's own "connect wanted" flag).
  bool mayScan(bool want) const { return want && !paused_; }

 private:
  bool paused_ = false;  // RAM only (a reboot clears it)
};

}  // namespace xb
