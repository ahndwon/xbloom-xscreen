// ota_gate.h — when the wireless-update window may open (XS-10). Pure: the UI checks it before
// offering the window, the Net task re-checks the radio / portal parts when it opens.
#pragma once
#include <stdint.h>

#include "xb_codes.h"

namespace otagate {

enum class Refuse : uint8_t { None, NoWifi, Brewing, Sending, Armed, MachineBusy, SetupOpen, WindowOpen, LinkUnknown };

struct In {
  bool haveWifiCreds = false;
  bool brewActive = false;        // a brew / grind / pause on the machine (tracker)
  bool loadInProgress = false;    // our SEND is staging (any load state but None)
  bool armedByUs = false;         // our recipe sits armed on the machine
  bool machineOwnsRadio = false;  // the machine task holds the radio (staged / brewing / active)
  bool setupOpen = false;         // Wi-Fi setup portal or web setup is up
};

constexpr Refuse check(const In& i) {
  return !i.haveWifiCreds    ? Refuse::NoWifi
         : i.brewActive      ? Refuse::Brewing
         : i.loadInProgress  ? Refuse::Sending
         : i.armedByUs       ? Refuse::Armed
         : i.machineOwnsRadio ? Refuse::MachineBusy
         : i.setupOpen       ? Refuse::SetupOpen
                             : Refuse::None;
}

// English UI text (translated through the i18n table); nullptr for None.
// Unknown raw states include states the protocol does not identify, such as machine OTA.
constexpr bool safeMachineState(uint8_t s) {
  switch (s) {
    case xb::ST_IDLE_PRO: case xb::ST_IDLE_EASY: case xb::ST_STANDBY:
    case xb::ST_NO_WATER: case xb::ST_NO_BEANS: case xb::ST_READY_DONE: case xb::ST_SLOTS_SAVED:
      return true;
    default: return false;
  }
}

struct UpdateIn {
  In common;
  bool windowOpen = false;
  bool stateKnown = false;
  uint8_t state = 0;
  bool linkNeedsState = false;
};

constexpr Refuse checkUpdate(UpdateIn i) {
  i.common.armedByUs |= i.stateKnown && i.state == xb::ST_ARMED;
  i.common.machineOwnsRadio |= i.stateKnown && !safeMachineState(i.state) && i.state != xb::ST_ARMED;
  const auto why = check(i.common);
  if (why != Refuse::None) return why;
  if (i.windowOpen) return Refuse::WindowOpen;
  return i.linkNeedsState && !i.stateKnown ? Refuse::LinkUnknown : Refuse::None;
}

constexpr const char* text(Refuse r) {
  return r == Refuse::NoWifi        ? "Set up Wi-Fi first"
         : r == Refuse::Brewing     ? "Not while brewing"
         : r == Refuse::Sending     ? "Not while a recipe is being sent"
         : r == Refuse::Armed       ? "A sent recipe is waiting on the machine"
         : r == Refuse::MachineBusy ? "Machine busy"
         : r == Refuse::SetupOpen   ? "Close Wi-Fi / web setup first"
         : r == Refuse::WindowOpen  ? "Wireless update open"
         : r == Refuse::LinkUnknown ? "Waiting for machine status"
                                    : nullptr;
}

}  // namespace otagate
