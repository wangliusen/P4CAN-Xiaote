#include "state.h"

namespace xiaote::detail {
namespace {
constexpr uint8_t serviceUuid[] = {2,0,0x12,0xac,0x42,2,6,0xa5,0xee,0x11,0xc1,0xbc,0x7c,0xb8,0xc5,0x3f};
constexpr uint8_t writeUuid[] = {2,0,0x12,0xac,0x42,2,6,0xa5,0xee,0x11,0xc1,0xbc,0xa0,0xb4,0xc5,0x3f};

bool sameUuid(const ble_uuid_any_t &uuid, const uint8_t *expected) {
  if (uuid.u.type != BLE_UUID_TYPE_128) return false;
  for (unsigned i = 0; i < 16; ++i) if (uuid.u128.value[i] != expected[i]) return false;
  return true;
}

bool sameAddress(const ble_addr_t &a, const ble_addr_t &b) {
  if (a.type != b.type) return false;
  for (unsigned i = 0; i < 6; ++i) if (a.val[i] != b.val[i]) return false;
  return true;
}

bool advertisedDisplay(const uint8_t *data, unsigned length, char (&out)[32]) {
  constexpr char prefix[] = "XiaoteScreen_";
  for (unsigned at = 0; data && at < length;) {
    const unsigned size = data[at];
    if (!size || at + size >= length) break;
    if (data[at + 1] == 9 && size >= sizeof(prefix) + 1 && size <= 32) {
      const uint8_t *name = data + at + 2;
      bool good = true;
      for (unsigned j = 0; j < sizeof(prefix) - 1; ++j)
        if (name[j] != uint8_t(prefix[j])) good = false;
      for (unsigned j = sizeof(prefix) - 1; j < size - 1; ++j) {
        const char c = name[j];
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
              (c >= '0' && c <= '9') || c == '-' || c == '_')) good = false;
      }
      if (good) {
        for (unsigned j = 0; j < size - 1; ++j) out[j] = char(name[j]);
        out[size - 1] = 0;
        return true;
      }
    }
    at += size + 1;
  }
  return false;
}

bool current(const RadioContext &context) {
  return context.epoch == __atomic_load_n(&context.owner->radio.epoch, __ATOMIC_ACQUIRE);
}

void post(RadioContext &context, RadioEvent event) {
  if (!current(context)) return;
  event.epoch = context.epoch;
  auto &r = context.owner->radio;
  if (xQueueSend(r.events, &event, 0) != pdPASS)
    __atomic_store_n(&r.fault, 1u, __ATOMIC_RELEASE);
}

int gapCallback(ble_gap_event *event, void *argument) {
  auto &context = *static_cast<RadioContext *>(argument);
  auto &r = context.owner->radio;
  RadioEvent out;
  switch (event->type) {
    case BLE_GAP_EVENT_DISC:
      if (current(context)) __atomic_add_fetch(&r.reports, 1u, __ATOMIC_RELAXED);
      if (!advertisedDisplay(event->disc.data, event->disc.length_data, out.name)) return 0;
      out.type = RadioEventType::Advertisement;
      out.address = event->disc.addr;
      out.rssi = event->disc.rssi;
      break;
    case BLE_GAP_EVENT_DISC_COMPLETE:
      if (current(context)) __atomic_store_n(&r.scanActive, 0u, __ATOMIC_RELEASE);
      out.type = RadioEventType::ScanDone;
      out.status = event->disc_complete.reason;
      break;
    case BLE_GAP_EVENT_CONNECT:
      out.type = RadioEventType::Connected;
      out.handle = event->connect.conn_handle;
      out.status = event->connect.status;
      if (out.status == 0) {
        __atomic_store_n(&context.handle, uint32_t(out.handle), __ATOMIC_RELEASE);
        if (current(context)) __atomic_store_n(&r.ownHandle, uint32_t(out.handle), __ATOMIC_RELEASE);
      }
      if (current(context)) __atomic_store_n(&r.connecting, 0u, __ATOMIC_RELEASE);
      break;
    case BLE_GAP_EVENT_DISCONNECT:
      out.type = RadioEventType::Disconnected;
      out.handle = event->disconnect.conn.conn_handle;
      out.status = event->disconnect.reason;
      __atomic_store_n(&context.handle, uint32_t(BLE_HS_CONN_HANDLE_NONE), __ATOMIC_RELEASE);
      if (current(context)) {
        __atomic_store_n(&r.ownHandle, uint32_t(BLE_HS_CONN_HANDLE_NONE), __ATOMIC_RELEASE);
        __atomic_store_n(&r.connecting, 0u, __ATOMIC_RELEASE);
      }
      break;
    case BLE_GAP_EVENT_MTU:
      if (event->mtu.channel_id != 4) return 0;  // ATT fixed channel only.
      out.type = RadioEventType::Mtu;
      out.handle = event->mtu.conn_handle;
      out.mtu = event->mtu.value;
      break;
    default: return 0;
  }
  post(context, out);
  return 0;
}

