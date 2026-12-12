#pragma once
#include <stdint.h>

class ChargeLimit {
 public:
  enum class Input { Unknown, Battery, Cable };
  enum class Action { None, Enable, Pause };

  // The current voltage estimate reaches 80% at 3940 mV and 70% at 3860 mV.
  static constexpr int StopMv = 3940, ResumeMv = 3860;
  static constexpr uint32_t StopMs = 10000, ResumeMs = 30000;
  static constexpr uint32_t StaleMs = 5000, MaxSampleGapMs = 2000;

  bool requestFull(Input input) {
    if (input != Input::Cable) return false;
    full_ = true;
    return true;
  }
  void cancelFull() { full_ = false; }
  bool full() const { return full_; }

  Action update(uint32_t now, Input input, int rawMv, int medianMv, int enabled) {
    // The PM1 enable bit survives reboot. Give the gauge time to warm up before
    // taking over a paused charger, and rearm if valid data stays unavailable.
    const bool valid = input == Input::Cable && rawMv >= 0 && medianMv >= 0;
    if (!sampled_ || valid) lastValidAt_ = now;
    sampled_ = true;

    if (input == Input::Cable) lastCableAt_ = now;
    else if (input == Input::Battery || uint32_t(now - lastCableAt_) >= StaleMs) cancelFull();

    const bool restore = input == Input::Battery || full_ || uint32_t(now - lastValidAt_) >= StaleMs;
    if (restore || !valid || enabled < 0) {
      pending_ = Action::None;
      return restore && enabled == 0 ? Action::Enable : Action::None;
    }

    // Readback is the latch in the band. Retry a failed write only while its
    // threshold still holds.
    Action action = Action::None;
    if (enabled && rawMv >= StopMv && medianMv >= StopMv) action = Action::Pause;
    if (!enabled && rawMv < ResumeMv && medianMv < ResumeMv) action = Action::Enable;
    if (action != pending_ || uint32_t(now - lastSampleAt_) > MaxSampleGapMs) since_ = now;
    pending_ = action;
    lastSampleAt_ = now;
    const uint32_t duration = action == Action::Pause ? StopMs : ResumeMs;
    return uint32_t(now - since_) >= duration ? action : Action::None;
  }

 private:
  Action pending_ = Action::None;
  uint32_t lastValidAt_ = 0, lastCableAt_ = 0, lastSampleAt_ = 0, since_ = 0;
  bool sampled_ = false, full_ = false;
};
