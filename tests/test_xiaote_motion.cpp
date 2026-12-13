#include "xiaote_can/send.h"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <vector>

using namespace xiaote_can;
using Groups = std::vector<Group>;

// Synthetic CAN input, refreshed on each 20 ms worker step.
static View sample(uint64_t now, int speed, int kw, int gear = 4) {
  Store store;
  auto receive = [&](int id, std::initializer_list<uint8_t> bytes) {
    assert(decode(store, 0, id, bytes.begin(), bytes.size(), false, false, now));
  };
  const unsigned raw = (speed * 100 + 4000 + 4) / 8;
  const unsigned power = unsigned(kw * 2) & 0x7ff;
  receive(0x257, {0, uint8_t(raw << 4), uint8_t(raw >> 4), 0, 0, 0, 0, 0});
  receive(0x118, {0, 0, uint8_t(gear << 5), 0, 0, 0, 0, 0});
  receive(0x266, {uint8_t(power), uint8_t(power >> 8), 0, 0, 0, 0, 0, 0});
  receive(0x33a, {0xe8, 0, 0, 0, 0, 0, 72, 90});
  receive(0x3b6, {0x60, 0x17, 0x63, 0x01});
  receive(0x321, {0, 0, 0, 0, 0, 126, 0, 0});
  return select(store, now);
}

static void replay(bool trace) {
  Scheduler s;
  const uint64_t start = (uint64_t(1) << 32) - 35;
  int dynamic = 0, steady = 0, firstRegen = 0;
  for (int i = 0; i <= 170; ++i) {
    const int ms = i * 20;
    const auto now = start + ms;
    const int speed = 42 + (i <= 60 ? i / 5 : i <= 120 ? (120 - i) / 5 : 0);
    const int kw = i <= 60 ? i : i <= 120 ? i - 121 : -1;
    const View v = sample(now, speed, kw);
    Groups sent;
    auto write = [&](Group g, const uint8_t *d, size_t n) {
      assert(n == size_t(d[5]) + 7 && d[n - 1] == xiaote_display::checksum(d, n - 1));
      sent.push_back(g);
      if (g == SpeedPacket) {
        assert(n == 21 && d[2] == 0xa1);
        const int kmh = (d[6] << 8) | d[7];
        const int bar = int16_t((d[8] << 8) | d[9]);
        assert(kmh == speed && bar == kw);
        if (ms > 0 && ms <= 2400) ++dynamic;
        if (ms > 2400) ++steady;
        if (bar < 0 && !firstRegen) firstRegen = ms;
        if (trace && ms) std::printf("%d 0xa1 %d %d\n", ms, kmh, bar);
      } else if (trace && ms) {
        std::printf("%d 0x%02x\n", ms, unsigned(d[2]));
      }
      return true;
    };
    if (ms % 200 == 0) assert(sendTick(v, now, s, write));
    else assert(sendMotionUpdate(v, now, s, write));
    Groups expected;
    if (ms % 1000 == 0) expected.push_back(BatteryPacket);
    if (ms % (ms <= 2400 ? 60 : 200) == 0) expected.push_back(SpeedPacket);
    if (ms % 1000 == 0) expected.push_back(StatusPacket);
    assert(sent == expected);
  }
  assert(dynamic == 40 && steady == 5 && firstRegen == 1260);
}

static void edges() {
  Scheduler s;
  Groups sent;
  int bar = 0;
  auto write = [&](Group g, const uint8_t *d, size_t) {
    sent.push_back(g);
    if (g == SpeedPacket) bar = int16_t((d[8] << 8) | d[9]);
    return true;
  };
  auto extra = [&](uint64_t now, const View &v) {
    sent.clear();
    assert(sendMotionUpdate(v, now, s, write));
    return sent;
  };
  const Groups motion{SpeedPacket}, full{BatteryPacket, SpeedPacket, StatusPacket};
  assert(extra(900, sample(900, 42, 0)).empty());
  assert(sendTick(sample(1000, 42, 0), 1000, s, write) && sent == full);
  assert(extra(1059, sample(1059, 43, 0)).empty());
  assert(extra(1060, sample(1060, 43, 0)) == motion);
  const auto reject = [](Group, const uint8_t *, size_t) { return false; };
  assert(!sendMotionUpdate(sample(1120, 43, 370), 1120, s, reject));
  assert(s.motionAt == 1060);
  assert(extra(1140, sample(1140, 43, 370)) == motion && bar == 300);
  sent.clear();
  assert(sendTick(sample(1200, 43, 420), 1200, s, write) && sent.empty());
  auto v = sample(1220, 43, 420);
  v.fields[RearPower].sample.valid = false;
  assert(extra(1220, v) == motion && bar == 0);
  v = sample(1280, 44, -30);
  v.fields[Speed].sample.valid = false;
  assert(extra(1280, v).empty());
  assert(extra(1300, sample(1300, 10, 12, 2)).empty());
  assert(sendTick(sample(1400, 10, 12, 2), 1400, s, write) && sent == full);
  assert(extra(1460, sample(1460, 10, -15, 2)) == motion && bar == -15);
  for (int gear : {1, 3}) {
    const int t = gear == 1 ? 1600 : 1800;
    sent.clear();
    assert(sendTick(sample(t, 0, 0, gear), t, s, write) && sent == full);
    assert(extra(t + 60, sample(t + 60, 2, 10, gear)).empty());
  }
}

int main(int argc, char **argv) {
  const bool trace = argc == 2 && std::strcmp(argv[1], "--trace") == 0;
  replay(trace);
  edges();
  if (!trace) std::puts("Motion replay passed: 40 dynamic, 5 steady, first regen at 1260 ms");
}
