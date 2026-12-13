#include "xiaote_can/send.h"
#include <cassert>
#include <cstdio>
#include <vector>

using namespace xiaote_can;
using Bytes = std::vector<uint8_t>;

static void receive(Store &s, unsigned id, Bytes data, uint64_t now = 1000, uint8_t bus = 0) {
  assert(decode(s, bus, id, data.data(), data.size(), false, false, now));
}
static View complete(Store &s, uint64_t now) {
  receive(s, 0x257, {0x15,0x15,0x40,0xc8,0,0,0,0}, now);
  receive(s, 0x118, {0x37,0,0x80,0,0,0,0,0}, now);
  receive(s, 0x33a, {0xe8,0,0,0,0,0,72,90}, now);
  receive(s, 0x3b6, {0x60,0x17,0x63,0x01}, now);
  receive(s, 0x321, {0,0,0,0,0,126,0,0}, now);
  auto v = select(s, now); assert(v.ready()); return v;
}
static Bytes status(const View &v) {
  Packets p; encodeStatus(v, p); return Bytes(p.status, p.status + sizeof(p.status));
}

int main() {
  Store s;
  auto v = complete(s, 1000);
  auto baseline = status(v);
  assert(baseline[7] == 0 && baseline[8] == 0 && baseline[14] == 0 && baseline[16] == 100);
  // Physical left/right and front/rear ordering. Every legal latch state and
  // all reserved/fault values are exercised independently for all four doors.
  for (unsigned door = 0; door < 4; ++door) {
    for (unsigned raw = 0; raw < 16; ++raw) {
      Bytes d(8); d[0] = (door & 1) ? uint8_t(2 | (raw << 4)) : uint8_t(0x20 | raw);
      Store one;
      receive(one, door < 2 ? 0x102 : 0x103, d);
      const auto pick = select(one, 1000).fields[DoorLF + door].sample;
      assert(pick.valid == (raw >= 1 && raw <= 5));
      if (pick.valid) assert(pick.value == (raw != 2));
      const auto p = status(select(one, 1000));
      assert(bool(p[7] & (1 << door)) == (pick.valid && pick.value));
    }
  }
  receive(s,0x102,{0x21,0,0,0,0,0,0,0});
  receive(s,0x103,{0x52,0,0,0,0,0,0,0});
  // Bit vectors checked independently against the pinned DBC in Python.
  receive(s,0x3f5,{0,0,0,0x50,0x05,0x10,0x14,0});
  receive(s,0x273,{0,0,0,0,200,0x02,0,0});
  receive(s,0x2b6,{0,0x04});
  receive(s,0x399,{0x93,0,0,0,0,0x0c,0,0});
  receive(s,0x3d9,{0,0,0,0,0,0x40,24,0});
  auto p = status(select(s,1000));
  assert(p[7] == 9 && p[8] == 0xe3 && p[9] == 1 && p[10] == 0x21);
  assert(p[11] == 0x27 && p[13] == 1 && p[14] == 120);
  for (unsigned at : {0,1,2,3,4,5,6,12,15,16,17,18,19,20,21,22,23})
    assert(p[at] == baseline[at]); // Do not clobber display configuration.
  // Lamp FAULT/SNA is not an illuminated warning; a real ON peer still wins.
  receive(s,0x3f5,{0,0,0,0xa0,0x0e,0x20,0x38,0},1001);
  v=select(s,1001);
  for (Field f : {HighBeam,LowBeam,SideMarkers,TurnLeft,TurnRight}) assert(!v.fields[f].sample.valid);
  receive(s,0x3f5,{0,0,0,0x90,0x0d,0,0,0},1002);
  v=select(s,1002);
  assert(v.fields[HighBeam].sample.valid && v.fields[HighBeam].sample.value == 1);
  assert(v.fields[LowBeam].sample.valid && v.fields[LowBeam].sample.value == 1);
  // AP available/fault/SNA never becomes active; no unrelated "navigation"
  // configuration bit is toggled. Hands-on warning requires active AP.
  for (unsigned ap=0; ap<16; ++ap) {
    receive(s,0x399,{uint8_t(ap),0,0,0,0,0x0c,0,0},1003);
    p=status(select(s,1003));
    assert(bool(p[13] & 1) == (ap>=3 && ap<=5));
    assert(bool(p[11] & 4) == (ap>=3 && ap<=5));
    assert((p[13] & 0xfe) == 0);
  }
  for (unsigned hands=0; hands<16; ++hands) {
    receive(s,0x399,{3,0,0,0,0,uint8_t(hands<<2),0,0},1004);
    p=status(select(s,1004));
    assert(bool(p[11]&4) == ((hands>=3 && hands<=7) || hands==9 || hands==10));
  }
  // Map units and active conditional limits, not the driver's speed governor.
  receive(s,0x3d9,{0,0,0,0,0,0,13,0},1005); // 65 mph -> 105 km/h.
  assert(status(select(s,1005))[14] == 105);
  receive(s,0x3d9,{0,0,0,0,0,0x40,0x98,12},1006);
  assert(status(select(s,1006))[14] == 60); // Active conditional, not main 120.
  for (uint8_t invalid : {uint8_t(0),uint8_t(31)}) {
    receive(s,0x3d9,{0,0,0,0,0,0x40,0x98,invalid},1007);
    assert(status(select(s,1007))[14] == 0); // No fallback to a higher limit.
  }
  for (uint8_t failure : {uint8_t(0x20),uint8_t(0x40)}) {
    receive(s,0x3d9,{0,0,0,0,0,0x40,uint8_t(24|failure),0},1008);
    assert(!select(s,1008).fields[SpeedLimit].sample.valid);
  }
  receive(s,0x3d9,{0,0,0,0,0,0x40,24,0},1009);
  assert(status(select(s,4009))[14] == 120 && status(select(s,4010))[14] == 0);
  assert(status(select(s,1010,0,1010))[14] == 0); // Reconnection epoch.
  assert(status(select(s,1010,2))[14] == 0); // Bus restriction.
  assert(!decode(s,0,0x2b6,p.data(),8,false,false,1010));
  assert(!decode(s,0,0x3f5,p.data(),8,true,false,1010));
  assert(!decode(s,0,0x3f5,p.data(),8,false,true,1010));
  // A live turn-signal edge and optional-data expiry send A3 on the next
  // 200 ms tick, without resending A0 or disconnecting a valid basic display.
  Store live; Scheduler scheduler;
  std::vector<Bytes> writes;
  const auto tick = [&](uint64_t now) {
    writes.clear(); auto current = complete(live,now);
    assert(sendTick(current,now,scheduler,[&](Group,uint8_t *d,size_t n) {
      writes.emplace_back(d,d+n); return true;
    }));
  };
  tick(1000); assert(writes.size()==3);
  receive(live,0x3f5,{0,0,0,0,0,0,4,0},1200);
  tick(1200); assert(writes.size()==2 && writes[1][2]==0xa3 && writes[1][8]==2);
  tick(1400); assert(writes.size()==1 && writes[0][2]==0xa1);
  tick(1960); assert(writes.size()==2 && writes[1][8]==0);
  // A failed status write is not committed; the same edge is retried.
  receive(live,0x3f5,{0,0,0,0,0,0,0x10,0},1970);
  v=complete(live,1970);
  assert(!sendTick(v,1970,scheduler,[](Group g,uint8_t*,size_t){ return g!=StatusPacket; }));
  // A3 must retry without duplicating the unchanged A1 sent at t=1960.
  tick(1980); assert(writes.size()==1 && writes[0][2]==0xa3 && writes[0][8]==1);
  assert(scheduler.motionAt==1960);
  // Exhaustive signal boundaries include SNA, half-percent rounding and the
  // non-black minimum. Brightness-only changes use the existing A3 cadence.
  for (unsigned raw=0; raw<256; ++raw) {
    receive(live,0x273,{0,0,0,0,uint8_t(raw),0,0,0},2000);
    const auto b=select(live,2000).fields[Brightness].sample;
    assert(b.valid==(raw!=255));
    if (b.valid) assert(b.value==int((raw+1)/2));
    assert(status(select(live,2000))[16]==(raw==255 ? 100 : clampBrightness((raw+1)/2)));
  }
  tick(2000);
  receive(live,0x273,{0,0,0,0,75,0,0,0},2200);
  tick(2200); assert(writes.size()==2 && writes[1][2]==0xa3 && writes[1][16]==38);
  assert(select(live,32200).fields[Brightness].sample.valid);
  assert(!select(live,32201).fields[Brightness].sample.valid);
  puts("Extended CAN states, enum validity, limits/units, expiry, cadence and preserved configuration OK");
}
