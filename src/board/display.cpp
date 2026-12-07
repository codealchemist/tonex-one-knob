#include "board/display.h"

#include <Arduino.h>
#include <driver/spi_master.h>
#include <esp_heap_caps.h>
#include <esp_lcd_panel_io.h>
#include <esp_lcd_panel_ops.h>
#include <esp_lcd_panel_st7789.h>
#include <lvgl.h>

#include "log.h"
#include "pins.h"

namespace {

constexpr int kBufLines = 20;  // 2 x 12.8 KB of internal DMA RAM
constexpr uint32_t kSpiHz = 40 * 1000 * 1000;
// The 172-pixel-wide glass sits in the middle of the controller's 240
// columns: (240 - 172) / 2 = 34. In landscape that's the y gap.
constexpr int kGapY = 34;

esp_lcd_panel_handle_t gPanel = nullptr;
esp_lcd_panel_io_handle_t gIo = nullptr;
lv_display_t* gDisp = nullptr;
uint8_t gColorMode = 0;  // see displaySetColorMode()

bool onTransDone(esp_lcd_panel_io_handle_t, esp_lcd_panel_io_event_data_t*, void* ctx) {
  lv_display_flush_ready(static_cast<lv_display_t*>(ctx));
  return false;
}

void flushCb(lv_display_t* disp, const lv_area_t* a, uint8_t* px) {
  const uint32_t n = lv_area_get_size(a);
  if (gColorMode & kColorSwapRB) {
    uint16_t* p = reinterpret_cast<uint16_t*>(px);
    for (uint32_t i = 0; i < n; i++) {
      const uint16_t v = p[i];
      p[i] = static_cast<uint16_t>((v << 11) | (v & 0x07E0) | (v >> 11));
    }
  }
  // LVGL renders RGB565 little-endian. The vendor init sets RAMCTRL
  // (0xB0 0x00 0xE8) ENDIAN=1, so the panel takes little-endian as is.
  // Swapping here scrambles every colour whose two bytes differ: dark
  // greys turn pink, anti-aliased text edges turn green and magenta.
  if (gColorMode & kColorByteSwap) lv_draw_sw_rgb565_swap(px, n);
  esp_lcd_panel_draw_bitmap(gPanel, a->x1, a->y1, a->x2 + 1, a->y2 + 1, px);
}

uint32_t tickCb() { return millis(); }

// Waveshare's vendor init for this glass (porch, gate, VCOM, power, gamma),
// sent after esp_lcd's generic ST7789 init. From the board's demo code.
void sendVendorInit() {
  struct Cmd { uint8_t cmd; uint8_t len; uint8_t data[14]; };
  static const Cmd kInit[] = {
      {0xB0, 2, {0x00, 0xE8}},
      {0xB2, 5, {0x0C, 0x0C, 0x00, 0x33, 0x33}},
      {0xB7, 1, {0x35}},
      {0xBB, 1, {0x35}},
      {0xC0, 1, {0x2C}},
      {0xC2, 1, {0x01}},
      {0xC3, 1, {0x13}},
      {0xC4, 1, {0x20}},
      {0xC6, 1, {0x0F}},
      {0xD0, 2, {0xA4, 0xA1}},
      {0xD6, 1, {0xA1}},
      {0xE0, 14, {0xF0, 0x00, 0x04, 0x04, 0x04, 0x05, 0x29, 0x33, 0x3E, 0x38, 0x12, 0x12, 0x28, 0x30}},
      {0xE1, 14, {0xF0, 0x07, 0x0A, 0x0D, 0x0B, 0x07, 0x28, 0x33, 0x3E, 0x36, 0x14, 0x14, 0x29, 0x32}},
  };
  for (const Cmd& c : kInit) esp_lcd_panel_io_tx_param(gIo, c.cmd, c.data, c.len);
}

}  // namespace

void displaySetFlipped(bool flipped) {
  if (!gPanel) return;
  esp_lcd_panel_swap_xy(gPanel, true);
  // MADCTL 0x60 (MX|MV) is Waveshare's landscape; flipped is 0xA0 (MY|MV).
  esp_lcd_panel_mirror(gPanel, !flipped, flipped);
  esp_lcd_panel_set_gap(gPanel, 0, kGapY);
  if (gDisp) lv_obj_invalidate(lv_screen_active());
}

void displaySetColorMode(uint8_t mode) {
  gColorMode = mode % kColorModeCount;
  if (!gPanel) return;
  esp_lcd_panel_invert_color(gPanel, !(gColorMode & kColorNoInvert));
  if (gDisp) lv_obj_invalidate(lv_screen_active());
}

void displaySetBrightness(uint8_t percent) {
  if (percent > 100) percent = 100;
  // Never fully dark from the settings: 5 % minimum keeps the UI findable.
  const uint32_t duty = percent == 0 ? 0 : (1023u * (percent < 5 ? 5 : percent)) / 100u;
  ledcWrite(PIN_LCD_BL, duty);
}

void displayInit(bool flipped, uint8_t colorMode) {
  gColorMode = colorMode % kColorModeCount;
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
  io.spi_mode = 0;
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
  sendVendorInit();
  esp_lcd_panel_invert_color(gPanel, !(gColorMode & kColorNoInvert));
  displaySetFlipped(flipped);

  const size_t bufBytes = kScreenW * kBufLines * 2;
  void* b1 = heap_caps_malloc(bufBytes, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
  void* b2 = heap_caps_malloc(bufBytes, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
  if (!b1 || !b2) logf("Display", "draw buffer allocation failed");
  lv_display_set_buffers(gDisp, b1, b2, bufBytes, LV_DISPLAY_RENDER_MODE_PARTIAL);
  lv_display_set_flush_cb(gDisp, flushCb);

  // Clear the panel's power-on garbage before the backlight comes up.
  lv_obj_set_style_bg_color(lv_screen_active(), lv_color_black(), 0);
  lv_refr_now(gDisp);
  esp_lcd_panel_disp_on_off(gPanel, true);
  logf("Display", "ST7789 %dx%d landscape%s, SPI %lu MHz, colour mode %d", kScreenW, kScreenH,
       flipped ? " (flipped)" : "", static_cast<unsigned long>(kSpiHz / 1000000), gColorMode + 1);
}

void displayTick() { lv_timer_handler(); }

void displayScreenshot() {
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
