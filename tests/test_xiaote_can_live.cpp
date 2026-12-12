#include "xiaote_can/send.h"
#include <cassert>
#include <cstdio>
#include <initializer_list>
#include <vector>

using namespace xiaote_can;
using Bytes = std::vector<uint8_t>;
using Batch = std::vector<Bytes>;

static void receive(Store &store, int bus, int id, Bytes payload, uint64_t now) {
  assert(decode(store, bus - 1, id, payload.data(), payload.size(), false, false, now));
}
static Batch capture(const View &v, uint64_t now, Scheduler &scheduler) {
  Batch sent;
  assert(sendTick(v, now, scheduler, [&](Group, uint8_t *d, size_t n) {
    assert(n == size_t(d[5]) + 7 && d[n - 1] == xiaote_display::checksum(d, n - 1));
    sent.emplace_back(d, d + n); return true;
  }));
  return sent;
}
static Bytes types(const Batch &v) {
  Bytes out; for (const auto &f : v) out.push_back(f[2]); return out;
}

int main() {
  uint64_t t = (uint64_t(1) << 32) - 50;
  Store db;
  Scheduler scheduler;
  assert(capture(select(db, t), t, scheduler).empty());
  const Bytes speed{0x15,0x15,0x40,0xc8,0,0,0,0};  // Raw 1025 = 42 km/h.
  const Bytes gear{0x37,0,0x80,0,0,0,0,0};
  const Bytes rangeSoc{0xe8,0,0,0,0,0,72,90}; // 232 mi = 373 km.
  const Bytes odo{0x60,0x17,0x63,0x01};  // 23,271,264 m.
  const Bytes temp{0,0,0,0,0,126,0,0};  // 23 degrees C.
  receive(db,1,0x257,speed,t);
  receive(db,2,0x118,gear,t);
  receive(db,3,0x292,{0xff,0xfc,0x1a,0,0,0,0,0},t);  // BMS UI raw 703.
  auto v = select(db,t);
  assert(v.fields[Speed].sample.value == 42 && v.fields[Gear].sample.value == 4);
  assert(v.fields[Soc].sample.value == 70 && v.fields[Soc].id == 0x292);
  assert(capture(v,t,scheduler).empty()); // No invented odometer, range, temperature or units.
  receive(db,2,0x33a,rangeSoc,t);
  receive(db,1,0x3b6,odo,t);
  receive(db,3,0x321,temp,t);
  receive(db,2,0x528,{0x65,0x92,0x00,0x80},t); // 2024-01-01 00:00:00 UTC.
  v=select(db,t);
  assert(v.ready() && v.fields[Odometer].sample.value == 23271);
  assert(v.fields[Soc].sample.value==72 && v.fields[Soc].id==0x33a);
  assert(!select(db,t,1).ready());
  Batch all=capture(v,t,scheduler);
  assert(types(all)==Bytes({0xa0,0xa1,0xa3,0xa2}));
  assert(all[0][8]==0x5a && all[0][9]==0xe7 && all[0][10]==1 && all[0][11]==0x75);
  assert(all[0][12]==1 && all[0][13]==72 && all[1][7]==42);
  assert(all[2][6]==4 && all[2][15]==23 && all[2][16]==100);
  assert((Bytes(all[3].begin()+6,all[3].end()-1)==Bytes{24,1,1,0,0,0}));
  assert(types(capture(select(db,t+200),t+200,scheduler))==Bytes({0xa1}));
  receive(db,2,0x118,{0,0,0x40,0,0,0,0,0},t+270);
  assert(types(capture(select(db,t+270),t+270,scheduler))==Bytes({0xa0,0xa1,0xa3}));
  // Invalid data immediately invalidates its own source, preserving a valid fallback.
  receive(db,2,0x33a,{0xe8,0,0,0,0,0,127,0},t+300);
  assert(select(db,t+300).fields[Soc].id==0x292);
  receive(db,3,0x292,{0,0xff,0xff,0,0,0,0,0},t+301);
  assert(!select(db,t+301).fields[Soc].sample.valid);
  receive(db,3,0x20c,{0,0,0,0,0,0x60,4,0},t+305);
  receive(db,3,0x321,{0,0,0,0,0,0,0,0},t+305);
  assert(select(db,t+305).fields[Temperature].sample.value==-5);
  assert(!decode(db,0,0x257,speed.data(),7,false,false,t+400));
  assert(!decode(db,0,0x257,speed.data(),8,true,false,t+400));
  assert(!decode(db,0,0x257,speed.data(),8,false,true,t+400));
  assert(!decode(db,3,0x257,speed.data(),8,false,false,t+400));
  assert(!decode(db,0,0x333,speed.data(),8,false,false,t+400));
  assert(!select(db,t+501).fields[Speed].sample.valid);
  receive(db,1,0x257,{0,0xf0,0xff,0,0,0,0,0},t+502);
  assert(!select(db,t+502).fields[Speed].sample.valid);
  receive(db,1,0x257,{0,0x70,0x17,0,0,0,0,0},t+503); // raw 375 -> -10 km/h.
  assert(select(db,t+503).fields[Speed].sample.value==10);
  receive(db,2,0x118,{0,0,0xe0,0,0,0,0,0},t+505);
  assert(!select(db,t+505).fields[Gear].sample.valid);
  receive(db,3,0x3f3,{0x26,0x23,0x00},t+510);
  receive(db,1,0x3b6,{0xff,0xff,0xff,0xff},t+510);
  assert(select(db,t+510).fields[Odometer].sample.value==899);
  // A new connection must wait for its own timed inputs, even when the previous
  // readings would otherwise still be fresh. An actual new P can hide the drive screen.
  Scheduler reconnected;
  assert(capture(select(db,t+600,0,t+600),t+600,reconnected).empty());
  receive(db,2,0x118,{0,0,0x20,0,0,0,0,0},t+601);
  receive(db,2,0x321,temp,t+601);
  assert(types(capture(select(db,t+601,0,t+600),t+601,reconnected))==Bytes({0xa3}));
  Scheduler failed;
  std::vector<Group> attempted;
  assert(!sendTick(v,t,failed,[&](Group g,uint8_t *,size_t) { attempted.push_back(g); return g!=SpeedPacket; }));
  assert((attempted==std::vector<Group>{BatteryPacket,SpeedPacket}));
  assert(!failed.completeLast && failed.metricSet); // Unsent drive state was never committed.
  puts("CAN decode, independent freshness, wire frames, reconnect and partial updates OK");
}
