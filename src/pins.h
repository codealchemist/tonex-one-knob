#pragma once

// Waveshare ESP32-S3-LCD-1.47B. Every pin below is from Waveshare's
// schematic (ESP32-S3-LCD-1.47B_schematic_diagram.pdf) and demo code; see
// docs/HARDWARE.md for the header map.

#define BOARD_NAME "ESP32-S3-LCD-1.47B"

// ST7789 172x320 over SPI (write only).
#define PIN_LCD_MOSI 45
#define PIN_LCD_SCLK 40
#define PIN_LCD_CS 42
#define PIN_LCD_DC 41
#define PIN_LCD_RST 39
#define PIN_LCD_BL 46  // N-MOSFET low-side switch: high = on

#define PIN_RGB_LED 38  // WS2812B
#define PIN_BOOT 0      // BOOT button, active low, 10k pull-up on board
#define PIN_BAT_ADC 1   // battery divider (unused)
#define PIN_IMU_SDA 48  // QMI8658 (unused)
#define PIN_IMU_SCL 47

// USB-C: the S3's native USB on GPIO19 (D-) / GPIO20 (D+). USB-Serial/JTAG
// while a computer is attached, USB OTG host for the ToneX otherwise.

// KY-040 rotary encoder, all on the header's left row next to GND and 3V3:
//   left row: VBUS  GND  3V3  IO0  IO2  IO3  IO4  IO5  IO6
//                         ^+              SW   DT   CLK
// IO0 is BOOT and IO3 is a strapping pin, so neither is used.
#define PIN_ENC_CLK 6
#define PIN_ENC_DT 5
#define PIN_ENC_SW 4
