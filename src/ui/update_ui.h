#pragma once

#include <cstdio>

#include "app/update_gate.h"
#include "app/update_ticket.h"
#include "net/ota.h"
#include "ui.h"

namespace ui {

inline bool postUpdate(NetCmdType command, uint32_t id) {
  char arg[12];
  snprintf(arg, sizeof arg, "%lu", static_cast<unsigned long>(id));
  if (postNet(command, arg)) return true;
  toast("Try again");
  return false;
}

inline bool startUpdateCheck() {
  if (upd::ticket.committing()) return false;
  const auto otaState = ota::St(g.n.otaState);
  const bool otaOpen = otaState != ota::St::Off && otaState != ota::St::Failed;
  const auto why = upd::gate(g.m, g.n.haveWifiCreds, false, g.n.webSetup || g.n.wifi == WifiUi::Portal, otaOpen);
  if (why != otagate::Refuse::None) {
    toast(otagate::text(why));
    return false;
  }
  const auto id = upd::ticket.start();
  if (postUpdate(NetCmdType::UpdateCheck, id)) return true;
  upd::ticket.cancel(id);
  return false;
}

}  // namespace ui
