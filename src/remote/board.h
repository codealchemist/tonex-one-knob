#pragma once

// Waveshare ESP32-S3-Touch-LCD-1.54 (the remote): ST7789 240x240 on SPI,
// CST816S touch on I2C, three buttons, a battery power latch. Pins from
// Waveshare's ESP-IDF BSP for the board.

#include <stdint.h>

namespace board {

constexpr int kScreenW = 240;
constexpr int kScreenH = 240;

enum class Button : uint8_t { None, BootShort, BootLong, PwrShort, PwrLong, PlusShort, PlusLong };

void init();  // power latch first, then screen (LVGL display) and touch (LVGL pointer)
void tick();  // LVGL timers and refresh; call often from loop()
void setBrightness(uint8_t percent);
Button pollButtons();
// Screen saver support. idleMs(): since the last touch or button press.
// While asleep (dimmed or dark) the press that wakes it only wakes it: the
// touch never reaches the screen, a button gives no event.
uint32_t idleMs();
void setAsleep(bool asleep);
void powerOff();
// Deep sleep: screen and touch off, the power latch held; PWR or PLUS wakes
// it (a restart). `wakeAfterS` > 0 also wakes it then (tests).
void deepSleep(uint32_t wakeAfterS = 0);
bool wokeFromSleep();  // this start is a wake from deepSleep()
bool usbHost();        // plugged into a computer (its console in use)

struct Battery {
  bool present;   // false: no battery (reads near 0 V), on USB power
  bool charging;  // the charger says so (only on USB)
  int mv;         // smoothed battery voltage
  int percent;    // 0-100, from a Li-ion discharge curve
};
// Sampled about once a second (call often, from loop); cheap to call.
Battery battery();
void screenshot();  // to the console, for tools/screenshot.py  // on battery: cuts the power latch

}  // namespace board
