// Scripted harness for MachineFsm: fake transport records every written frame.
#pragma once
#include <cstring>
#include <vector>

#include "forbidden_codes.h"
#include "recipe_util.h"
#include "test_util.h"
#include "xb_codes.h"
#include "xb_machine_fsm.h"

struct RecTransport : xb::Transport {
  std::vector<std::vector<uint8_t>> sent;
  bool up = true;
  bool send(const uint8_t* d, size_t n, bool) override {
    if (!up) return false;
    sent.emplace_back(d, d + n);
    return true;
  }
  std::vector<uint16_t> codes() const {
    std::vector<uint16_t> c;
    for (auto& s : sent) c.push_back(uint16_t(s[3] | (s[4] << 8)));
    return c;
  }
};

struct Harness {
  RecTransport t;
  xb::TxGate gate{t};
  xb::MachineFsm fsm{gate};
  uint32_t now = 1000;

  void feed(const std::vector<uint8_t>& v) {
    ++now;  // each simulated notification arrives after any write at the previous tick
    size_t off = 0;
    xb::RxFrame f;
    while (xb::nextRxFrame(v.data(), v.size(), off, f) == xb::RxResult::Ok) fsm.onFrame(f, now);
  }
  void feedGen(const std::vector<uint8_t>& v, uint32_t gen, uint32_t at) {
    size_t off = 0;
    xb::RxFrame f;
    while (xb::nextRxFrame(v.data(), v.size(), off, f) == xb::RxResult::Ok) fsm.onFrame(f, at, gen);
  }
  void stateGen(uint8_t s, uint32_t gen) { feedGen(rxFrame(xb::EVT_STATE, {s, 0, 0, 0}), gen, now); }
  void state(uint8_t s) { feed(rxFrame(xb::EVT_STATE, {s, 0, 0, 0})); }
  void ack(uint16_t code) { feed(rxFrame(code, {})); }
  void evt(uint16_t code, uint8_t arg = 0) { feed(rxFrame(code, {arg, 0, 0, 0})); }
  void water(float g) { feed(rxFrame(xb::EVT_WATER, f32le(g * 1000.0f))); }
  void info(bool waterOk = true) {
    std::vector<uint8_t> b(59, 0);
    std::memcpy(b.data(), "J15SN00000000", 13);
    std::memcpy(b.data() + 19, "V12.0D.500", 10);
    b[33] = waterOk ? 1 : 0;
    std::memcpy(b.data() + 51, "91327856", 8);
    feed(rxFrame(xb::EVT_INFO, b));
  }
  void advance(uint32_t ms, uint32_t step = 50) {
    for (uint32_t t0 = 0; t0 < ms; t0 += step) {
      now += step;
      fsm.tick(now);
    }
  }
  // Link up + session start into an idle machine.
  void connectIdle(uint8_t idle = 0x01) {
    fsm.onLinkUp(247, now);
    advance(100);
    state(idle);
    advance(500);
    info();
    advance(100);
  }
  bool popUntil(xb::FsmEvt type, xb::FsmEvent* out = nullptr) {
    xb::FsmEvent e;
    while (fsm.popEvent(e))
      if (e.type == type) { if (out) *out = e; return true; }
    return false;
  }
  size_t countCode(uint16_t c) const {
    size_t n = 0;
    for (auto x : t.codes()) n += x == c;
    return n;
  }
  bool anyForbiddenSent() const {
    for (auto x : t.codes())
      for (auto f : xb::forbidden::ALL)
        if (x == f) return true;
    return false;
  }
};

inline xb::Recipe sendable() {
  xb::Recipe r;
  buildRecipe(baseInput(), r);
  return r;
}
