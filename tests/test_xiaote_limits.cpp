#include "xiaote_can/send.h"
#include <array>
#include <cassert>
#include <cstdio>

using namespace xiaote_can;
using Frame = std::array<uint8_t, 8>;

static void put(Store &s, unsigned id, Frame data, uint64_t t = 1000, unsigned bus = 0) {
  assert(decode(s, bus, id, data.data(), data.size(), false, false, t));
}

static void check(const View &v, unsigned source, unsigned limit) {
  Packets p;
  encodeStatus(v, p);
  assert(v.limits.source == source && p.status[14] == limit);
  assert(v.fields[SpeedLimit].sample.valid == (limit > 0));
}

// Keep normal driving data fresh throughout. With no 3D9, send 60 from
// fusion, fall back to the map's 80, then clear the alert on map expiry.
static void checkLimitUpdates() {
  Store s{};
  Scheduler scheduler{};
  put(s, 0x238, {128, 49, 0, 16});
  put(s, 0x399, {0, 12});
  put(s, 0x33a, {0xe8, 0, 0, 0, 0, 0, 72, 90});
  put(s, 0x321, {0, 0, 0, 0, 0, 126});
  const uint8_t odo[4] = {0x60, 0x17, 0x63, 1};
  assert(decode(s, 0, 0x3b6, odo, 4, false, false, 1000));
  for (unsigned now = 1000; now <= 3200; now += 200) {
    put(s, 0x257, {0, 0xb0, 0x61}, now);
    put(s, 0x118, {0, 0, 0x80}, now);
    const auto v = select(s, now);
    assert(v.ready() && v.fields[Speed].sample.value == 85);
    assert(v.limits.inputs[0] == -1);
    assert(v.limits.inputs[1] == (now <= 3000 ? 80 : -2));
    assert(v.limits.inputs[2] == (now <= 1750 ? 60 : -2));
    bool sent = false;
    assert(sendTick(v, now, scheduler, [&](Group g, const uint8_t *data, size_t n) {
      if (g == StatusPacket) {
        sent = true;
        assert(n == 25 && data[14] == (now <= 1750 ? 60 : now <= 3000 ? 80 : 0));
        assert(data[24] == xiaote_display::checksum(data, 24));
      }
      return true;
    }));
    if (now == 1000 || now == 1800 || now == 3200) assert(sent);
  }
}

static void checkCodes() {
  constexpr unsigned codes[] = {
    0, 5, 7, 10, 15, 20, 25, 30, 35, 40, 45, 50, 55, 60, 65, 70,
    75, 80, 85, 90, 95, 100, 105, 110, 115, 120, 130, 140, 150, 160, 0, 0
  };
  for (unsigned kph = 0; kph < 2; ++kph) {
    for (unsigned i = 0; i < 32; ++i) {
      Store one{};
      put(one, 0x238, {uint8_t(kph ? 128 : 0), uint8_t(32 + i), 0, 16});
      const unsigned expected = kph ? codes[i] : unsigned(codes[i] * 1.609344 + 0.5);
      const unsigned limit = expected > 255 ? 0 : expected;
      check(select(one, 1000), limit ? 2 : 0, limit);
      put(one, 0x399, {0, uint8_t(i | 0xc0)});
      const unsigned fused = kph ? 5 * i : unsigned(5 * i * 1.609344 + 0.5);
      if (limit && i && i < 31) check(select(one, 1000), 3, fused);
      else check(select(one, 1000), limit ? 2 : 0, limit);
    }
  }
  for (unsigned type = 0; type < 8; ++type) {
    for (unsigned dep = 0; dep < 8; ++dep) {
      Store one{};
      put(one, 0x238, {uint8_t(128 + dep), uint8_t(type * 32 + 13), 0, 16});
      const bool ok = type == 1 && !dep;
      check(select(one, 1000), ok ? 2 : 0, ok ? 60 : 0);
    }
  }
}

static void checkSources() {
  Store s{};
  const Frame map{128, 45, 0, 16}, fused{0, 12}, gps{0, 0, 0, 0, 0, 64, 20, 0};
  put(s, 0x238, {128, 45, 0, 0});  // No road match.
  check(select(s, 1000), 0, 0);
  put(s, 0x399, fused);
  check(select(s, 1000), 0, 0);
  assert(select(s, 1000).limits.inputs[2] == -3);
  put(s, 0x238, map, 1000, 1);
  check(select(s, 1000), 2, 60);  // Another bus cannot supply the fused unit.
  check(select(s, 1000, 1), 0, 0);
  put(s, 0x3d9, gps);
  check(select(s, 1000), 3, 60);
  check(select(s, 1750), 3, 60);
  check(select(s, 1751), 1, 100);
  assert(select(s, 1751).limits.inputs[2] == -2);
  check(select(s, 4000), 1, 100);
  check(select(s, 4001), 0, 0);
  check(select(s, 1000, 0, 1001), 0, 0);
  check(select(s, 999), 0, 0);

  put(s, 0x238, {0, 46, 0, 16});  // Conflicting units.
  check(select(s, 1000), 1, 100);
  assert(select(s, 1000).limits.inputs[2] == -3);
  put(s, 0x3d9, {0, 0, 0, 0, 0, 0, 20, 0});
  check(select(s, 1000), 3, 97);  // 60 mph.
  put(s, 0x238, map);
  put(s, 0x3d9, {0, 0, 0, 0, 0, 64, 0x94, 10});
  check(select(s, 1000), 4, 50);
  put(s, 0x399, {0, 31});
  put(s, 0x3d9, {0, 0, 0, 0, 0, 64, 0x94, 31});
  check(select(s, 1000), 0, 0);  // Invalid active restriction blocks the regular map.
  put(s, 0x3d9, {0, 0, 0, 0, 0, 64, 0x34, 0});
  check(select(s, 1000), 2, 60);
  check(select(s, 3000), 2, 60);
  check(select(s, 3001), 0, 0);
  assert(!decode(s, 0, 0x238, map.data(), 7, false, false, 5555));
  assert(!decode(s, 0, 0x238, map.data(), 8, true, false, 5555));
  assert(!decode(s, 0, 0x238, map.data(), 8, false, true, 5555));
}

int main() {
  checkLimitUpdates();
  checkCodes();
  checkSources();
  std::puts("Limit codes, type, units, source precedence, stale, reconnect and bus checks passed");
}
