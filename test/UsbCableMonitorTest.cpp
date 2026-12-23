#include <cassert>
#include "UsbCableMonitor.h"

int main() {
  UsbCableMonitor cable;
  unsigned long now = 0;
  auto sample = [&](bool known, bool powered) {
    now += 250;
    return cable.observe(now, known, powered);
  };
  for (int i = 0; i < 8; ++i) assert(!sample(true, false));  // never attached
  for (int i = 0; i < 20; ++i) assert(!sample(true, true));  // suspended with power
  for (int i = 0; i < 4; ++i) assert(!sample(true, false));
  assert(!sample(false, false));  // failed I2C read
  for (int i = 0; i < 4; ++i) assert(!sample(true, false));
  assert(!sample(true, true));  // reconnected
  assert(!sample(true, false));
  now += 2000;
  for (int i = 0; i < 4; ++i) {
    assert(!sample(true, false));
    assert(!cable.observe(now + 10, true, false));
  }
  assert(sample(true, false));
}