void finishGatt(RadioContext &context) {
  // Every initiated procedure owns one reference until its terminal callback.
  uint32_t pending = __atomic_load_n(&context.pendingGatt, __ATOMIC_ACQUIRE);
  while (pending && !__atomic_compare_exchange_n(&context.pendingGatt, &pending, pending - 1,
                                                  false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {}
}

int mtuCallback(uint16_t handle, const ble_gatt_error *error, uint16_t mtu, void *argument) {
  auto &context = *static_cast<RadioContext *>(argument);
  finishGatt(context);
  RadioEvent out;
  out.type = RadioEventType::Mtu; out.handle = handle;
  out.status = error->status; out.mtu = mtu;
  post(context, out);
  return 0;
}

int serviceCallback(uint16_t handle, const ble_gatt_error *error, const ble_gatt_svc *service, void *argument) {
  auto &context = *static_cast<RadioContext *>(argument);
  RadioEvent out;
  out.handle = handle; out.status = error->status;
  if (error->status || !service) {
    finishGatt(context); out.type = RadioEventType::ServicesDone;
  } else {
    if (!sameUuid(service->uuid, serviceUuid)) return 0;
    out.type = RadioEventType::Service;
    out.first = service->start_handle; out.last = service->end_handle;
  }
  post(context, out);
  return 0;
}

int characteristicCallback(uint16_t handle, const ble_gatt_error *error, const ble_gatt_chr *chr, void *argument) {
  auto &context = *static_cast<RadioContext *>(argument);
  RadioEvent out;
  out.handle = handle; out.status = error->status;
  if (error->status || !chr) {
    finishGatt(context); out.type = RadioEventType::CharacteristicsDone;
  } else {
    if (!sameUuid(chr->uuid, writeUuid) || !(chr->properties & BLE_GATT_CHR_PROP_WRITE_NO_RSP)) return 0;
    out.type = RadioEventType::Characteristic; out.first = chr->val_handle;
  }
  post(context, out);
  return 0;
}

// The host counts its own active links, excluding the dial. Reserve a slot
// for the phone on the three-connection P4 configuration.
bool hostBusy(const State &state) {
  return state.otherConnections() >= 2;
}

void idle(RadioState &r, uint64_t now) {
  r.phase = RadioPhase::Idle;
  r.nextScan = now + 10000;
  r.hasCandidate = r.hadLiveData = false;
  r.services = r.characteristics = 0;
  r.serviceFirst = r.serviceLast = r.writeHandle = r.mtu = 0;
  r.scheduler = {};
  r.manualScan = false;
  r.selfTestStarted = 0;
  r.appliedBrightness = 0;
  r.powerBar = 0;
}

void fail(State &state, unsigned error) {
  state.radio.lastError = error;
  state.radio.selfTestRequested = 0;
  radioYieldOwn(state, true);
  idle(state.radio, radioNow());
}

RadioContext &activeContext(RadioState &r) { return r.contexts[r.contextIndex]; }

bool startScan(State &state, uint64_t now, bool manual) {
  auto &r = state.radio;
  unsigned slot = (r.contextIndex + 1) % 2;
  const auto busy = [&](unsigned at) {
    return __atomic_load_n(&r.contexts[at].pendingGatt, __ATOMIC_ACQUIRE) ||
           __atomic_load_n(&r.contexts[at].handle, __ATOMIC_ACQUIRE) != BLE_HS_CONN_HANDLE_NONE;
  };
  if (busy(slot)) slot = (slot + 1) % 2;
  if (busy(slot)) return false;
  r.contextIndex = slot;
  r.workerEpoch = __atomic_add_fetch(&r.epoch, 1u, __ATOMIC_ACQ_REL);
  activeContext(r).epoch = r.workerEpoch;
  r.hasCandidate = false;
  r.manualScan = manual;
  if (manual) {
    ++r.scanGeneration;
    r.candidateCount = 0;
    r.resultsExpire = 0;
    __atomic_store_n(&r.reports, 0u, __ATOMIC_RELAXED);
    r.lastError = 0;
  }
  r.phase = RadioPhase::Scanning;
  r.deadline = now + (manual ? 11000 : 7000);
  ble_gap_disc_params params{};
  // The old 15 ms / 160 ms window frequently missed the dial on the bench.
  // A bounded 50% active scan also gives scan responses carrying its name
  // more opportunities while leaving airtime for the original Wi-Fi/phone.
  params.itvl = 96; params.window = 48; params.filter_duplicates = 1;
  __atomic_store_n(&r.scanActive, 1u, __ATOMIC_RELEASE);
  const int result = ble_gap_disc(BLE_OWN_ADDR_PUBLIC, manual ? 8000 : 4000,
                                          &params, gapCallback, &activeContext(r));
  if (result) {
    __atomic_store_n(&r.scanActive, 0u, __ATOMIC_RELEASE);
    fail(state, result);
  }
  return result == 0;
}

bool beginProcedure(RadioContext &context, int result) {
  if (result) { finishGatt(context); return false; }
  return true;
}

void startServices(State &state, uint64_t now) {
  auto &r = state.radio;
  auto &context = activeContext(r);
  r.phase = RadioPhase::Services; r.deadline = now + 10000;
  __atomic_add_fetch(&context.pendingGatt, 1u, __ATOMIC_ACQ_REL);
  if (!beginProcedure(context, ble_gattc_disc_all_svcs(r.ownHandle, serviceCallback, &context)))
    fail(state, 101);
}

void process(State &state, const RadioEvent &event, uint64_t now) {
  auto &r = state.radio;
  if (event.epoch != r.workerEpoch) return;
  if (event.type == RadioEventType::Disconnected) {
    r.selfTestRequested = 0;
    idle(r, now); return;
  }
  if (event.type == RadioEventType::Advertisement && r.phase == RadioPhase::Scanning) {
    if (r.manualScan) {
      unsigned index = 0;
      while (index < r.candidateCount && !sameAddress(r.candidates[index].peer, event.address)) ++index;
      if (index >= 8) return;
      if (index == r.candidateCount) ++r.candidateCount;
      auto &candidate = r.candidates[index];
      candidate.peer = event.address;
      candidate.rssi = event.rssi;
      for (unsigned i = 0; i < sizeof(candidate.name); ++i) candidate.name[i] = event.name[i];
    } else if (r.config.bound && sameAddress(r.config.peer, event.address)) {
      r.candidate = event.address;
      r.hasCandidate = true;
    }
  } else if (event.type == RadioEventType::ScanDone && r.phase == RadioPhase::Scanning) {
    if (r.manualScan) {
      r.resultsExpire = event.status ? 0 : now + 60000;
      if (event.status) r.commandError = 201;
      idle(r, now);
      return;
    }
    if (event.status || !r.hasCandidate || now < r.holdUntil || hostBusy(state)) {
      idle(r, now); return;
    }
    r.phase = RadioPhase::Connecting; r.deadline = now + 7000;
    ble_gap_conn_params params{};
    params.scan_itvl = 64; params.scan_window = 16;
    params.itvl_min = 24; params.itvl_max = 40; params.supervision_timeout = 500;
    activeContext(r).peer = r.candidate;
    __atomic_store_n(&r.connecting, 1u, __ATOMIC_RELEASE);
    const int result = ble_gap_connect(BLE_OWN_ADDR_PUBLIC, &r.candidate, 5000,
                                                &params, gapCallback, &activeContext(r));
    if (result) {
      __atomic_store_n(&r.connecting, 0u, __ATOMIC_RELEASE);
      fail(state, result);
    }
  } else if (event.type == RadioEventType::Connected) {
    if (event.status) { fail(state, event.status); return; }
    if (r.phase != RadioPhase::Connecting || now < r.holdUntil) { fail(state, 112); return; }
    r.since = now + 1; r.lastPrimary = now;
    r.phase = RadioPhase::Mtu; r.deadline = now + 5000;
    auto &context = activeContext(r);
    __atomic_add_fetch(&context.pendingGatt, 1u, __ATOMIC_ACQ_REL);
    const int result = ble_gattc_exchange_mtu(event.handle, mtuCallback, &context);
    if (!beginProcedure(context, result) && result != BLE_HS_EALREADY) fail(state, result);
  } else if (event.handle != __atomic_load_n(&r.ownHandle, __ATOMIC_ACQUIRE)) {
    return;
  } else if (event.type == RadioEventType::Mtu && r.phase == RadioPhase::Mtu) {
    if (event.status || event.mtu < xiaote_display::minWriteMtu) { fail(state, 102); return; }
    r.mtu = event.mtu; startServices(state, now);
  } else if (event.type == RadioEventType::Service && r.phase == RadioPhase::Services) {
    ++r.services; r.serviceFirst = event.first; r.serviceLast = event.last;
  } else if (event.type == RadioEventType::ServicesDone && r.phase == RadioPhase::Services) {
    if ((event.status && event.status != BLE_HS_EDONE) || r.services != 1 ||
        !r.serviceFirst || r.serviceLast < r.serviceFirst) { fail(state, 103); return; }
    r.phase = RadioPhase::Characteristics; r.deadline = now + 10000;
    auto &context = activeContext(r);
    __atomic_add_fetch(&context.pendingGatt, 1u, __ATOMIC_ACQ_REL);
    if (!beginProcedure(context, ble_gattc_disc_all_chrs(event.handle, r.serviceFirst, r.serviceLast,
                                                       characteristicCallback, &context))) fail(state, 104);
  } else if (event.type == RadioEventType::Characteristic && r.phase == RadioPhase::Characteristics) {
    ++r.characteristics; r.writeHandle = event.first;
  } else if (event.type == RadioEventType::CharacteristicsDone && r.phase == RadioPhase::Characteristics) {
    if ((event.status && event.status != BLE_HS_EDONE) || r.characteristics != 1 ||
        r.writeHandle < r.serviceFirst || r.writeHandle > r.serviceLast) { fail(state, 105); return; }
    r.phase = RadioPhase::Streaming;
    r.lastSend = 0; r.scheduler = {};
  }
}

bool writeDisplay(State &state, const uint8_t *data, size_t length) {
  auto &r = state.radio;
  const uint32_t handle = __atomic_load_n(&r.ownHandle, __ATOMIC_ACQUIRE);
  if (handle == BLE_HS_CONN_HANDLE_NONE || length + 3 > r.mtu) return false;
  if (!radioOwnsHandle(r.candidate, handle)) { radioForgetHandle(state, handle); return false; }
  if (ble_gattc_write_no_rsp_flat(handle, r.writeHandle, data, length)) return false;
  if (length == 25 && data[2] == 0xa3) r.appliedBrightness = data[16];
  // Expose only the last A1 value successfully submitted to BLE.
  if (length == 21 && data[2] == 0xa1)
    r.powerBar = int16_t((unsigned(data[8]) << 8) | data[9]);
  ++r.packets;
  return true;
}

bool demoFrame(State &state, unsigned elapsed, bool clear) {
  xiaote_can::Packets p;
  if (clear) {
    p.status[6] = 1; // Park/clock screen; remove every simulated indicator.
  } else {
    const unsigned speed = (elapsed <= 3000 ? elapsed : 6000 - elapsed) * 120 / 3000;
    xiaote_can::storeBE(p.speed + 6, 2, speed);
    // Synthetic positive drive followed by negative regen, display only.
    xiaote_can::encodePower(p, elapsed < 3000 ? int(speed) * 2 : -int(speed));
    xiaote_can::storeBE(p.battery + 6, 4, 88888);
    xiaote_can::storeBE(p.battery + 10, 2, 888);
    p.battery[13] = 88;
    p.status[6] = 4;
    p.status[7] |= 15;
    p.status[8] |= 0xe3;
    p.status[9] |= 1;
    p.status[10] |= 0x20;
    p.status[11] |= 3 | (elapsed < 3000 ? 4 : 0); // Stock AP/reminder icons are exclusive.
    p.status[13] |= 1;
    p.status[14] = 60;
    p.status[15] = 25;
  }
  xiaote_display::seal(p.battery);
  xiaote_display::seal(p.speed);
  p.status[16] = state.radio.targetBrightness;
  xiaote_display::seal(p.status);
  // Clock is deliberately untouched. Synthetic values never enter Store or CAN.
  if (!writeDisplay(state, p.battery, sizeof(p.battery)) ||
      !writeDisplay(state, p.speed, sizeof(p.speed)) ||
      !writeDisplay(state, p.status, sizeof(p.status))) return false;
  if (!clear) state.radio.selfTestPackets += 3;
  return true;
}

void tick(State &state, uint64_t now) {
  auto &r = state.radio;
  const auto currentView = xiaote_can::select(state.samples, now);
  r.vehicleReady = currentView.ready();
  r.powerKw = xiaote_can::motorPowerKw(currentView);
  const uint32_t epoch = __atomic_load_n(&r.epoch, __ATOMIC_ACQUIRE);
  if (r.workerEpoch != epoch) {
    r.workerEpoch = epoch;
    idle(r, now);
    if (r.connectSoon) { r.nextScan = now; r.connectSoon = false; }
  }
  if (__atomic_load_n(&r.blocked, __ATOMIC_ACQUIRE) || !ble_hs_is_enabled() || !ble_hs_synced()) return;
  if (!displayLoad(state)) return;
  const auto &brightness = currentView.fields[xiaote_can::Brightness].sample;
  r.carBrightness = brightness.valid ? xiaote_can::clampBrightness(brightness.value) : 0;
  r.targetBrightness = r.brightness.automatic && r.carBrightness ? r.carBrightness : r.brightness.manual;
  // A late successful callback from an aborted attempt must not leak a slot.
  for (auto &context : r.contexts) {
    const uint32_t handle = __atomic_load_n(&context.handle, __ATOMIC_ACQUIRE);
    if (context.epoch != epoch && handle != BLE_HS_CONN_HANDLE_NONE) {
      if (radioOwnsHandle(context.peer, handle)) ble_gap_terminate(handle, 0x13);
      else radioForgetHandle(state, handle);
    }
  }
  RadioEvent event;
  for (unsigned n = 0; n < 16 && xQueueReceive(r.events, &event, 0) == pdPASS; ++n)
    process(state, event, now);
  if (__atomic_exchange_n(&r.fault, 0u, __ATOMIC_ACQ_REL)) { fail(state, 106); return; }
  if (r.selfTestRequested && (now >= r.selfTestRequested || !displaySelfTestAllowed(state, now))) {
    r.commandError = now >= r.selfTestRequested ? 206 : 205;
    r.selfTestRequested = 0;
  }
  if (r.phase != RadioPhase::Idle && r.phase != RadioPhase::Streaming && now >= r.deadline) {
    fail(state, 107); return;
  }
  if (r.phase == RadioPhase::Idle) {
    if (!r.config.bound || now < r.nextScan || now < r.holdUntil || ble_gap_disc_active() || ble_gap_conn_active() ||
        r.ownHandle != BLE_HS_CONN_HANDLE_NONE || hostBusy(state)) return;
    if (!r.vehicleReady && now >= r.probeUntil) return;
    startScan(state, now, false);
  } else if (r.phase == RadioPhase::Streaming) {
    if (hostBusy(state) || r.ownHandle == BLE_HS_CONN_HANDLE_NONE) { fail(state, 108); return; }
    if (now - r.lastSend < 200) return;
    auto view = xiaote_can::select(state.samples, now, 0, r.since);
    if (r.selfTestRequested) {
      r.selfTestRequested = 0;
      r.selfTestStarted = now;
      r.selfTestDirty = true;
    }
    if (r.selfTestStarted && now - r.selfTestStarted < 6000 && displaySelfTestAllowed(state, now)) {
      r.lastSend = now;
      if (!demoFrame(state, unsigned(now - r.selfTestStarted), false)) fail(state, 111);
      return;
    }
    if (r.selfTestDirty) {
      r.selfTestStarted = 0;
      r.scheduler = {};
      r.hadLiveData = false;
      r.lastPrimary = now;
      // Fresh vehicle packets immediately overwrite the demo; on the bench
      // first clear virtual gauges/warnings and return the dial to Park.
      if (!view.ready()) {
        if (!demoFrame(state, 0, true)) { fail(state, 111); return; }
        r.selfTestDirty = false;
      }
    }
    if (r.hadLiveData && !view.ready()) { fail(state, 109); return; }
    if (view.ready()) { r.hadLiveData = true; r.lastPrimary = now; }
    else if (now >= r.probeUntil && now - r.lastPrimary >= 30000) { fail(state, 110); return; }
    r.lastSend = now;
    // A USB-only connection may update the backlight with a neutral Park
    // status. After any CAN traffic, wait for valid vehicle status instead.
    if (!__atomic_load_n(&state.observed, __ATOMIC_RELAXED) && r.appliedBrightness != r.targetBrightness) {
      xiaote_can::Packets p;
      p.status[6] = 1;
      p.status[16] = r.targetBrightness;
      xiaote_display::seal(p.status);
      if (!writeDisplay(state, p.status, sizeof(p.status))) { fail(state, 111); return; }
    }
    view.fields[xiaote_can::Brightness].sample = {r.targetBrightness, now, true, true};
    const bool sent = xiaote_can::sendTick(view, now, r.scheduler,
      [&](xiaote_can::Group, uint8_t *data, size_t length) {
        return writeDisplay(state, data, length);
      }, int8_t(8 - r.config.dialTimezone));
    if (!sent) fail(state, 111);
    else r.selfTestDirty = false;
  }
}
}  // namespace

bool displaySelfTestAllowed(const State &state, uint64_t now) {
  const auto view = xiaote_can::select(state.samples, now);
  const auto &speed = view.fields[xiaote_can::Speed].sample;
  const auto &gear = view.fields[xiaote_can::Gear].sample;
  if ((speed.valid && speed.value != 0) || (gear.valid && gear.value != 1)) return false;
  // No observed vehicle traffic permits USB bench use. Once traffic has been
  // observed, fresh Park and zero-speed signals are required, including on
  // every running test tick; stale/partial vehicle data cannot permit a demo.
  return !__atomic_load_n(&state.observed, __ATOMIC_RELAXED) || (speed.valid && gear.valid);
}

bool displayRequestScan(State &state, uint64_t now) {
  auto &r = state.radio;
  if (__atomic_load_n(&r.blocked, __ATOMIC_ACQUIRE) || !ble_hs_is_enabled() || !ble_hs_synced() ||
      now < r.holdUntil ||
      (ble_gap_disc_active() && !r.scanActive) || (ble_gap_conn_active() && !r.connecting)) return false;
  radioYieldOwn(state, true);
  if (r.ownHandle != BLE_HS_CONN_HANDLE_NONE || r.connecting || r.scanActive || hostBusy(state)) return false;
  idle(r, now);
  return startScan(state, now, true);
}

void worker(void *argument) {
  auto &state = *static_cast<State *>(argument);
  for (;;) {
    if (xSemaphoreTakeRecursive(state.radio.mutex, pdMS_TO_TICKS(20)) == pdTRUE) {
      // The status endpoint also reads these samples to gate the self-test.
      CanSample sample;
      for (unsigned n = 0; n < 32 && xQueueReceive(state.canQueue, &sample, 0) == pdPASS; ++n) {
        xiaote_can::decode(state.samples, sample.bus, sample.id, sample.data, sample.length,
                           false, false, uint64_t(sample.atUs) / 1000);
      }
      displayCommand(state, radioNow());
      tick(state, radioNow());
      xSemaphoreGiveRecursive(state.radio.mutex);
    }
    vTaskDelay(pdMS_TO_TICKS(20));
  }
}

}  // namespace xiaote::detail
