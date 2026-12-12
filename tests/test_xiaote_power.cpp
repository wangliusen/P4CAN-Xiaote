#include "xiaote_can/send.h"
#include <cassert>
#include <cstdio>

using namespace xiaote_can;

static void motor(Store &s, unsigned id, int halfKw, uint64_t t, uint8_t bus = 0) {
  unsigned word = uint16_t(halfKw) & 0x7ff;
  // Nonzero neighboring signals must not leak into the signed 11-bit field.
  const uint8_t frame[8] = {uint8_t(word), uint8_t((word >> 8) | 0xf8)};
  assert(decode(s, bus, id, frame, 8, false, false, t));
}

static void drive(Store &s, uint64_t now, int gear = 4, bool stopped = false) {
  const uint8_t g[8] = {0, 0, uint8_t(gear << 5)};
  const uint8_t moving[8] = {0, 0x10, 0x40};
  const uint8_t zero[8] = {0, 0x40, 0x1f};
  assert(decode(s, 0, 0x118, g, 8, false, false, now));
  assert(decode(s, 0, 0x257, stopped ? zero : moving, 8, false, false, now));
}

static int arc(const View &v) {
  Scheduler s;
  s.metricSet = true;
  int value = -999;
  assert(sendTick(v, 10000, s, [&](Group g, uint8_t *p, size_t n) {
    if (g == SpeedPacket) {
      assert(n == 21 && p[2] == 0xa1 && p[n-1] == xiaote_display::checksum(p,n-1));
      value = int16_t(uint16_t(p[8]) << 8 | p[9]);
    }
    return true;
  }));
  assert(value != -999);
  return value;
}

int main() {
  constexpr uint64_t t = (uint64_t(1) << 32) - 35;
  Store s;
  drive(s,t);
  assert(arc(select(s,t)) == 0 && motorPowerKw(select(s,t)) == noMotorPower);
  for (int raw = -1024; raw < 1024; ++raw) {
    motor(s,0x266,raw,t);
    auto v = select(s,t);
    const bool good = raw >= -1000 && raw <= 1000;
    assert(v.fields[RearPower].sample.valid == good);
    if (good) assert(v.fields[RearPower].sample.value == raw);
    const int kw = good ? raw / 2 : 0;
    assert(arc(v) == (kw < -300 ? -300 : kw > 300 ? 300 : kw));
  }
  motor(s,0x266,-79,t);
  motor(s,0x2e5,-41,t);
  assert(arc(select(s,t)) == -60);
  motor(s,0x266,-79,t,1); // Mirrored bus must not double power.
  assert(arc(select(s,t)) == -60);
  assert(arc(select(s,t,1)) == -60);
  assert(arc(select(s,t+350)) == -60);
  assert(arc(select(s,t+351)) == 0);
  drive(s,t+400);
  motor(s,0x266,20,t+400);
  assert(arc(select(s,t+400)) == 10); // Old front sample points the other way.
  motor(s,0x266,-20,t+400);
  assert(arc(select(s,t+400)) == -30);
  assert(arc(select(s,t+400,0,t+1)) == -10); // Fresh link excludes old front.
  drive(s,t+1250);
  motor(s,0x266,80,t+1250);
  assert(arc(select(s,t+1250)) == 40);
  for (int gear = 0; gear <= 7; ++gear) {
    drive(s,t+1251,gear);
    assert(arc(select(s,t+1251)) == (gear == 4 || gear == 2 ? 40 : 0));
  }
  drive(s,t+1252,4,true);
  assert(arc(select(s,t+1252)) == 0);
  drive(s,t+1253);
  assert(arc(select(s,t+1253,0,t+1252)) == 0); // No prior-link power.
  motor(s,0x266,60,t+1253);
  motor(s,0x2e5,-60,t+1253);
  assert(arc(select(s,t+1253)) == 0);
  uint8_t bytes[8]{};
  assert(!decode(s,0,0x266,bytes,7,false,false,t));
  assert(!decode(s,0,0x2e5,bytes,8,true,false,t));
  assert(!decode(s,0,0x266,bytes,8,false,true,t));
  assert(!decode(s,0,0x268,bytes,5,false,false,t)); // Limits are not actual power.
  puts("2048 signed power inputs, blending, gear/stop gates, stale/link exclusion and bounds passed");
}
