#pragma once
#include "freertos/semphr.h"
#include "host/ble_gap.h"
#include "host/ble_gatt.h"
#include "host/ble_hs.h"
#include "nimble/nimble_port.h"
#include "binding.h"

namespace xiaote::detail {
struct State;
struct RadioContext {
  State *owner = nullptr;
  uint32_t epoch = 0, pendingGatt = 0;
  uint32_t handle = BLE_HS_CONN_HANDLE_NONE;
  ble_addr_t peer{};
};
enum class RadioEventType : uint8_t { Advertisement, ScanDone, Connected, Disconnected,
                                    Mtu, Service, ServicesDone, Characteristic, CharacteristicsDone };
struct RadioEvent {
  uint32_t epoch = 0;
  RadioEventType type{};
  uint16_t handle = BLE_HS_CONN_HANDLE_NONE, status = 0, first = 0, last = 0, mtu = 0;
  ble_addr_t address{};
  int8_t rssi = -127;
  char name[32]{};
};
enum class RadioPhase : uint8_t { Idle, Scanning, Connecting, Mtu, Services, Characteristics, Streaming };

struct RadioState {
  QueueHandle_t events = nullptr;
  SemaphoreHandle_t mutex = nullptr;
  // Host functions are unsafe before NimBLE has initialized its context.
  // Only the host application can signal that initialization is complete.
  uint32_t epoch = 1, blocked = 1, ownHandle = BLE_HS_CONN_HANDLE_NONE;
  uint32_t scanActive = 0, connecting = 0, fault = 0;
  uint32_t workerEpoch = 0, contextIndex = 0;
  RadioContext contexts[2];
  RadioPhase phase = RadioPhase::Idle;
  uint64_t holdUntil = 0, nextScan = 0, deadline = 0, since = 0, lastPrimary = 0, lastSend = 0;
  ble_addr_t candidate{};
  bool hasCandidate = false;
  uint16_t serviceFirst = 0, serviceLast = 0, writeHandle = 0, mtu = 0;
  unsigned services = 0, characteristics = 0;
  uint32_t packets = 0, lastError = 0;
  uint32_t reports = 0;
  uint64_t probeUntil = 0;
  uint64_t selfTestRequested = 0, selfTestStarted = 0;
  uint32_t selfTestPackets = 0;
  bool selfTestDirty = false, speedTest = false;
  int16_t carSpeed = -1, sentLimit = -1;
  xiaote_can::LimitInfo limits;
  uint8_t limitKmh = 0;
  bool hadLiveData = false;
  xiaote_can::Scheduler scheduler;
  DisplayConfig config;
  BrightnessConfig brightness, commandBrightness;
  bool brightnessLoaded = false;
  uint8_t carBrightness = 0, targetBrightness = 100, appliedBrightness = 0;
  uint32_t brightnessError = 0;
  int16_t powerKw = xiaote_can::noMotorPower, powerBar = 0;
  bool configLoaded = false, manualScan = false, connectSoon = false, vehicleReady = false;
  DisplayCandidate candidates[8];
  uint8_t candidateCount = 0;
  DisplayCommand command = DisplayCommand::None;
  uint8_t commandIndex = 0;
  int8_t commandTimezone = 8;
  uint32_t scanGeneration = 0, commandGeneration = 0, commandError = 0, storageError = 0;
  uint64_t resultsExpire = 0;
  uint32_t webToken = 0;
};

bool radioPrepare(State &);
void radioCleanup(State &);
uint64_t radioNow();
void radioYieldOwn(State &, bool disconnect);
bool radioOwnsHandle(const ble_addr_t &, uint16_t);
void radioForgetHandle(State &, uint16_t);

}  // namespace xiaote::detail
