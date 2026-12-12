#include "../src/charge_limit.h"
#include <cassert>

using Input = ChargeLimit::Input;
using Action = ChargeLimit::Action;

static Action sample(ChargeLimit& policy, uint32_t now, int mv, int enabled,
                     Input input = Input::Cable) {
  return policy.update(now, input, mv, mv, enabled);
}

int main() {
  ChargeLimit limit;
  // The state changes only with steady cable power and valid battery readings.
  for (uint32_t ms = 0; ms < 10000; ms += 1000)
    assert(sample(limit, ms, 3940, 1) == Action::None);
  assert(sample(limit, 10000, 3940, 1) == Action::Pause);
  assert(sample(limit, 11000, 3945, 1) == Action::Pause); // unchanged readback retries
  assert(limit.update(12000, Input::Cable, 3930, 3950, 1) == Action::None);

  // Hysteresis survives reboot because the PM1 bit is the state in the band.
  ChargeLimit bootPaused;
  assert(bootPaused.update(0, Input::Cable, 3900, -1, 0) == Action::None);
  for (uint32_t ms = 1000; ms <= 40000; ms += 1000)
    assert(sample(bootPaused, ms, 3860, 0) == Action::None);
  for (uint32_t ms = 41000; ms < 71000; ms += 1000)
    assert(sample(bootPaused, ms, 3859, 0) == Action::None);
  assert(sample(bootPaused, 71000, 3859, 0) == Action::Enable);
  assert(sample(bootPaused, 72000, 3900, 1) == Action::None);

  // One bad source read, invalid voltage or a sampling gap restarts timing.
  ChargeLimit broken;
  assert(sample(broken, 0, 4000, 1) == Action::None);
  assert(sample(broken, 10000, 4000, 1) == Action::None);
  for (uint32_t ms = 11000; ms < 19000; ms += 1000)
    assert(sample(broken, ms, 4000, 1) == Action::None);
  assert(sample(broken, 19000, 4000, 1, Input::Unknown) == Action::None);
  assert(sample(broken, 20000, 4000, 1) == Action::None);
  assert(sample(broken, 21000, -1, 1) == Action::None);
  assert(sample(broken, 22000, 4000, -1) == Action::None);
  for (uint32_t ms = 23000; ms < 33000; ms += 1000)
    assert(sample(broken, ms, 4000, 1) == Action::None);
  assert(sample(broken, 33000, 4000, 1) == Action::Pause);

  // Missing data may keep a hold briefly, but cannot strand a paused charger.
  assert(sample(broken, 34000, 3900, 0) == Action::None);
  assert(sample(broken, 38000, -1, 0) == Action::None);
  assert(sample(broken, 39000, -1, 0) == Action::Enable);
  assert(sample(broken, 40000, 3900, 0, Input::Battery) == Action::Enable);

  // Full charge lasts only through this cable session.
  ChargeLimit session;
  assert(!session.requestFull(Input::Unknown));
  assert(session.requestFull(Input::Cable));
  assert(sample(session, 0, 4000, 0) == Action::Enable);
  assert(sample(session, 1000, 4000, 1, Input::Unknown) == Action::None);
  assert(session.full());
  assert(sample(session, 2000, 4000, 1, Input::Battery) == Action::None);
  assert(!session.full());
  assert(session.requestFull(Input::Cable));
  assert(sample(session, 3000, 4000, 1) == Action::None);
  assert(sample(session, 8000, 4000, 1, Input::Unknown) == Action::None);
  assert(!session.full());
  assert(session.requestFull(Input::Cable));
  session.cancelFull();
  assert(!session.full());

  ChargeLimit wrapped;
  const uint32_t start = UINT32_MAX - 4999;
  for (uint32_t elapsed = 0; elapsed < 10000; elapsed += 1000)
    assert(sample(wrapped, start + elapsed, 3940, 1) == Action::None);
  assert(sample(wrapped, start + 10000, 3940, 1) == Action::Pause);
}
