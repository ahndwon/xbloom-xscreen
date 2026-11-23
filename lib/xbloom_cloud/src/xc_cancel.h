#pragma once

#include <atomic>

namespace xc {

// Cancellation and the final cache rename compete for the same transition. Once commit has
// claimed it, the Net task finishes publishing the same version to disk and memory.
class Cancellation {
 public:
  void begin() { state_.store(State::Running); }
  void end() { state_.store(State::Idle); }
  void request() { transition(State::Cancelled); }
  bool requested() const { return state_.load() == State::Cancelled; }
  bool claimCommit() { return transition(State::Committing); }

 private:
  enum class State { Idle, Running, Cancelled, Committing };

  bool transition(State next) {
    auto expected = State::Running;
    return state_.compare_exchange_strong(expected, next);
  }

  std::atomic<State> state_{State::Idle};
};

}  // namespace xc
