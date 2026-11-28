#pragma once

#include "events.h"
#include "ota_gate.h"

namespace upd {

inline otagate::Refuse gate(const MachineSnapshot& m, bool wifi, bool busy, bool setup, bool window,
                             bool updateOwnsRadio = false) {
  return otagate::checkUpdate({
      {wifi, m.brew.active || m.brew.paused,
       m.preparingSend || m.overriding || (m.load != xb::LoadState::None && m.load != xb::LoadState::Armed),
       m.load == xb::LoadState::Armed, busy, setup},
      window, m.stateKnown, m.state, !updateOwnsRadio &&
          (m.link == LinkUi::Ready || m.link == LinkUi::NoStatus || m.link == LinkUi::Connecting ||
           m.link == LinkUi::Unsupported)});
}

}  // namespace upd
