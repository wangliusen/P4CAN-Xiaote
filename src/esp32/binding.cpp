#include "state.h"
#include "nvs.h"

namespace xiaote::detail {
namespace {
uint32_t checksum(const DisplayConfig &config) {
  const auto *p = reinterpret_cast<const uint8_t *>(&config);
  uint32_t crc = 0xffffffffu;
  for (unsigned i = 0; i < sizeof(config) - sizeof(config.checksum); ++i) {
    crc ^= p[i];
    for (unsigned bit = 0; bit < 8; ++bit) crc = (crc >> 1) ^ (0xedb88320u & (0u - (crc & 1)));
  }
  return ~crc;
}
bool valid(const DisplayConfig &c) {
  if (c.magic != 0x58544234 || c.version != 1 || c.bound > 1 ||
      c.dialTimezone < -12 || c.dialTimezone > 12 || c.reserved ||
      c.checksum != checksum(c) || c.name[31]) return false;
  if (!c.bound) return true;
  return c.peer.type <= 1 && xiaote_display::validName(c.name);
}
bool equal(const DisplayConfig &a, const DisplayConfig &b) {
  const auto *x = reinterpret_cast<const uint8_t *>(&a);
  const auto *y = reinterpret_cast<const uint8_t *>(&b);
  for (unsigned i = 0; i < sizeof(a); ++i) if (x[i] != y[i]) return false;
  return true;
}

bool validBrightness(const BrightnessConfig &c) {
  return c.version == 1 && c.automatic <= 1 && c.manual >= 5 && c.manual <= 100 && !c.reserved;
}

bool brightnessConfig(RadioState &r, bool save) {
  if (!save && r.brightnessLoaded) return true;
  BrightnessConfig value = save ? r.commandBrightness : BrightnessConfig{};
  nvs_handle_t handle = 0;
  esp_err_t result = nvs_open("p4_xiaote", save ? NVS_READWRITE : NVS_READONLY, &handle);
  if (result == ESP_OK) {
    if (save) {
      result = validBrightness(value) ? nvs_set_blob(handle, "brightness", &value, sizeof(value)) : ESP_ERR_INVALID_ARG;
      if (result == ESP_OK) result = nvs_commit(handle);
    }
    BrightnessConfig readback;
    size_t size = sizeof(readback);
    if (result == ESP_OK) result = nvs_get_blob(handle, "brightness", &readback, &size);
    nvs_close(handle);
    if (result == ESP_OK) {
      if (size != sizeof(readback) || !validBrightness(readback) ||
          (save && (value.automatic != readback.automatic || value.manual != readback.manual)))
        result = ESP_ERR_INVALID_STATE;
      else value = readback;
    }
  }
  if (!save && result == ESP_ERR_NVS_NOT_FOUND) result = ESP_OK;
  r.brightnessError = result;
  if (result == ESP_OK) { r.brightness = value; r.brightnessLoaded = true; }
  else if (!save) r.brightnessLoaded = true; // Defaults; never disable a valid binding.
  return result == ESP_OK;
}
}

bool displayLoad(State &state) {
  auto &r = state.radio;
  brightnessConfig(r, false);
  if (r.configLoaded) return true;
  nvs_handle_t handle = 0;
  esp_err_t result = nvs_open("p4_xiaote", NVS_READONLY, &handle);
  if (result == ESP_ERR_NVS_NOT_FOUND) { r.configLoaded = true; r.storageError = 0; return true; }
  if (result != ESP_OK) { r.storageError = result; return false; }
  DisplayConfig config;
  size_t size = sizeof(config);
  result = nvs_get_blob(handle, "binding", &config, &size);
  nvs_close(handle);
  if (result == ESP_ERR_NVS_NOT_FOUND) { r.configLoaded = true; r.storageError = 0; return true; }
  if (result != ESP_OK || size != sizeof(config) || !valid(config)) {
    r.storageError = result ? result : ESP_ERR_INVALID_STATE;
    // Corrupt/unknown data never becomes an arbitrary connection target.
    return false;
  }
  r.config = config;
  r.configLoaded = true;
  r.storageError = 0;
  return true;
}

bool displaySave(State &state, const DisplayConfig &next) {
  auto &r = state.radio;
  DisplayConfig stored = next;
  stored.checksum = checksum(stored);
  if (!valid(stored)) { r.storageError = ESP_ERR_INVALID_ARG; return false; }
  nvs_handle_t handle = 0;
  esp_err_t result = nvs_open("p4_xiaote", NVS_READWRITE, &handle);
  if (result != ESP_OK) { r.storageError = result; return false; }
  result = nvs_set_blob(handle, "binding", &stored, sizeof(stored));
  if (result == ESP_OK) result = nvs_commit(handle);
  DisplayConfig readback;
  size_t size = sizeof(readback);
  if (result == ESP_OK) result = nvs_get_blob(handle, "binding", &readback, &size);
  nvs_close(handle);
  if (result != ESP_OK || size != sizeof(readback) || !equal(stored, readback)) {
    r.storageError = result ? result : ESP_ERR_INVALID_STATE;
    return false;
  }
  r.config = stored;
  r.configLoaded = true;
  r.storageError = 0;
  return true;
}

void displayCommand(State &state, uint64_t now) {
  auto &r = state.radio;
  const DisplayCommand command = r.command;
  if (command == DisplayCommand::None) return;
  r.command = DisplayCommand::None;
  r.commandError = 0;
  if (command == DisplayCommand::Scan) {
    if (!displayRequestScan(state, now)) r.commandError = 201;
    return;
  }
  if (command == DisplayCommand::Brightness) {
    if (!brightnessConfig(r, true)) { r.commandError = 207; return; }
    if (!r.config.bound) return;
  }
  if (command == DisplayCommand::Test || command == DisplayCommand::SelfTest || command == DisplayCommand::Brightness) {
    if (!r.config.bound) { r.commandError = 204; return; }
    if (command == DisplayCommand::SelfTest) {
      if (!displaySelfTestAllowed(state, now)) { r.commandError = 205; return; }
      r.selfTestRequested = now + 30000;
      r.selfTestPackets = 0;
    }
    // Temporary user-requested connection. Only the separate SelfTest command
    // enables display-only demo packets; synthetic CAN is never generated.
    // Normal automatic connection still waits for live vehicle data.
    r.probeUntil = now + 120000;
    r.lastError = 0;
    r.nextScan = now;
    if (r.phase == RadioPhase::Idle) {
      __atomic_add_fetch(&r.epoch, 1u, __ATOMIC_ACQ_REL);
      r.connectSoon = true;
    }
    return;
  }
  DisplayConfig next = r.config;
  if (command == DisplayCommand::Bind) {
    if (r.manualScan || now > r.resultsExpire || r.commandGeneration != r.scanGeneration ||
        r.commandIndex >= r.candidateCount) { r.commandError = 202; return; }
    const auto &candidate = r.candidates[r.commandIndex];
    next.bound = 1;
    next.peer = candidate.peer;
    for (unsigned i = 0; i < sizeof(next.name); ++i) next.name[i] = candidate.name[i];
  } else if (command == DisplayCommand::Unbind) {
    next.bound = 0;
    next.peer = {};
    for (auto &c : next.name) c = 0;
  } else if (command == DisplayCommand::Timezone) {
    next.dialTimezone = r.commandTimezone;
  }
  if (!displaySave(state, next)) { r.commandError = 203; return; }
  if (command == DisplayCommand::Bind || command == DisplayCommand::Unbind) {
    radioYieldOwn(state, true);
    __atomic_add_fetch(&r.epoch, 1u, __ATOMIC_ACQ_REL);
    r.manualScan = false;
    r.connectSoon = next.bound;
    r.probeUntil = next.bound ? now + 120000 : 0;
    r.lastError = 0;
  }
}

}  // namespace xiaote::detail
