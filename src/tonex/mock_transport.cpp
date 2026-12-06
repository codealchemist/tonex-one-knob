#include "tonex/mock_transport.h"

#include <Arduino.h>
#include <esp_heap_caps.h>
#include <freertos/idf_additions.h>

bool MockTransport::begin() {
  rx_ = xStreamBufferCreateWithCaps(32768, 1, MALLOC_CAP_SPIRAM);  // internal RAM is for radios/DMA
  lock_ = xSemaphoreCreateMutex();
  setConnected(true);
  return true;
}

void MockTransport::setConnected(bool c) {
  if (c == connected_) return;
  xStreamBufferReset(rx_);
  connected_ = c;
  if (c) connId_++;
}

bool MockTransport::send(const uint8_t* data, size_t len) {
  if (!connected_) return false;
  xSemaphoreTake(lock_, portMAX_DELAY);
  auto replies = dev_.handle(data, len);
  xSemaphoreGive(lock_);
  delay(3);  // roughly a USB round trip
  for (auto& r : replies) xStreamBufferSend(rx_, r.data(), r.size(), pdMS_TO_TICKS(100));
  return true;
}

size_t MockTransport::read(uint8_t* out, size_t max, uint32_t waitMs) {
  return xStreamBufferReceive(rx_, out, max, pdMS_TO_TICKS(waitMs));
}

void MockTransport::pedalKnob(int param, float value) {
  xSemaphoreTake(lock_, portMAX_DELAY);
  dev_.setActiveParam(param, value);
  auto f = dev_.buildParamChanged(0x02, static_cast<uint8_t>(param), value);
  xSemaphoreGive(lock_);
  xStreamBufferSend(rx_, f.data(), f.size(), pdMS_TO_TICKS(100));
}
