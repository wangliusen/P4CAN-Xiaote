#pragma once
#include "packets.h"

namespace xiaote_can {
constexpr unsigned normalPeriodMs = 200;
constexpr unsigned motionPeriodMs = 60;

// Timestamps are connection-local. On reconnect the caller starts a new
// scheduler and selects only CAN samples observed since the new link opened.
struct Scheduler {
  bool metricSet = false, completeLast = false, sentSlow = false, sentClock = false, sentStatus = false;
  uint64_t slowAt = 0, clockAt = 0;
  int lastGear = 0;
  uint64_t motionAt = 0;
  uint8_t lastMotion[4]{};  // A1 bytes 6..9, speed and signed power bar.
  uint8_t lastStatus[sizeof(Packets::status)]{};

  bool canUpdateMotion(uint64_t now) const {
    return metricSet && completeLast && now - motionAt >= motionPeriodMs;
  }
};
enum Group { BatteryPacket, SpeedPacket, StatusPacket, ClockPacket };

// The regular tick and the extra D/R updates share one clock. Only a
// successful BLE submission advances it. Compare the encoded pair so that
// rounding, saturation and missing power produce the same values as the dial.
template<class Write>
bool sendMotion(const View &v, uint64_t now, Scheduler &s, Packets &p, Write &write) {
  if (!s.metricSet || !v.fields[Speed].sample.valid) return true;
  storeBE(p.speed + 6, 2, v.fields[Speed].sample.value);
  encodePower(p, motorPowerKw(v));
  if (s.completeLast && s.lastGear == v.fields[Gear].sample.value) {
    const bool changed = memcmp(s.lastMotion, p.speed + 6, sizeof(s.lastMotion)) != 0;
    if (now - s.motionAt < (changed ? motionPeriodMs : normalPeriodMs)) return true;
  }
  xiaote_display::seal(p.speed);
  if (!write(SpeedPacket, p.speed, sizeof(p.speed))) return false;
  memcpy(s.lastMotion, p.speed + 6, sizeof(s.lastMotion));
  s.motionAt = now;
  return true;
}

// Extra ticks cannot start a session, change gear or advance A0/A2/A3.
template<class Write>
bool sendMotionUpdate(const View &v, uint64_t now, Scheduler &s, Write write) {
  if (!s.canUpdateMotion(now) || !v.ready()) return true;
  const auto gear = v.fields[Gear].sample.value;
  if (gear != s.lastGear || (gear != 4 && gear != 2)) return true;
  Packets p;
  return sendMotion(v, now, s, p, write);
}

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
  if (!sendMotion(v, now, s, p, write)) return false;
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
