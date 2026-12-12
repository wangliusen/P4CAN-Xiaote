#include "state.h"
#include "../Xiaote.h"
#include "esp_random.h"

namespace xiaote::detail {
uint64_t radioNow() { return uint64_t(esp_timer_get_time()) / 1000; }

bool radioPrepare(State &state) {
  auto &r = state.radio;
  r.events = xQueueCreate(16, sizeof(RadioEvent));
  r.mutex = xSemaphoreCreateRecursiveMutex();
  r.webToken = esp_random() | 1u;
  for (auto &context : r.contexts) context.owner = &state;
  return r.events && r.mutex;
}

void radioCleanup(State &state) {
  if (state.radio.events) vQueueDelete(state.radio.events);
  if (state.radio.mutex) vQueueDelete(state.radio.mutex);
}

static State *lockState() {
  State *s = instance();
  if (!s) return nullptr;
  return xSemaphoreTakeRecursive(s->radio.mutex, portMAX_DELAY) == pdTRUE ? s : nullptr;
}

static void unlock(State *state) {
  if (state) xSemaphoreGiveRecursive(state->radio.mutex);
}

bool radioOwnsHandle(const ble_addr_t &peer, uint16_t handle) {
  ble_gap_conn_desc connection{};
  if (ble_gap_conn_find(handle, &connection) != 0 || connection.role != BLE_GAP_ROLE_MASTER) return false;
  const auto matches = [&](const ble_addr_t &address) {
    if ((peer.type & 1) != (address.type & 1)) return false;
    for (unsigned i = 0; i < 6; ++i) if (peer.val[i] != address.val[i]) return false;
    return true;
  };
  return matches(connection.peer_ota_addr) || matches(connection.peer_id_addr);
}

void radioForgetHandle(State &state, uint16_t handle) {
  uint32_t expected = handle;
  __atomic_compare_exchange_n(&state.radio.ownHandle, &expected, uint32_t(BLE_HS_CONN_HANDLE_NONE),
                              false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE);
  for (auto &context : state.radio.contexts) {
    expected = handle;
    __atomic_compare_exchange_n(&context.handle, &expected, uint32_t(BLE_HS_CONN_HANDLE_NONE),
                                false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE);
  }
}

void radioYieldOwn(State &state, bool disconnect) {
  auto &r = state.radio;
  if (__atomic_load_n(&r.blocked, __ATOMIC_ACQUIRE) || !ble_hs_is_enabled()) return;
  if (__atomic_load_n(&r.scanActive, __ATOMIC_ACQUIRE)) {
    const int result = ble_gap_disc_cancel();
    if (result == 0 || result == BLE_HS_EALREADY)
      __atomic_store_n(&r.scanActive, 0u, __ATOMIC_RELEASE);
  }
  if (__atomic_load_n(&r.connecting, __ATOMIC_ACQUIRE)) ble_gap_conn_cancel();
  const uint64_t deadline = radioNow() + 1500;
  uint32_t terminating = BLE_HS_CONN_HANDLE_NONE;
  for (;;) {
    const uint32_t handle = __atomic_load_n(&r.ownHandle, __ATOMIC_ACQUIRE);
    if (disconnect && handle != BLE_HS_CONN_HANDLE_NONE && terminating != handle) {
      terminating = handle;
      if (!radioOwnsHandle(r.candidate, handle)) radioForgetHandle(state, handle);
      else {
        const int result = ble_gap_terminate(handle, 0x13);  // Remote user terminated.
        if (result == BLE_HS_ENOTCONN) radioForgetHandle(state, handle);
      }
    }
    if (!ble_gap_conn_active()) __atomic_store_n(&r.connecting, 0u, __ATOMIC_RELEASE);
    const bool pending = __atomic_load_n(&r.connecting, __ATOMIC_ACQUIRE) ||
                         __atomic_load_n(&r.scanActive, __ATOMIC_ACQUIRE);
    const bool linked = disconnect && __atomic_load_n(&r.ownHandle, __ATOMIC_ACQUIRE) != BLE_HS_CONN_HANDLE_NONE;
    if ((!pending && !linked) || radioNow() >= deadline) return;
    // Callbacks only post to our queue and update atomic fields; they never
    // take this mutex. Native requests have a bounded wait for our resources.
    vTaskDelay(pdMS_TO_TICKS(10));
  }
}

static void beginReset(State *state) {
  __atomic_store_n(&state->radio.blocked, 1u, __ATOMIC_RELEASE);
  __atomic_add_fetch(&state->radio.epoch, 1u, __ATOMIC_ACQ_REL);
}

static void endReset(State *state) {
  __atomic_store_n(&state->radio.ownHandle, uint32_t(BLE_HS_CONN_HANDLE_NONE), __ATOMIC_RELEASE);
  __atomic_store_n(&state->radio.scanActive, 0u, __ATOMIC_RELEASE);
  __atomic_store_n(&state->radio.connecting, 0u, __ATOMIC_RELEASE);
  // A new host has no pending callbacks from the previous host.
  for (auto &context : state->radio.contexts) {
    __atomic_store_n(&context.pendingGatt, 0u, __ATOMIC_RELEASE);
    __atomic_store_n(&context.handle, uint32_t(BLE_HS_CONN_HANDLE_NONE), __ATOMIC_RELEASE);
  }
  __atomic_store_n(&state->radio.blocked, 0u, __ATOMIC_RELEASE);
}

}  // namespace xiaote::detail

namespace xiaote {

void onHostReady() {
  auto *state = detail::lockState();
  if (!state) return;
  if (state->radio.blocked) detail::endReset(state);
  detail::unlock(state);
}

void beforeHostStop() {
  auto *state = detail::lockState();
  if (!state) return;
  detail::beginReset(state);
  detail::unlock(state);
}

void yieldBluetooth(bool disconnect) {
  auto *state = detail::lockState();
  if (!state) return;
  state->radio.holdUntil = detail::radioNow() + 30000;
  detail::radioYieldOwn(*state, disconnect);
  detail::unlock(state);
}

}  // namespace xiaote
