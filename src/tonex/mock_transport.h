#pragma once

// Transport backed by the byte-level simulator (tonex/mock_device.h), with a
// few milliseconds of latency. Used in dev mode, when the USB-C port is
// plugged into a computer instead of the pedal.

#include <freertos/FreeRTOS.h>
#include <freertos/stream_buffer.h>

#include "tonex/mock_device.h"
#include "tonex/transport.h"

class MockTransport : public Transport {
 public:
  bool begin() override;
  uint32_t connectionId() const override { return connId_; }
  bool isConnected() const override { return connected_; }
  bool send(const uint8_t* data, size_t len) override;
  size_t read(uint8_t* out, size_t max, uint32_t waitMs) override;
  const char* name() const override { return "simulator"; }

  // Console helpers: unplug / replug the simulated pedal, turn a knob on it.
  void setConnected(bool c);
  void pedalKnob(int param, float value);

 private:
  tonex::MockDevice dev_;
  StreamBufferHandle_t rx_ = nullptr;
  SemaphoreHandle_t lock_ = nullptr;
  volatile bool connected_ = false;
  volatile uint32_t connId_ = 0;
};
