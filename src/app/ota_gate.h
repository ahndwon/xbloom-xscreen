// ota_gate.h — when the wireless-update window may open (XS-10). Pure: the UI checks it before
// offering the window, the Net task re-checks the radio / portal parts when it opens.
#pragma once
#include <stdint.h>

namespace otagate {

enum class Refuse : uint8_t { None, NoWifi, Brewing, Sending, Armed, MachineBusy, SetupOpen };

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
constexpr const char* text(Refuse r) {
  return r == Refuse::NoWifi        ? "Set up Wi-Fi first"
         : r == Refuse::Brewing     ? "Not while brewing"
         : r == Refuse::Sending     ? "Not while a recipe is being sent"
         : r == Refuse::Armed       ? "A sent recipe is waiting on the machine"
         : r == Refuse::MachineBusy ? "Machine busy"
         : r == Refuse::SetupOpen   ? "Close Wi-Fi / web setup first"
                                    : nullptr;
}

}  // namespace otagate
