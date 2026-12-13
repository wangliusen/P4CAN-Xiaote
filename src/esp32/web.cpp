#include <WebServer.h>
#include "../Xiaote.h"
#include "state.h"

namespace xiaote::detail {
namespace {

String argument(WebServer &server, const char *name) {
  const int count = server.args();
  if (count < 0 || count > 16) return {};
  int index = -1;
  for (int i = 0; i < count; ++i) {
    if (server.argName(i) != name) continue;
    if (index >= 0) return {};  // Reject duplicate fields.
    index = i;
  }
  return index < 0 ? String() : server.arg(index);
}

struct Json {
  char text[2048];
  unsigned size = 0;
  bool full = false;
  void ch(char c) { if (size + 1 < sizeof(text)) text[size++] = c; else full = true; }
  void add(const char *s) { while (*s) ch(*s++); }
  void number(uint32_t value) {
    char digits[10]; unsigned n = 0;
    do { digits[n++] = char('0' + value % 10); value /= 10; } while (value);
    while (n) ch(digits[--n]);
  }
  void integer(int value) { if (value < 0) { ch('-'); value = -value; } number(value); }
  void string(const char *s) {
    ch('"');
    for (unsigned n = 0; s && *s && n < 32; ++s, ++n) {
      if (*s == '"' || *s == '\\') ch('\\');
      ch(static_cast<unsigned char>(*s) < 32 ? ' ' : *s);
    }
    ch('"');
  }
  void address(const ble_addr_t &peer) {
    constexpr char hex[] = "0123456789ABCDEF";
    ch('"');
    for (int i = 5; i >= 0; --i) {
      ch(hex[peer.val[i] >> 4]); ch(hex[peer.val[i] & 15]); if (i) ch(':');
    }
    ch('"');
  }
};

void reply(WebServer &s, int code, const char *text, unsigned length) {
  s.sendHeader("Cache-Control", "no-store");
  s.send_P(code, "application/json; charset=utf-8", text, length);
}
void error(WebServer &s, int code, const char *name) {
  Json j; j.add("{\"ok\":false,\"error\":"); j.string(name); j.ch('}');
  reply(s, code, j.text, j.size);
}
bool number(const String &input, uint32_t &result) {
  const char *text = input.c_str();
  if (input.isEmpty() || strlen(text) != input.length()) return false;
  uint32_t value = 0;
  for (unsigned n = 0; *text; ++text, ++n) {
    if (*text < '0' || *text > '9' || n >= 10 || value > (0xffffffffu - uint32_t(*text - '0')) / 10) return false;
    value = value * 10 + uint32_t(*text - '0');
  }
  result = value;
  return true;
}

void status(WebServer &server, State &state) {
  auto &r = state.radio;
  Json j;
  j.add("{\"ok\":true,\"version\":10,\"token\":"); j.number(r.webToken);
  j.add(",\"bound\":"); j.add(r.config.bound ? "true" : "false");
  j.add(",\"name\":"); j.string(r.config.name);
  j.add(",\"address\":"); j.address(r.config.peer);
  j.add(",\"timezone\":"); j.integer(r.config.dialTimezone);
  j.add(",\"autoBrightness\":"); j.number(r.brightness.automatic);
  j.add(",\"manualBrightness\":"); j.number(r.brightness.manual);
  j.add(",\"brightness\":"); j.number(r.targetBrightness);
  j.add(",\"carBrightness\":"); j.number(r.carBrightness);
  j.add(",\"appliedBrightness\":"); j.number(r.appliedBrightness);
  j.add(",\"brightnessError\":"); j.number(r.brightnessError);
  j.add(",\"powerKw\":");
  if (r.powerKw == xiaote_can::noMotorPower) j.add("null"); else j.integer(r.powerKw);
  j.add(",\"powerBar\":"); j.integer(r.powerBar);
  j.add(",\"speedTest\":"); j.number(r.speedTest && (r.selfTestStarted || r.selfTestRequested));
  j.add(",\"speedKmh\":"); j.integer(r.carSpeed);
  j.add(",\"limitKmh\":"); j.number(r.limitKmh);
  j.add(",\"limitSource\":"); j.number(r.limits.source);
  j.add(",\"sentLimitKmh\":"); j.integer(r.sentLimit);
  j.add(",\"limitInputs\":[");
  for (int i = 0; i < 3; ++i) {
    if (i) j.ch(',');
    j.integer(r.limits.inputs[i]);
  }
  j.ch(']');
  j.add(",\"phase\":"); j.number(unsigned(r.phase));
  j.add(",\"bluetooth\":");
  j.add(!r.blocked && ble_hs_is_enabled() && ble_hs_synced() ? "true" : "false");
  j.add(",\"vehicle\":"); j.add(r.vehicleReady ? "true" : "false");
  j.add(",\"scanning\":"); j.add(r.manualScan ? "true" : "false");
  j.add(",\"generation\":"); j.number(r.scanGeneration);
  j.add(",\"pending\":"); j.number(unsigned(r.command));
  j.add(",\"commandError\":"); j.number(r.commandError);
  j.add(",\"storageError\":"); j.number(r.storageError);
  j.add(",\"radioError\":"); j.number(r.lastError);
  j.add(",\"dropped\":"); j.number(__atomic_load_n(&state.dropped, __ATOMIC_RELAXED));
  j.add(",\"reports\":"); j.number(__atomic_load_n(&r.reports, __ATOMIC_RELAXED));
  j.add(",\"mtu\":"); j.number(r.mtu);
  j.add(",\"writeHandle\":"); j.number(r.writeHandle);
  j.add(",\"packets\":"); j.number(r.packets);
  j.add(",\"testing\":"); j.add(r.probeUntil > radioNow() ? "true" : "false");
  j.add(",\"selfTest\":"); j.add(r.selfTestStarted ? "true" : "false");
  j.add(",\"selfTestPending\":"); j.add(r.selfTestRequested ? "true" : "false");
  j.add(",\"selfTestAllowed\":"); j.add(displaySelfTestAllowed(state, radioNow()) ? "true" : "false");
  j.add(",\"selfTestPackets\":"); j.number(r.selfTestPackets);
  j.add(",\"resultsValid\":"); j.add(!r.manualScan && radioNow() <= r.resultsExpire ? "true" : "false");
  j.add(",\"devices\":[");
  for (unsigned i = 0; i < r.candidateCount; ++i) {
    const auto &c = r.candidates[i];
    if (i) j.ch(',');
    j.add("{\"id\":"); j.number(i);
    j.add(",\"name\":"); j.string(c.name);
    j.add(",\"address\":"); j.address(c.peer);
    j.add(",\"rssi\":"); j.integer(c.rssi); j.ch('}');
  }
  j.add("]}");
  xSemaphoreGiveRecursive(r.mutex);
  if (j.full) error(server, 500, "response-too-large");
  else reply(server, 200, j.text, j.size);
}

void dispatch(WebServer &server, DisplayCommand command, Authorize authorize, bool speedTest) {
  if (!authorize(server)) {
    error(server, 401, "auth-required");
    return;
  }
  const bool getStatus = command == DisplayCommand::None;
  if (server.method() != (getStatus ? HTTP_GET : HTTP_POST)) {
    error(server, 405, "method-not-allowed");
    return;
  }
  State *state = instance();
  if (!state) {
    error(server, 503, "module-unavailable");
    return;
  }
  auto &r = state->radio;
  if (xSemaphoreTakeRecursive(r.mutex, pdMS_TO_TICKS(20)) != pdTRUE) {
    error(server, 503, "busy"); return;
  }
  displayLoad(*state);
  if (getStatus) { status(server, *state); return; }
  uint32_t token = 0, index = 0, generation = 0, timezone = 0;
  uint32_t automatic = 0, brightness = 0;
  const char *failure = nullptr;
  int responseCode = 400;
  if (!number(argument(server, "token"), token) || token != r.webToken) {
    failure = "stale-page"; responseCode = 403;
  } else if (r.command != DisplayCommand::None || r.selfTestStarted || r.selfTestRequested) {
    failure = "busy"; responseCode = 409;
  } else if ((command == DisplayCommand::Scan || command == DisplayCommand::Test || command == DisplayCommand::SelfTest) &&
             (r.blocked || !ble_hs_is_enabled() || !ble_hs_synced())) {
    failure = "bluetooth-disabled"; responseCode = 409;
  } else if ((command == DisplayCommand::Test || command == DisplayCommand::SelfTest) && !r.config.bound) {
    failure = "not-bound"; responseCode = 409;
  } else if (command == DisplayCommand::SelfTest && !displaySelfTestAllowed(*state, radioNow())) {
    failure = "park-required"; responseCode = 409;
  } else if (command == DisplayCommand::Bind &&
             (!number(argument(server, "id"), index) || index >= r.candidateCount ||
              !number(argument(server, "generation"), generation) ||
              generation != r.scanGeneration || r.manualScan || radioNow() > r.resultsExpire)) {
    failure = "scan-again"; responseCode = 409;
  } else if (command == DisplayCommand::Brightness) {
    if (!number(argument(server, "auto"), automatic) || automatic > 1 ||
        !number(argument(server, "brightness"), brightness) || brightness < 5 || brightness > 100)
      failure = "invalid-brightness";
    else r.commandBrightness = {1, uint8_t(automatic), uint8_t(brightness), 0};
  } else if (command == DisplayCommand::Timezone) {
    const String value = argument(server, "timezone");
    const bool negative = value.startsWith("-");
    if (!number(negative ? value.substring(1) : value, timezone) || timezone > 12)
      failure = "invalid-timezone";
    else r.commandTimezone = negative ? -int(timezone) : int(timezone);
  }
  if (!failure) {
    // Both demos go through the same binding, busy and stationary checks.
    if (command == DisplayCommand::SelfTest) r.speedTest = speedTest;
    r.commandIndex = index; r.commandGeneration = generation;
    r.commandError = 0; r.command = command;
  }
  xSemaphoreGiveRecursive(r.mutex);
  if (failure) error(server, responseCode, failure);
  else {
    constexpr char accepted[] = "{\"ok\":true,\"pending\":true}";
    reply(server, 202, accepted, sizeof(accepted)-1);
  }
}

}  // namespace
}  // namespace xiaote::detail

