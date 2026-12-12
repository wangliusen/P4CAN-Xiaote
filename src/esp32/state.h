#pragma once
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "esp_timer.h"
#include "../xiaote_can/send.h"
#include "radio_types.h"

namespace xiaote::detail {
struct CanSample {
  int64_t atUs;
  uint32_t id;
  uint8_t data[8];
  uint8_t bus, length;
};

struct State {
  QueueHandle_t canQueue = nullptr;
  xiaote_can::Store samples;
  uint32_t observed = 0, dropped = 0;
  RadioState radio;
  unsigned (*otherConnections)() = nullptr;
};

State *instance();
void worker(void *argument);

}  // namespace xiaote::detail
