#include "../Xiaote.h"
#include "state.h"

#include <cstring>
#include <new>
#include "esp_heap_caps.h"

namespace xiaote::detail {
namespace {
State *active = nullptr;
}

State *instance() {
  return __atomic_load_n(&active, __ATOMIC_ACQUIRE);
}
}  // namespace xiaote::detail

namespace xiaote {

bool begin(OtherConnections otherConnections) {
  if (!otherConnections || detail::instance()) return false;
  void *memory = heap_caps_malloc(sizeof(detail::State), MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
  if (!memory) return false;
  auto *state = new (memory) detail::State{};
  state->otherConnections = otherConnections;
  state->canQueue = xQueueCreate(32, sizeof(detail::CanSample));
  if (state->canQueue && detail::radioPrepare(*state) &&
      xTaskCreate(detail::worker, "xiaote", 8192, state, 1, nullptr) == pdPASS) {
    __atomic_store_n(&detail::active, state, __ATOMIC_RELEASE);
    return true;
  }
  detail::radioCleanup(*state);
  if (state->canQueue) vQueueDelete(state->canQueue);
  state->~State();
  heap_caps_free(memory);
  return false;
}

bool observeCan(uint8_t bus, uint32_t id, const uint8_t *data, size_t length,
                bool extended, bool remote) {
  auto *state = detail::instance();
  if (!state || !data || bus >= xiaote_can::busCount || extended || remote ||
      length > 8 || id > 0x7ff) return false;
  // Ignore unrelated traffic without opening another CAN driver or queue reader.
  bool relevant = false;
  for (uint16_t source : xiaote_can::sourceId) {
    if (source == id) {
      relevant = true;
      break;
    }
  }
  if (!relevant) return false;
  detail::CanSample sample{};
  sample.atUs = esp_timer_get_time();
  sample.bus = bus;
  sample.id = id;
  sample.length = static_cast<uint8_t>(length);
  std::memcpy(sample.data, data, length);
  // Even a full queue means we have seen vehicle traffic. From this point
  // the bench exception must never allow a self-test without fresh Park data.
  __atomic_store_n(&state->observed, 1u, __ATOMIC_RELEASE);
  if (xQueueSend(state->canQueue, &sample, 0) == pdPASS) return true;
  __atomic_add_fetch(&state->dropped, 1u, __ATOMIC_RELAXED);
  return false;
}

}  // namespace xiaote
