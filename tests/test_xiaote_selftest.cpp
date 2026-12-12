#include "xiaote_can/selftest.h"
#include <cassert>
#include <cstdio>

using namespace xiaote_can;

template <size_t N>
static void verify(const uint8_t (&frame)[N]) {
  assert(frame[5] + 7u == N);
  assert(frame[N - 1] == xiaote_display::checksum(frame, N - 1));
}

static void checkTest(bool speedTest) {
  const unsigned end = speedTest ? 12000 : 6000;
  assert(selfTestDurationMs(speedTest) == end);
  const Packets defaults;
  for (unsigned ms = 0; ms <= end; ++ms) {
    const auto p = selfTestPackets(speedTest, ms, 65);
    verify(p.battery);
    verify(p.speed);
    verify(p.status);
    assert(p.status[16] == 65);
    assert(!memcmp(p.clock, defaults.clock, sizeof(p.clock)));
    assert(p.status[6] == (ms == end ? 1 : 4));
    const int power = int16_t((unsigned(p.speed[8]) << 8) | p.speed[9]);
    const unsigned speed = (unsigned(p.speed[6]) << 8) | p.speed[7];
    if (ms == end || speedTest) {
      // No door, hands-on or lamp overlays during the overspeed test or on exit.
      assert(!memcmp(p.status + 7, defaults.status + 7, 7));
      assert(power == 0);
    }
    if (ms == end) {
      assert(speed == 0 && p.status[14] == 0);
      assert(!memcmp(p.battery + 6, defaults.battery + 6, 8));
    } else if (speedTest) {
      assert(p.status[14] == 60);
      assert(speed == (ms >= 2000 && ms < 10000 ? 85u : 45u));
    } else {
      assert(p.status[14] == 0 && (p.status[7] & 15) == 15);
      assert(speed == (ms <= 3000 ? ms : end - ms) * 120 / 3000);
      assert(power == (ms < 3000 ? int(speed) * 2 : -int(speed)));
    }
  }
}

int main() {
  checkTest(false);
  checkTest(true);
  std::puts("Both display tests passed: timing, overlays, power, limits, checksums and cleanup");
}
