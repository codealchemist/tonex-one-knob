#pragma once

// USB host side of the ToneX One's CDC-ACM control port, written directly
// on ESP-IDF's USB Host Library (no CDC class driver component needed).
//
// Starting this switches the S3's USB PHY from USB-Serial/JTAG to the OTG
// controller: the computer serial port on the USB-C connector goes away
// until reset (flash with BOOT held — see README).

#include "tonex/transport.h"

class UsbTransport : public Transport {
 public:
  bool begin() override;
  uint32_t connectionId() const override;
  bool isConnected() const override;
  bool send(const uint8_t* data, size_t len) override;
  size_t read(uint8_t* out, size_t max, uint32_t waitMs) override;
  const char* name() const override { return "usb-host"; }
  // Last thing that happened on the bus, for the UI ("No device", "Unsupported device 1234:5678", ...)
  static const char* status();
};
