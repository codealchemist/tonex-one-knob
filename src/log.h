#pragma once

// Logging to both consoles: the USB-C port's USB-Serial/JTAG while a
// computer is attached (dev mode), and UART0 on the header's TXD pin
// (GPIO43, 115200) always — the only console once the port is a USB host.

#include <stdarg.h>

void logInit();
// Stop writing to USB-Serial/JTAG: called before the PHY switches to host.
void logDetachUsb();
void logf(const char* tag, const char* fmt, ...) __attribute__((format(printf, 2, 3)));
void logRaw(const char* s);
// Bulk output (screenshots): USB only while a computer is attached, else UART.
void logBulk(const char* s);
