#pragma once
#include "model.h"
#include "wire.h"

namespace xiaote_can {

// Only the round display's telemetry characteristic receives these packets.
// Start from a fixed display configuration. Never copy a trip, date, sample
// percentage, or warning icons from a saved car session.
struct Packets {
  uint8_t speed[21] = {0x55,0xaa,0xa1,0,0,14, 0,0,0,0,0x41};
  uint8_t battery[15] = {0x55,0xaa,0xa0,0,0,8, 0,0,0,0,0,0,1};
  uint8_t status[25] = {0x55,0xaa,0xa3,0,0,18, 0,0,0,0,1,0x20,2,0,0,0,100,0,0,3,0xba};
  uint8_t clock[13] = {0x55,0xaa,0xa2,0,0,6};
};
static_assert(sizeof(Packets::status) + 3 == xiaote_display::minWriteMtu, "ATT MTU");

inline void storeBE(uint8_t *dest, unsigned length, uint32_t v) {
  while (length) { dest[--length] = uint8_t(v); v >>= 8; }
}

inline uint8_t clampBrightness(int64_t value) {
  return value < 5 ? 5 : value > 100 ? 100 : uint8_t(value);
}

// The drive screen uses a signed power channel. A negative input selects
// progress_circle_back (green), positive selects progress_circle_power.
// The dial saturates both arcs at 300. Adopt one input unit per whole kW.
// Do not infer regeneration from accelerator position, speed delta or lights.
constexpr int noMotorPower = 32767;
inline int motorPowerKw(const View &v) {
  const auto &rear = v.fields[RearPower].sample;
  const auto &front = v.fields[FrontPower].sample;
  const auto &gear = v.fields[Gear].sample;
  const auto &speed = v.fields[Speed].sample;
  if (!rear.valid || !gear.valid || !speed.valid) return noMotorPower;
  if (!speed.value || (gear.value != 4 && gear.value != 2)) return 0;
  int total = int(rear.value);
  // The optional front sample can arrive less frequently. A delayed front
  // value must never reverse the direction of a fresh rear reading.
  if (front.valid && (rear.at <= front.at + 350 ||
      (total > 0 && front.value > 0) || (total < 0 && front.value < 0)))
    total += int(front.value);
  return total / 2;  // Discard sub-kW noise symmetrically around zero.
}

inline void encodePower(Packets &p, int kw) {
  if (kw == noMotorPower) kw = 0;
  const int value = kw < -300 ? -300 : kw > 300 ? 300 : kw;
  storeBE(p.speed + 8, 2, uint16_t(value));
}

inline void encodeStatus(const View &v, Packets &p) {
  const auto value = [&](Field f) { return v.fields[f].sample.value; };
  const auto on = [&](Field f) { return v.fields[f].sample.valid && value(f) != 0; };
  p.status[6] = value(Gear);
  // The stock dial has no unknown/stale icon. Do not retain a previous trip's
  // active indicators when their own source expires. Absence is NOT all-clear.
  p.status[7] |= on(DoorLF) | (on(DoorLR) << 1) | (on(DoorRF) << 2) | (on(DoorRR) << 3);
  p.status[8] |= on(TurnRight) | (on(TurnLeft) << 1) | (on(SideMarkers) << 5) |
                 (on(LowBeam) << 6) | (on(HighBeam) << 7);
  p.status[9] |= on(AutoHighBeam); // image_ygd_a; NOT the seatbelt icon.
  p.status[10] |= on(VehicleHold) << 5;
  p.status[11] |= on(BlindLeft) | (on(BlindRight) << 1) |
                  ((on(Autopilot) && on(HandsOn)) << 2);
  p.status[13] |= on(Autopilot); // image_auto; not the navigation-mode setting.
  p.status[14] = on(SpeedLimit) ? value(SpeedLimit) : 0;
  p.status[15] = uint8_t(value(Temperature));
  if (v.fields[Brightness].sample.valid) p.status[16] = clampBrightness(value(Brightness));
  // All other configuration bits retain the tested defaults.
  xiaote_display::seal(p.status);
}

inline bool encodeClock(const Reading &r, uint64_t now, Packets &p, int8_t wireOffsetHours = 0) {
  if (!r.valid || now < r.at || now - r.at > maxAgeMs[Clock]) return false;
  // The stock display applies its own GMT setting. The default wire clock
  // stays UTC; a GMT+8 dial then shows Beijing without double-applying +8.
  // The web calibration supplies 8 - dialTimezone for existing GMT+0 dials.
  if (wireOffsetHours < -4 || wireOffsetHours > 20) return false;
  const int64_t seconds = r.value + (now - r.at) / 1000 + int64_t(wireOffsetHours) * 3600;
  if (seconds < 1577836800LL || seconds >= 4102444800LL) return false;
  // Pure calendar conversion avoids changing the original app's TZ/libc/TLS.
  uint32_t days = uint32_t(seconds) / 86400u;
  const uint32_t daySeconds = uint32_t(seconds) % 86400u;
  const auto leap = [](unsigned y) { return y % 4 == 0 && (y % 100 != 0 || y % 400 == 0); };
  unsigned year = 1970;
  while (days >= 365u + leap(year)) days -= 365u + leap(year++);
  constexpr uint8_t monthDays[] = {31,28,31,30,31,30,31,31,30,31,30,31};
  unsigned month = 0;
  while (days >= monthDays[month] + unsigned(month == 1 && leap(year))) {
    days -= monthDays[month] + unsigned(month == 1 && leap(year));
    ++month;
  }
  p.clock[6] = year - 2000; p.clock[7] = month + 1; p.clock[8] = days + 1;
  p.clock[9] = daySeconds / 3600; p.clock[10] = daySeconds / 60 % 60;
  p.clock[11] = daySeconds % 60;
  xiaote_display::seal(p.clock);
  return true;
}
}  // namespace xiaote_can
