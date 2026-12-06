#pragma once

// Visual system for a 1.47" 320x172 panel read from standing height on a
// pedalboard: pure black background, white text, saturated accents, and
// nothing smaller than 16 px.

#include <lvgl.h>
#include <math.h>
#include <stdint.h>

namespace theme {

constexpr uint32_t kBg = 0x000000;
constexpr uint32_t kSurface = 0x15181E;   // cards, bars
constexpr uint32_t kSurface2 = 0x262B35;  // raised / pressed
constexpr uint32_t kBorder = 0x6E7482;  // >= 3:1 on black, kSurface and kSurface2
constexpr uint32_t kText = 0xFFFFFF;
constexpr uint32_t kMuted = 0xC3CAD5;  // secondary text: still high contrast
constexpr uint32_t kDim = 0x7D8696;    // inactive marks only, never body text
constexpr uint32_t kGood = 0x34E07A;
constexpr uint32_t kWarn = 0xFFB020;
constexpr uint32_t kBad = 0xFF4053;
constexpr uint32_t kAccent = 0x22D3EE;  // controller UI (settings)
constexpr uint32_t kFocus = 0xFFFFFF;
constexpr uint32_t kSlotColor[3] = {0xFF7A1A, 0x29A8FF, 0xB57BFF};

// Type scale.
#define FONT_S (&lv_font_montserrat_16)   // secondary
#define FONT_M (&lv_font_montserrat_20)   // rows, body
#define FONT_L (&lv_font_montserrat_24)   // titles
#define FONT_XL (&lv_font_montserrat_28)  // slot letters, preset name
#define FONT_XXL (&lv_font_montserrat_48) // value being edited

inline lv_color_t c(uint32_t rgb) { return lv_color_hex(rgb); }

// Mixes `rgb` towards black: amount 0..255 of the colour kept.
inline uint32_t shade(uint32_t rgb, uint8_t keep) {
  const uint32_t r = ((rgb >> 16) & 0xFF) * keep / 255, g = ((rgb >> 8) & 0xFF) * keep / 255,
                 b = (rgb & 0xFF) * keep / 255;
  return (r << 16) | (g << 8) | b;
}

// ---- contrast (WCAG 2), checked by tools/contrast_audit.py ----------------
// Targets: text up to 20 px 7:1 (AAA), text 24 px+ 4.5:1, marks 3:1.
constexpr float kTextContrast = 7.0f;
constexpr float kLargeContrast = 4.5f;
constexpr float kMarkContrast = 3.0f;

inline float luminance(uint32_t rgb) {
  auto ch = [](uint32_t v) {
    const float f = v / 255.0f;
    return f <= 0.03928f ? f / 12.92f : powf((f + 0.055f) / 1.055f, 2.4f);
  };
  return 0.2126f * ch((rgb >> 16) & 0xFF) + 0.7152f * ch((rgb >> 8) & 0xFF) + 0.0722f * ch(rgb & 0xFF);
}

inline float contrast(uint32_t a, uint32_t b) {
  const float la = luminance(a), lb = luminance(b);
  return (fmaxf(la, lb) + 0.05f) / (fminf(la, lb) + 0.05f);
}

// k/256 of the way from `c` to `to`.
inline uint32_t mix(uint32_t c, uint32_t to, uint32_t k) {
  uint32_t out = 0;
  for (int s = 16; s >= 0; s -= 8) {
    const int a = (c >> s) & 0xFF, b = (to >> s) & 0xFF;
    out |= static_cast<uint32_t>(a + (b - a) * static_cast<int>(k) / 256) << s;
  }
  return out;
}

// Black or white, whichever has more contrast on `bg`.
inline uint32_t onColor(uint32_t bg) {
  return contrast(0x000000, bg) >= contrast(0xFFFFFF, bg) ? 0x000000 : 0xFFFFFF;
}

// `fg` lightened (on a dark `bg`) until it reaches `target` contrast.
inline uint32_t readable(uint32_t fg, uint32_t bg, float target) {
  const uint32_t to = luminance(bg) < 0.18f ? 0xFFFFFF : 0x000000;
  uint32_t c = fg;
  for (uint32_t k = 8; contrast(c, bg) < target && k <= 256; k += 8) c = mix(fg, to, k);
  return c;
}

// A fill for `rgb` that black or white text reads on at `target`, and that
// stands out from the black background: lightened if needed.
inline uint32_t fillFor(uint32_t rgb, float target = kTextContrast) {
  uint32_t c = rgb;
  for (uint32_t k = 8; (contrast(onColor(c), c) < target || contrast(c, kBg) < kMarkContrast) && k <= 256; k += 8)
    c = mix(rgb, 0xFFFFFF, k);
  return c;
}

// The pedal stores preset colours as LED drive values; map them to the
// colours they look like (table from Builty/TonexOneController, Apache-2.0).
uint32_t presetDisplayColor(const uint8_t raw[3]);

}  // namespace theme
