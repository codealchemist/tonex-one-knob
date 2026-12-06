#include "log.h"

#include <Arduino.h>

namespace {
bool gUsb = true;
SemaphoreHandle_t gMutex = nullptr;
}  // namespace

void logInit() {
  gMutex = xSemaphoreCreateMutex();
  Serial0.begin(115200);  // UART0: header TXD (GPIO43) / RXD (GPIO44)
  Serial.begin(115200);   // USB-Serial/JTAG (ARDUINO_USB_CDC_ON_BOOT)
  Serial.setTxTimeoutMs(0);  // never block on a port nobody is reading
}

void logDetachUsb() { gUsb = false; }

void logRaw(const char* s) {
  if (gMutex) xSemaphoreTake(gMutex, portMAX_DELAY);
  Serial0.print(s);
  if (gUsb && Serial.isPlugged()) Serial.print(s);
  if (gMutex) xSemaphoreGive(gMutex);
}

void logBulk(const char* s) {
  if (gMutex) xSemaphoreTake(gMutex, portMAX_DELAY);
  if (gUsb && Serial.isPlugged()) {
    // Someone asked for this output: wait for the FIFO instead of dropping.
    Serial.setTxTimeoutMs(200);
    Serial.print(s);
    Serial.setTxTimeoutMs(0);
  } else {
    Serial0.print(s);
  }
  if (gMutex) xSemaphoreGive(gMutex);
}

void logf(const char* tag, const char* fmt, ...) {
  char buf[256];
  int n = snprintf(buf, sizeof buf, "%7lu [%s] ", static_cast<unsigned long>(millis()), tag);
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(buf + n, sizeof buf - n - 2, fmt, ap);
  va_end(ap);
  strncat(buf, "\n", sizeof buf - strlen(buf) - 1);
  logRaw(buf);
}
