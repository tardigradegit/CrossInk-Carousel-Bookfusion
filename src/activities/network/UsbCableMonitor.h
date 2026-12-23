#pragma once

// A mounted USB stack can outlive its cable. Only trust a measured transition
// from powered to unpowered, never charge current or a host suspend.
class UsbCableMonitor {
 public:
  bool due(unsigned long now) const { return !sampled || now - lastSample >= 250; }

  bool observe(unsigned long now, bool known, bool powered) {
    if (!due(now)) return false;
    if (now - lastSample > 1000) absent = 0;
    lastSample = now;
    sampled = true;
    if (!known || powered) {
      absent = 0;
      if (known && powered) armed = true;
      return false;
    }
    return armed && ++absent >= 5;
  }

 private:
  unsigned long lastSample = 0;
  bool sampled = false;
  bool armed = false;
  unsigned int absent = 0;
};
