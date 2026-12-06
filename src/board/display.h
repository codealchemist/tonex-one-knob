#pragma once

// ST7789 172x320 panel used in landscape (320x172) through ESP-IDF's esp_lcd
// driver, with LVGL 9 on top. Backlight is PWM.

#include <stdint.h>

constexpr int kScreenW = 320;
constexpr int kScreenH = 172;

// Colour handling, for panels that differ from Waveshare's reference: a
// bit set = that step is changed from the default. 0 is the board default.
constexpr uint8_t kColorNoInvert = 1;    // panel inversion off
constexpr uint8_t kColorSwapRB = 2;      // red and blue swapped
constexpr uint8_t kColorByteSwap = 4;    // pixels sent big-endian
constexpr uint8_t kColorModeCount = 8;

void displayInit(bool flipped, uint8_t colorMode);
void displaySetColorMode(uint8_t mode);
void displaySetFlipped(bool flipped);
void displaySetBrightness(uint8_t percent);  // 0..100
// Runs LVGL timers; call from the UI loop.
void displayTick();
// Writes the current screen to the log console as base64 RGB565 between
// "SCREENSHOT BEGIN w h" / "SCREENSHOT END" lines (tools/screenshot.py).
void displayScreenshot();
