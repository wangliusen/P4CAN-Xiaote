#pragma once
#include <stdint.h>
#include "host/ble_gap.h"

namespace xiaote::detail {
struct State;
struct DisplayConfig {
  uint32_t magic = 0x58544234;
  uint16_t version = 1;
  uint8_t bound = 0;
  int8_t dialTimezone = 8;
  ble_addr_t peer{};
  char name[32]{};
  uint8_t reserved = 0;
  uint32_t checksum = 0;
};
static_assert(sizeof(DisplayConfig) == 52, "persistent config ABI");

// Separate key keeps r4-r6 binding/timezone data and downgrade compatibility.
struct BrightnessConfig {
  uint8_t version = 1, automatic = 1, manual = 100, reserved = 0;
};
static_assert(sizeof(BrightnessConfig) == 4, "brightness config ABI");

struct DisplayCandidate {
  ble_addr_t peer{};
  int8_t rssi = -127;
  char name[32]{};
};
enum class DisplayCommand : uint8_t { None, Scan, Bind, Unbind, Timezone, Test, SelfTest, Brightness };

bool displayLoad(State &state);
bool displaySave(State &state, const DisplayConfig &next);
void displayCommand(State &state, uint64_t now);
bool displayRequestScan(State &state, uint64_t now);
bool displaySelfTestAllowed(const State &state, uint64_t now);

}  // namespace xiaote::detail
