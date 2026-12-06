#pragma once

// Byte pipe to the pedal: the real one over USB host, or the simulator.

#include <stddef.h>
#include <stdint.h>

class Transport {
 public:
  virtual ~Transport() = default;
  virtual bool begin() = 0;
  // Increments every time a pedal is (re)connected; 0 = never.
  virtual uint32_t connectionId() const = 0;
  virtual bool isConnected() const = 0;
  virtual bool send(const uint8_t* data, size_t len) = 0;
  // Copies up to `max` received bytes, waiting at most `waitMs` for some.
  virtual size_t read(uint8_t* out, size_t max, uint32_t waitMs) = 0;
  virtual const char* name() const = 0;
};