namespace xiaote {

bool registerWeb(WebServer &server, Authorize authorize, const char *page) {
  if (!authorize || !detail::instance()) return false;
  using detail::DisplayCommand;
  const auto route = [&](const char *path, DisplayCommand command, bool speedTest = false) {
    server.on(path, HTTP_ANY, [&server, command, authorize, speedTest]() {
      detail::dispatch(server, command, authorize, speedTest);
    });
  };
  route("/api/xiaote", DisplayCommand::None);
  route("/api/xiaote/scan", DisplayCommand::Scan);
  route("/api/xiaote/bind", DisplayCommand::Bind);
  route("/api/xiaote/unbind", DisplayCommand::Unbind);
  route("/api/xiaote/timezone", DisplayCommand::Timezone);
  route("/api/xiaote/test", DisplayCommand::Test);
  route("/api/xiaote/selftest", DisplayCommand::SelfTest);
  route("/api/xiaote/speedtest", DisplayCommand::SelfTest, true);
  route("/api/xiaote/brightness", DisplayCommand::Brightness);

  if (page) {
    server.on("/xiaote", HTTP_GET, [&server, authorize, page]() {
      if (!authorize(server)) {
        detail::error(server, 401, "auth-required");
        return;
      }
      server.sendHeader("Cache-Control", "no-store");
      server.send_P(200, "text/html; charset=utf-8", page);
    });
  }
  return true;
}

}  // namespace xiaote
