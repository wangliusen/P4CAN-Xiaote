#pragma once
#include "packets.h"

namespace xiaote_can {

constexpr unsigned selfTestDurationMs(bool speedTest) {
  return speedTest ? 12000u : 6000u;
}

// Build only BLE display packets. At the end of either test, emit a neutral
// Park frame. The caller can also request that frame for early cancellation.
inline Packets selfTestPackets(bool speedTest, unsigned elapsed, uint8_t brightness) {
  Packets p;
  if (elapsed >= selfTestDurationMs(speedTest)) {
    p.status[6] = 1; // Park/clock screen; remove every simulated indicator.
  } else {
    storeBE(p.battery + 6, 4, 88888);
    storeBE(p.battery + 10, 2, 888);
    p.battery[13] = 88;
    p.status[6] = 4;
    if (speedTest) {
      // An unobstructed background with two seconds below the threshold at each end.
      p.speed[7] = elapsed < 2000 || elapsed >= 10000 ? 45 : 85;
      p.status[14] = 60;
    } else {
      const unsigned speed = (elapsed <= 3000 ? elapsed : 6000 - elapsed) / 25;
      p.speed[7] = speed;
      encodePower(p, elapsed < 3000 ? int(speed) * 2 : -int(speed));
      p.status[7] |= 15;
      p.status[8] |= 0xe3;
      p.status[9] |= 1;
      p.status[10] |= 0x20;
      p.status[11] |= 3 | (elapsed < 3000 ? 4 : 0);
      p.status[13] |= 1;
    }
    p.status[15] = 25;
  }
  xiaote_display::seal(p.battery);
  xiaote_display::seal(p.speed);
  p.status[16] = brightness;
  xiaote_display::seal(p.status);
  return p;
}

}  // namespace xiaote_can
