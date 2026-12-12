#pragma once
#include <stdint.h>

namespace xiaote_can {

// Signal definitions and message lengths: joshwardell/model3dbc.
// Extended signals are pinned in third_party/model3dbc/model3-status.dbc.
enum Source { DriveSpeed, DriveGear, UiSoc, BmsSoc, UiRange, VehicleOdo, ChassisOdo,
              FilteredTemp, RawTemp, VehicleClock,
              LeftFrontLatch, LeftRearLatch, RightFrontLatch, RightRearLatch,
              TurnLeftLamp, TurnRightLamp, HighBeamLamps, LowBeamLamps, SideMarkerLamps,
              UiAutoHighBeam, DiVehicleHold, DasAutopilot, DasHandsOn,
              DasBlindLeft, DasBlindRight, UiMapLimit, UiDisplayBrightness,
              RearInverter, FrontInverter, AssistMap, DasFused, SourceCount };
enum Field { Speed, Gear, Soc, Temperature, Range, Odometer, Clock,
             DoorLF, DoorLR, DoorRF, DoorRR, TurnLeft, TurnRight, HighBeam, LowBeam,
             SideMarkers, AutoHighBeam, VehicleHold, Autopilot, HandsOn,
             BlindLeft, BlindRight, SpeedLimit, Brightness, RearPower, FrontPower, AssistLimit, FusedLimit, FieldCount };
constexpr uint8_t busCount = 3;
constexpr uint16_t sourceId[] = {0x257, 0x118, 0x33a, 0x292, 0x33a, 0x3b6, 0x3f3,
                                 0x321, 0x20c, 0x528,
                                 0x102, 0x102, 0x103, 0x103,
                                 0x3f5, 0x3f5, 0x3f5, 0x3f5, 0x3f5,
                                 0x273, 0x2b6, 0x399, 0x399, 0x399, 0x399, 0x3d9, 0x273,
                                 0x266, 0x2e5, 0x238, 0x399};
constexpr uint32_t maxAgeMs[] = {500, 750, 15000, 15000, 30000, 30000, 30000,
                                2000, 2000, 2000, 2000,
                                750, 750, 750, 750, 750,
                                5000, 750, 750, 750, 750, 750, 3000, 30000,
                                350, 1200, 2000, 750};  // DBC nominal rear 10 ms, front 1000 ms.
static_assert(sizeof(sourceId) / sizeof(*sourceId) == SourceCount, "source IDs");
static_assert(sizeof(maxAgeMs) / sizeof(*maxAgeMs) == FieldCount, "freshness limits");

struct Reading {
  int64_t value = 0;
  uint64_t at = 0;  // Monotonic milliseconds, including across millis() rollover.
  bool valid = false, seen = false;
  uint8_t unit = 0; // Road limits only. 1 = km/h, 2 = mph.
  bool conditional = false;
};
struct Store { Reading data[busCount][SourceCount]{}; };
struct Pick {
  Reading sample{};
  uint16_t id = 0;
  uint8_t bus = 0;  // 1-based for the settings page.
};
// Inputs: 3D9 / 238 / 399. Positive values are km/h. Missing, expired,
// invalid and unit-ambiguous inputs must not look like a zero speed limit.
struct LimitInfo {
  int16_t inputs[3] = {-1, -1, -1};
  uint8_t source = 0; // 1 GPS map, 2 regular map, 3 fused, 4 conditional.
};

inline unsigned limitKmh(unsigned value, uint8_t unit) {
  return unit == 1 ? value : (value * 1609344u + 500000u) / 1000000u;
}
struct View {
  LimitInfo limits;
  Pick fields[FieldCount]{};
  bool ready() const {
    for (int field = Speed; field <= Odometer; ++field)
      if (!fields[field].sample.valid) return false;
    return true;
  }
};

inline bool decode(Store &store, uint8_t bus, uint32_t id, const uint8_t *d,
                   unsigned length, bool ext, bool rtr, uint64_t now) {
  if (bus >= busCount || ext || rtr || !d) return false;
  const unsigned expected = id == 0x2b6 ? 2 : id == 0x3f3 ? 3 :
                            (id == 0x3b6 || id == 0x528 ? 4 : 8);
  if (length != expected) return false;
  auto put = [&](Source src, int64_t value, bool valid) {
    store.data[bus][src] = {value, now, valid, true};
  };
  switch (id) {
    case 0x102:
    case 0x103: {
      const unsigned front = d[0] & 15, rear = d[0] >> 4;
      // Open/ajar and a latch still moving are not a confirmed closed door.
      put(id == 0x102 ? LeftFrontLatch : RightFrontLatch, front != 2, front >= 1 && front <= 5);
      put(id == 0x102 ? LeftRearLatch : RightRearLatch, rear != 2, rear >= 1 && rear <= 5);
      break;
    }
    case 0x3f5: {
      const auto lamp = [&](Source src, unsigned raw) { put(src, raw == 1, raw <= 1); };
      const auto pair = [&](Source src, unsigned left, unsigned right) {
        // A confirmed illuminated lamp remains visible even if its peer fails.
        put(src, left == 1 || right == 1, left == 1 || right == 1 || (left == 0 && right == 0));
      };
      lamp(TurnLeftLamp, (d[6] >> 2) & 3);
      lamp(TurnRightLamp, (d[6] >> 4) & 3);
      pair(HighBeamLamps, d[4] & 3, (d[4] >> 2) & 3);
      pair(LowBeamLamps, (d[3] >> 4) & 3, d[3] >> 6);
      lamp(SideMarkerLamps, (d[5] >> 4) & 3);
      break;
    }
    case 0x273:
      put(UiAutoHighBeam, (d[5] >> 1) & 1, true);
      // UI_displayBrightnessLevel: byte 4, 0.5 percent/bit; 255 is SNA.
      put(UiDisplayBrightness, (unsigned(d[4]) + 1) / 2, d[4] != 255);
      break;
    case 0x2b6:
      put(DiVehicleHold, (d[1] >> 2) & 1, true);
      break;
    case 0x238: {
      // UI_mapSpeedLimit is an enum, not a linear scale. 30 = unlimited.
      constexpr uint8_t speeds[] = {0,5,7,10,15,20,25,30,35,40,45,50,55,60,65,70,
                                    75,80,85,90,95,100,105,110,115,120,130,140,150,160,0,0};
      const uint8_t unit = d[0] & 128 ? 1 : 2;
      const unsigned code = speeds[d[1] & 31], v = limitKmh(code, unit);
      // Only a map-matched, regular, non-dependent limit. Exclude advisory,
      // unknown and unrepresentable values (160 mph exceeds the wire byte).
      put(AssistMap, v, code && v <= 255 && (d[3] & 16) && !(d[0] & 7) && (d[1] >> 5) == 1);
      store.data[bus][AssistMap].unit = unit;
      break;
    }
    case 0x399: {
      const unsigned fused = d[1] & 31;
      put(DasFused, fused * 5, fused > 0 && fused < 31); // unit resolved on selection
      const unsigned ap = d[0] & 15, left = (d[0] >> 4) & 3, right = d[0] >> 6;
      const unsigned hands = (d[5] >> 2) & 15;
      put(DasAutopilot, ap >= 3 && ap <= 5, ap <= 5 || ap == 8 || ap == 9 || ap == 14);
      put(DasHandsOn, (hands >= 3 && hands <= 7) || hands == 9 || hands == 10, hands <= 10);
      put(DasBlindLeft, left == 1 || left == 2, left <= 2);
      put(DasBlindRight, right == 1 || right == 2, right <= 2);
      break;
    }
    case 0x3d9: {
      // Limit and its units come from the SAME frame. Never use a vehicle's
      // configured speed governor (0x334) as the current road's speed limit.
      const unsigned raw = ((d[6] & 0x80) ? d[7] : d[6]) & 31;
      const unsigned limit = raw * 5;
      const uint8_t unit = d[5] & 0x40 ? 1 : 2;
      put(UiMapLimit, limitKmh(limit, unit), raw >= 1 && raw <= 30 && !(d[6] & 0x60));
      auto &map = store.data[bus][UiMapLimit];
      map.unit = unit;
      map.conditional = d[6] & 0x80;
      break;
    }
    case 0x266:
    case 0x2e5: {
      // RearPower266 / FrontPower2E5, Intel signed 11-bit, 0.5 kW/bit.
      // Retain half-kW precision until both axles have been summed.
      const int bits = d[0] | ((d[1] & 7) << 8);
      const int halfKw = bits >= 1024 ? bits - 2048 : bits;
      put(id == 0x266 ? RearInverter : FrontInverter, halfKw,
          halfKw >= -1000 && halfKw <= 1000);
      break;
    }
    case 0x257: {
      const int raw = (d[1] >> 4) | (d[2] << 4);
      const int hundredths = raw * 8 - 4000;  // Signed kph; the round dial shows magnitude.
      const int magnitude = hundredths < 0 ? -hundredths : hundredths;
      put(DriveSpeed, (magnitude + 50) / 100, hundredths <= 28500 && raw != 4095);
      break;
    }
    case 0x118: {
      const int gear = d[2] >> 5;
      put(DriveGear, gear, gear >= 1 && gear <= 4);
      break;
    }
    case 0x33a: {
      const unsigned miles = d[0] | ((d[1] & 3u) << 8);
      const unsigned percent = d[6] & 0x7f;
      put(UiRange, (miles * 1609344u + 500000u) / 1000000u, miles != 1023);
      put(UiSoc, percent, percent <= 100);
      break;
    }
    case 0x292: {
      const int tenths = (d[1] >> 2) | ((d[2] & 15) << 6);
      put(BmsSoc, (tenths + 5) / 10, tenths <= 1000);
      break;
    }
    case 0x3b6: {
      const uint32_t meters = uint32_t(d[0]) | uint32_t(d[1]) << 8 |
                              uint32_t(d[2]) << 16 | uint32_t(d[3]) << 24;
      put(VehicleOdo, meters / 1000, meters != UINT32_MAX && meters != 4294967u);
      break;
    }
    case 0x3f3: {
      const uint32_t tenths = d[0] | uint32_t(d[1]) << 8 | uint32_t(d[2]) << 16;
      put(ChassisOdo, tenths / 10, tenths <= 16777200u);
      break;
    }
    case 0x321:
    case 0x20c: {
      const bool filtered = id == 0x321;
      const int raw = filtered ? d[5] : (d[5] >> 4) | ((d[6] & 15) << 4);
      const int halfDegrees = raw - 80;
      const int whole = (halfDegrees + (halfDegrees < 0 ? -1 : 1)) / 2;
      put(filtered ? FilteredTemp : RawTemp, whole, raw != 0 && raw <= 240);
      break;
    }
    case 0x528: {
      const uint32_t utc = uint32_t(d[0]) << 24 | uint32_t(d[1]) << 16 |
                           uint32_t(d[2]) << 8 | d[3];
      put(VehicleClock, utc, utc >= 1577836800u && utc < 4102444800u);
      break;
    }
    default: return false;
  }
  return true;
}

// Prefer the UI value for SOC, filtered outside temperature, and the vehicle
// odometer. On a mirrored message, choose a stable physical input. The user
// can restrict all decoding to a particular input if the harness requires it.
inline View select(const Store &store, uint64_t now, uint8_t onlyBus = 0, uint64_t since = 0) {
  View result;
  const Source sources[FieldCount][2] = {
    {DriveSpeed, DriveSpeed}, {DriveGear, DriveGear}, {UiSoc, BmsSoc},
    {FilteredTemp, RawTemp}, {UiRange, UiRange}, {VehicleOdo, ChassisOdo},
    {VehicleClock, VehicleClock},
    {LeftFrontLatch, LeftFrontLatch}, {LeftRearLatch, LeftRearLatch},
    {RightFrontLatch, RightFrontLatch}, {RightRearLatch, RightRearLatch},
    {TurnLeftLamp, TurnLeftLamp}, {TurnRightLamp, TurnRightLamp},
    {HighBeamLamps, HighBeamLamps}, {LowBeamLamps, LowBeamLamps},
    {SideMarkerLamps, SideMarkerLamps}, {UiAutoHighBeam, UiAutoHighBeam},
    {DiVehicleHold, DiVehicleHold}, {DasAutopilot, DasAutopilot},
    {DasHandsOn, DasHandsOn}, {DasBlindLeft, DasBlindLeft},
    {DasBlindRight, DasBlindRight}, {UiMapLimit, UiMapLimit},
    {UiDisplayBrightness, UiDisplayBrightness},
    {RearInverter, RearInverter}, {FrontInverter, FrontInverter},
    {AssistMap, AssistMap}, {DasFused, DasFused}
  };
  for (int field = 0; field < FieldCount; ++field) {
    for (int candidate = 0; candidate < 2; ++candidate) {
      const Source src = sources[field][candidate];
      if (candidate && src == sources[field][0]) break;
      for (uint8_t bus = 0; bus < busCount; ++bus) {
        if (onlyBus && onlyBus != bus + 1) continue;
        const Reading &r = store.data[bus][src];
        if (!r.seen || r.at < since || r.at > now) continue;
        if (!r.valid || now - r.at > maxAgeMs[field]) {
          Pick &last = result.fields[field];
          if (!last.id || r.at > last.sample.at) {
            last = {r, sourceId[src], uint8_t(bus + 1)};
            last.sample.valid = false;
          }
          continue;
        }
        result.fields[field] = {r, sourceId[src], uint8_t(bus + 1)};
        break;
      }
      if (result.fields[field].sample.valid) break;
    }
  }
  auto &limit = result.fields[SpeedLimit];
  auto &regular = result.fields[AssistLimit];
  auto &fused = result.fields[FusedLimit];
  auto &info = result.limits;
  // No unit bit in 399. Use only fresh, trustworthy map units on the
  // same physical bus and from this connection. Never infer km/h from locale.
  if (fused.sample.valid) {
    const auto units = [&](Source src, Field f) -> unsigned {
      const auto &r = store.data[fused.bus - 1][src];
      return r.valid && r.at >= since && now >= r.at && now - r.at <= maxAgeMs[f] ? r.unit : 0;
    };
    const unsigned u = units(UiMapLimit, SpeedLimit) | units(AssistMap, AssistLimit);
    if (u == 1 || u == 2) fused.sample.value = limitKmh(fused.sample.value, u);
    else { fused.sample.valid = false; info.inputs[2] = -3; }
  }
  const Field fields[] = {SpeedLimit, AssistLimit, FusedLimit};
  for (unsigned i = 0; i < 3; ++i) {
    const auto &r = result.fields[fields[i]].sample;
    if (r.seen && info.inputs[i] != -3)
      info.inputs[i] = r.valid ? int16_t(r.value) : now - r.at > maxAgeMs[fields[i]] ? -2 : 0;
  }
  // Honor active conditional restrictions before the fused sign/map value.
  if (limit.sample.valid && limit.sample.conditional) info.source = 4;
  else if (fused.sample.valid) { limit = fused; info.source = 3; }
  else if (limit.sample.valid) info.source = 1;
  else if (regular.sample.valid && !(limit.sample.conditional && info.inputs[0] == 0)) {
    limit = regular; info.source = 2;
  }
  return result;
}

}  // namespace xiaote_can
