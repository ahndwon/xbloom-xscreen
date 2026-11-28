#pragma once

#include <cstdint>

struct NetSnapshot;

namespace upd {

// Net task only. The UI cancels through update_ticket.h.
bool open();
void check(uint32_t id, void (*publish)());
void confirm(uint32_t id);
void loop();
void fill(NetSnapshot& snapshot);

}  // namespace upd
