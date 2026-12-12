#pragma once
#include "packets.h"

namespace xiaote_can {
// Timestamps are connection-local. On reconnect the caller starts a new
// scheduler and selects only CAN samples observed since the new link opened.
struct Scheduler {
  bool metricSet = false, completeLast = false, sentSlow = false, sentClock = false, sentStatus = false;
  uint64_t slowAt = 0, clockAt = 0;
  int lastGear = 0;
  uint8_t lastStatus[sizeof(Packets::status)]{};
};
enum Group { BatteryPacket, SpeedPacket, StatusPacket, ClockPacket };

template<class Write>
bool sendTick(const View &v, uint64_t now, Scheduler &s, Write write, int8_t clockOffsetHours = 0) {
  const auto value = [&](Field f) { return v.fields[f].sample.value; };
  const auto valid = [&](Field f) { return v.fields[f].sample.valid; };
  const bool batteryReady = valid(Soc) && valid(Range) && valid(Odometer);
  const bool statusReady = valid(Gear) && valid(Temperature);
  const bool complete = v.ready();
  const bool gearCanSend = statusReady && (value(Gear) == 1 || complete);
  const bool slow = !s.sentSlow || now - s.slowAt >= 1000 ||
                    (complete && !s.completeLast) || (gearCanSend && s.lastGear != value(Gear));
  Packets p;
  encodeStatus(v, p);
  bool statusChanged = !s.sentStatus;
  for (unsigned i = 0; i < sizeof(p.status); ++i)
    if (p.status[i] != s.lastStatus[i]) statusChanged = true;
  if (slow && batteryReady) {
    storeBE(p.battery + 6, 4, value(Odometer));
    storeBE(p.battery + 10, 2, value(Range));
    p.battery[13] = value(Soc);
    xiaote_display::seal(p.battery);
    if (!write(BatteryPacket, p.battery, sizeof(p.battery))) return false;
    s.metricSet = true;
  }
  if (s.metricSet && valid(Speed)) {
    storeBE(p.speed + 6, 2, value(Speed));
    encodePower(p, motorPowerKw(v));
    xiaote_display::seal(p.speed);
    if (!write(SpeedPacket, p.speed, sizeof(p.speed))) return false;
  }
  // A real Park signal can hide old drive data. Only reveal a drive screen
  // after sending fresh speed and battery data in the same transition tick.
  // Indicator edges use the next 200 ms send tick instead of waiting for the
  // one-second battery cadence. Changes and expiry both trigger a refresh.
  if ((slow || statusChanged) && gearCanSend) {
    if (!write(StatusPacket, p.status, sizeof(p.status))) return false;
    s.lastGear = value(Gear);
    for (unsigned i = 0; i < sizeof(p.status); ++i) s.lastStatus[i] = p.status[i];
    s.sentStatus = true;
  }
  if (slow) { s.slowAt = now; s.sentSlow = true; }
  if ((!s.sentClock || now - s.clockAt >= 1000) && encodeClock(v.fields[Clock].sample, now, p, clockOffsetHours)) {
    if (!write(ClockPacket, p.clock, sizeof(p.clock))) return false;
    s.clockAt = now; s.sentClock = true;
  }
  s.completeLast = complete;
  return true;
}
}  // namespace xiaote_can
