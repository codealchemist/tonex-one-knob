#include "remote/board.h"

#include <Arduino.h>
#include <Wire.h>
#include <esp_heap_caps.h>
#include <esp_lcd_panel_io.h>
#include <esp_lcd_panel_ops.h>
#include <esp_lcd_panel_st7789.h>
#include <driver/gpio.h>
#include <driver/rtc_io.h>
#include <driver/spi_master.h>
#include <esp_sleep.h>
#include <lvgl.h>

#include "log.h"

namespace board {
namespace {

// Pins (Waveshare ESP32-S3-Touch-LCD-1.54 BSP)
constexpr int PIN_POWER_LATCH = 2;  // HIGH keeps battery power on
constexpr int PIN_BTN_BOOT = 0, PIN_BTN_PWR = 5, PIN_BTN_PLUS = 4;  // active low
constexpr int PIN_LCD_SCLK = 38, PIN_LCD_MOSI = 39, PIN_LCD_CS = 21, PIN_LCD_DC = 45, PIN_LCD_RST = 40;
constexpr int PIN_LCD_BL = 46;
constexpr int PIN_TP_RST = 47, PIN_TP_INT = 48;
constexpr int PIN_I2C_SDA = 42, PIN_I2C_SCL = 41;
constexpr int PIN_BAT_ADC = 1;   // battery through a 1/3 divider
constexpr int PIN_CHARGING = 3;  // LOW while charging
constexpr uint8_t kTouchAddr = 0x15;  // CST816S

constexpr uint32_t kSpiHz = 80 * 1000 * 1000;
constexpr int kBufLines = 40;

esp_lcd_panel_handle_t gPanel = nullptr;
esp_lcd_panel_io_handle_t gIo = nullptr;
lv_display_t* gDisp = nullptr;
bool gTouchOk = false;

bool onTransDone(esp_lcd_panel_io_handle_t, esp_lcd_panel_io_event_data_t*, void* ctx) {
  lv_display_flush_ready(static_cast<lv_display_t*>(ctx));
  return false;
}

void flushCb(lv_display_t*, const lv_area_t* a, uint8_t* px) {
  // This panel takes RGB565 big-endian (no RAMCTRL endian change here).
  lv_draw_sw_rgb565_swap(px, lv_area_get_size(a));
  esp_lcd_panel_draw_bitmap(gPanel, a->x1, a->y1, a->x2 + 1, a->y2 + 1, px);
}

uint32_t tickCb() { return millis(); }

// CST816S: registers 0x01.. gesture, fingers, X (12 bit), Y (12 bit). It
// sleeps between touches and may not answer then: that reads as "no touch".
volatile uint32_t gLastActivity = 0;
bool gAsleep = false;
bool gSwallowTouch = false;  // the touch that woke the screen, until lifted

void touchRead(lv_indev_t*, lv_indev_data_t* d) {
  static int16_t lastX = 0, lastY = 0;
  d->state = LV_INDEV_STATE_RELEASED;
  d->point.x = lastX;
  d->point.y = lastY;
  if (!gTouchOk) return;
  Wire.beginTransmission(kTouchAddr);
  Wire.write(0x02);
  if (Wire.endTransmission(false) != 0) return;
  if (Wire.requestFrom(kTouchAddr, static_cast<uint8_t>(5)) != 5) return;
  const uint8_t fingers = Wire.read();
  const uint8_t xh = Wire.read(), xl = Wire.read(), yh = Wire.read(), yl = Wire.read();
  if ((fingers & 0x0F) == 0) {
    gSwallowTouch = false;
    return;
  }
  gLastActivity = millis();
  if (gAsleep) gSwallowTouch = true;
  if (gSwallowTouch) return;  // reads as no touch
  lastX = std::min<int>(kScreenW - 1, ((xh & 0x0F) << 8) | xl);
  lastY = std::min<int>(kScreenH - 1, ((yh & 0x0F) << 8) | yl);
  d->point.x = lastX;
  d->point.y = lastY;
  d->state = LV_INDEV_STATE_PRESSED;
}

void touchInit() {
  Wire.begin(PIN_I2C_SDA, PIN_I2C_SCL, 400000);
  pinMode(PIN_TP_INT, INPUT_PULLUP);
  pinMode(PIN_TP_RST, OUTPUT);
  digitalWrite(PIN_TP_RST, LOW);
  delay(10);
  digitalWrite(PIN_TP_RST, HIGH);
  delay(60);
  Wire.beginTransmission(kTouchAddr);
  gTouchOk = Wire.endTransmission() == 0;
  logf("Touch", gTouchOk ? "CST816S ready" : "CST816S not found: touch off, buttons only");
  lv_indev_t* in = lv_indev_create();
  lv_indev_set_type(in, LV_INDEV_TYPE_POINTER);
  lv_indev_set_read_cb(in, touchRead);
  lv_indev_set_display(in, gDisp);
}

struct Btn {
  int pin;
  bool down = false, longFired = false;
  bool swallow = false;  // pressed while asleep: no short press (a hold still counts)
  uint32_t since = 0;
};
Btn gBtns[3] = {{PIN_BTN_BOOT}, {PIN_BTN_PWR}, {PIN_BTN_PLUS}};
constexpr uint32_t kLongMs = 700;

}  // namespace

void init() {
  // On battery the board stays on only while this is high: first thing.
  pinMode(PIN_POWER_LATCH, OUTPUT);
  digitalWrite(PIN_POWER_LATCH, HIGH);
  gpio_hold_dis(static_cast<gpio_num_t>(PIN_POWER_LATCH));  // held through a deep sleep
  gpio_deep_sleep_hold_dis();
  for (auto& b : gBtns) {
    rtc_gpio_deinit(static_cast<gpio_num_t>(b.pin));  // set up for the wake
    pinMode(b.pin, INPUT_PULLUP);
    // The press that woke it (or is held at power-on) does nothing.
    if (digitalRead(b.pin) == LOW) {
      b.down = b.swallow = true;
      b.longFired = true;  // no hold either
      b.since = millis();
    }
  }
  ledcAttach(PIN_LCD_BL, 20000, 10);
  ledcWrite(PIN_LCD_BL, 0);

  spi_bus_config_t bus = {};
  bus.mosi_io_num = PIN_LCD_MOSI;
  bus.miso_io_num = -1;
  bus.sclk_io_num = PIN_LCD_SCLK;
  bus.quadwp_io_num = -1;
  bus.quadhd_io_num = -1;
  bus.max_transfer_sz = kScreenW * kBufLines * 2 + 16;
  ESP_ERROR_CHECK(spi_bus_initialize(SPI2_HOST, &bus, SPI_DMA_CH_AUTO));

  lv_init();
  lv_tick_set_cb(tickCb);
  gDisp = lv_display_create(kScreenW, kScreenH);

  esp_lcd_panel_io_spi_config_t io = {};
  io.cs_gpio_num = PIN_LCD_CS;
  io.dc_gpio_num = PIN_LCD_DC;
  io.spi_mode = 3;
  io.pclk_hz = kSpiHz;
  io.trans_queue_depth = 10;
  io.on_color_trans_done = onTransDone;
  io.user_ctx = gDisp;
  io.lcd_cmd_bits = 8;
  io.lcd_param_bits = 8;
  ESP_ERROR_CHECK(esp_lcd_new_panel_io_spi((esp_lcd_spi_bus_handle_t)SPI2_HOST, &io, &gIo));

  esp_lcd_panel_dev_config_t dev = {};
  dev.reset_gpio_num = PIN_LCD_RST;
  dev.rgb_ele_order = LCD_RGB_ELEMENT_ORDER_RGB;
  dev.bits_per_pixel = 16;
  ESP_ERROR_CHECK(esp_lcd_new_panel_st7789(gIo, &dev, &gPanel));
  esp_lcd_panel_reset(gPanel);
  esp_lcd_panel_init(gPanel);
  esp_lcd_panel_invert_color(gPanel, true);

  const size_t bufBytes = kScreenW * kBufLines * 2;
  void* b1 = heap_caps_malloc(bufBytes, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
  void* b2 = heap_caps_malloc(bufBytes, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
  if (!b1 || !b2) logf("Display", "draw buffer allocation failed");
  lv_display_set_buffers(gDisp, b1, b2, bufBytes, LV_DISPLAY_RENDER_MODE_PARTIAL);
  lv_display_set_flush_cb(gDisp, flushCb);

  lv_obj_set_style_bg_color(lv_screen_active(), lv_color_black(), 0);
  lv_refr_now(gDisp);
  esp_lcd_panel_disp_on_off(gPanel, true);
  touchInit();
  logf("Display", "ST7789 %dx%d, SPI %lu MHz", kScreenW, kScreenH, static_cast<unsigned long>(kSpiHz / 1000000));
}

void tick() { lv_timer_handler(); }

uint32_t idleMs() { return millis() - gLastActivity; }
void setAsleep(bool asleep) { gAsleep = asleep; }

void setBrightness(uint8_t percent) {
  if (percent > 100) percent = 100;
  ledcWrite(PIN_LCD_BL, (1023u * percent) / 100);
}

Button pollButtons() {
  static const Button kShort[] = {Button::BootShort, Button::PwrShort, Button::PlusShort};
  static const Button kLong[] = {Button::BootLong, Button::PwrLong, Button::PlusLong};
  const uint32_t now = millis();
  for (int i = 0; i < 3; i++) {
    Btn& b = gBtns[i];
    const bool down = digitalRead(b.pin) == LOW;
    if (down && !b.down) {
      b.down = true;
      b.longFired = false;
      b.since = now;
      b.swallow = gAsleep;  // it only wakes the screen
      gLastActivity = now;
    } else if (down && !b.longFired && now - b.since >= kLongMs) {
      b.longFired = true;
      if (!b.swallow || i == 1) return kLong[i];  // PWR's hold (power off) works even asleep
    } else if (!down && b.down) {
      b.down = false;
      if (!b.longFired && !b.swallow && now - b.since >= 30) return kShort[i];
    }
  }
  return Button::None;
}

// The screen as base64 RGB565 rows on the console (tools/screenshot.py).
void screenshot() {
  lv_draw_buf_t* snap = lv_snapshot_take(lv_screen_active(), LV_COLOR_FORMAT_RGB565);
  if (!snap) {
    logf("Display", "screenshot: snapshot failed (out of memory?)");
    return;
  }
  const int w = snap->header.w, h = snap->header.h, stride = snap->header.stride;
  // Blend the top layer (toasts) over it, as the panel shows it.
  if (lv_obj_get_child_count(lv_layer_top()) > 0) {
    lv_draw_buf_t* top = lv_snapshot_take(lv_layer_top(), LV_COLOR_FORMAT_ARGB8888);
    if (top && top->header.w == w && top->header.h == h) {
      for (int y = 0; y < h; y++) {
        uint16_t* d = reinterpret_cast<uint16_t*>(snap->data + y * stride);
        const uint8_t* t = top->data + y * top->header.stride;
        for (int x = 0; x < w; x++, t += 4) {
          const uint32_t a = t[3];
          if (!a) continue;
          const uint16_t v = d[x];
          const uint32_t r = ((v >> 11) & 31) * 255 / 31, g = ((v >> 5) & 63) * 255 / 63, b = (v & 31) * 255 / 31;
          const uint32_t R = (t[2] * a + r * (255 - a)) / 255, G = (t[1] * a + g * (255 - a)) / 255,
                         B = (t[0] * a + b * (255 - a)) / 255;
          d[x] = ((R >> 3) << 11) | ((G >> 2) << 5) | (B >> 3);
        }
      }
    }
    if (top) lv_draw_buf_destroy(top);
  }
  char line[96];
  snprintf(line, sizeof line, "\nSCREENSHOT BEGIN %d %d\n", w, h);
  logBulk(line);
  static const char kB64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  // One base64 line per pixel row: 640 bytes -> 856 chars.
  static char out[1024];
  for (int y = 0; y < h; y++) {
    const uint8_t* row = snap->data + y * stride;
    const int n = w * 2;
    int o = 0;
    for (int i = 0; i < n; i += 3) {
      const uint32_t v = (row[i] << 16) | ((i + 1 < n ? row[i + 1] : 0) << 8) | (i + 2 < n ? row[i + 2] : 0);
      out[o++] = kB64[(v >> 18) & 63];
      out[o++] = kB64[(v >> 12) & 63];
      out[o++] = i + 1 < n ? kB64[(v >> 6) & 63] : '=';
      out[o++] = i + 2 < n ? kB64[v & 63] : '=';
    }
    out[o++] = '\n';
    out[o] = 0;
    logBulk(out);
    if ((y & 15) == 0) delay(1);  // let the USB FIFO drain
  }
  logBulk("SCREENSHOT END\n");
  lv_draw_buf_destroy(snap);
}

namespace {

// Li-ion resting voltage to charge left; linear in between.
int percentOf(int mv) {
  static const int kCurve[][2] = {{4150, 100}, {4100, 92}, {4000, 80}, {3900, 66}, {3800, 50}, {3750, 40},
                                  {3700, 30}, {3650, 18}, {3600, 10}, {3500, 5},   {3300, 0}};
  if (mv >= kCurve[0][0]) return 100;
  for (size_t i = 1; i < sizeof kCurve / sizeof kCurve[0]; i++)
    if (mv >= kCurve[i][0])
      return kCurve[i][1] + (mv - kCurve[i][0]) * (kCurve[i - 1][1] - kCurve[i][1]) / (kCurve[i - 1][0] - kCurve[i][0]);
  return 0;
}

int readMv() {
  uint32_t sum = 0;
  for (int i = 0; i < 8; i++) sum += analogReadMilliVolts(PIN_BAT_ADC);
  return static_cast<int>(sum / 8 * 3);  // 1/3 divider
}

}  // namespace

Battery battery() {
  static bool started = false;
  static uint32_t last = 0;
  static float avg = 0;
  static Battery b{};
  if (!started) {
    started = true;
    pinMode(PIN_CHARGING, INPUT_PULLUP);
    analogSetPinAttenuation(PIN_BAT_ADC, ADC_11db);
    avg = readMv();
    last = millis();
  } else if (millis() - last >= 1000) {
    last = millis();
    avg += (readMv() - avg) * 0.2f;  // smooths the load's ripple
  } else {
    return b;
  }
  b.mv = static_cast<int>(avg + 0.5f);
  b.present = b.mv > 2500;
  b.charging = digitalRead(PIN_CHARGING) == LOW;
  // The shown charge only moves by 2 points or more: no flicker between two.
  const int p = b.present ? percentOf(b.mv) : 0;
  if (abs(p - b.percent) >= 2 || p == 0 || p == 100) b.percent = p;
  return b;
}

bool wokeFromSleep() { return esp_sleep_get_wakeup_cause() != ESP_SLEEP_WAKEUP_UNDEFINED; }

bool usbHost() { return HWCDC::isPlugged(); }

void deepSleep(uint32_t wakeAfterS) {
  setBrightness(0);
  esp_lcd_panel_disp_on_off(gPanel, false);
  esp_lcd_panel_disp_sleep(gPanel, true);
  if (gTouchOk) {  // CST816S deep sleep (register 0xA5 = 3); a reset wakes it
    Wire.beginTransmission(kTouchAddr);
    Wire.write(0xA5);
    Wire.write(0x03);
    Wire.endTransmission();
  }
  // A button still held would wake it at once.
  const uint32_t t0 = millis();
  while (millis() - t0 < 3000 && (digitalRead(PIN_BTN_PWR) == LOW || digitalRead(PIN_BTN_PLUS) == LOW)) delay(10);
  gpio_hold_en(static_cast<gpio_num_t>(PIN_POWER_LATCH));  // stays on, on battery
  gpio_deep_sleep_hold_en();
  const uint64_t mask = (1ULL << PIN_BTN_PWR) | (1ULL << PIN_BTN_PLUS);
  for (int pin : {PIN_BTN_PWR, PIN_BTN_PLUS}) {
    rtc_gpio_pullup_en(static_cast<gpio_num_t>(pin));
    rtc_gpio_pulldown_dis(static_cast<gpio_num_t>(pin));
  }
  esp_sleep_enable_ext1_wakeup_io(mask, ESP_EXT1_WAKEUP_ANY_LOW);
  if (wakeAfterS) esp_sleep_enable_timer_wakeup(static_cast<uint64_t>(wakeAfterS) * 1000000ULL);
  logf("Power", "deep sleep%s", wakeAfterS ? " (timer)" : "");
  Serial.flush();
  delay(50);
  esp_deep_sleep_start();
}

void powerOff() {
  setBrightness(0);
  digitalWrite(PIN_POWER_LATCH, LOW);  // on USB power the board stays on
}

}  // namespace board
