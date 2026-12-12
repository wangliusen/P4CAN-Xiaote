#pragma once

#include <stddef.h>
#include <stdint.h>

class WebServer;

namespace xiaote {

// Call once during setup after NVS is initialized. The callback returns the
// number of BLE connections owned by the application (exclude this display).
// It is called on the worker task and must be thread-safe and non-blocking.
using OtherConnections = unsigned (*)();
bool begin(OtherConnections otherConnections);

// Call from a task after NimBLE initialization and before each stop/reset.
// The application owns NimBLE, including the controller and host task.
void onHostReady();
void beforeHostStop();

// Give the application priority for its own scan (false) or outgoing
// connection (true). Call from a task, never from a GAP callback.
void yieldBluetooth(bool disconnect);

// Copy a standard data frame into a bounded queue without waiting. Bus is
// zero-based (0..2). False means ignored or dropped. Task context only.
bool observeCan(uint8_t bus, uint32_t id, const uint8_t *data, size_t length,
                bool extended = false, bool remote = false);

// Register GET /api/xiaote and the seven POST commands. Authentication runs
// for every request, including status. The callback only decides access.
// Optional page must be a persistent, NUL-terminated UTF-8 HTML string.
using Authorize = bool (*)(WebServer &server);
bool registerWeb(WebServer &server, Authorize authorize, const char *page = nullptr);

}  // namespace xiaote
