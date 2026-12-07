#include "ui/ui.h"

#include <Arduino.h>
#include <lvgl.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "board/display.h"
#include "board/input.h"
#include "log.h"
#include "net/net.h"
#include "pins.h"
#include "settings.h"
#include "tonex/client.h"
#include "tonex/params.h"
#include "tonex/usb_transport.h"
#include "ui/theme.h"
#include "version.h"

using namespace tonex;

namespace theme {

uint32_t presetDisplayColor(const uint8_t raw[3]) {
  struct Map { uint32_t raw, real; };
  static const Map kMap[] = {
      {0xFF0000, 0xFF0619}, {0xFF3F00, 0xE75116}, {0x9FFF00, 0xFFE12A}, {0x00FF00, 0x00F642},
      {0x0FFF2F, 0x00FBCD}, {0x00FFFF, 0x009DFC}, {0x0000FF, 0x0044FB}, {0x2F00FF, 0x6C64FB},
      {0xFF00FF, 0x845083}, {0xBFBFBF, 0xFF8BFC}, {0x110000, 0x871218}, {0x111100, 0x7A3616},
      {0x112200, 0x85771C}, {0x001100, 0x05802D}, {0x002206, 0x00826E}, {0x001919, 0x005882},
      {0x000011, 0x002E82}, {0x050011, 0x433E82}, {0x0A000A, 0x851A6B}, {0x0B0B0B, 0x845083},
      {0x000000, 0x595959},
  };
  const uint32_t v = (uint32_t(raw[0]) << 16) | (uint32_t(raw[1]) << 8) | raw[2];
  for (const Map& m : kMap)
    if (m.raw == v) return m.real;
  return v ? v : 0x595959;
}

}  // namespace theme

namespace ui {
namespace {

Model gM;
uint32_t gSeen = 0xFFFFFFFF;
BootInfo gBoot;
uint32_t gLastLedVersion = 0xFFFFFFFF;

const char* const kSlotName[3] = {"A", "B", "C"};

constexpr int kBarH = 34;  // title bar
constexpr int kRowH = 40;
constexpr int kHeaderH = 26;

// ---------------------------------------------------------------- helpers --

uint32_t ink(uint32_t rgb, float target = theme::kTextContrast);
uint32_t paint(uint32_t rgb, float target = theme::kTextContrast);

lv_obj_t* box(lv_obj_t* parent) {
  lv_obj_t* o = lv_obj_create(parent);
  lv_obj_remove_style_all(o);
  lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE);
  return o;
}

lv_obj_t* text(lv_obj_t* parent, const lv_font_t* font, uint32_t color, const char* s = "") {
  lv_obj_t* l = lv_label_create(parent);
  lv_obj_set_style_text_font(l, font, 0);
  lv_obj_set_style_text_color(l, theme::c(color), 0);
  lv_label_set_text(l, s);
  return l;
}

void fill(lv_obj_t* o, uint32_t color, lv_opa_t opa = LV_OPA_COVER) {
  lv_obj_set_style_bg_color(o, theme::c(color), 0);
  lv_obj_set_style_bg_opa(o, opa, 0);
}

void show(lv_obj_t* o, bool on) {
  if (on) lv_obj_remove_flag(o, LV_OBJ_FLAG_HIDDEN);
  else lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
}

int textWidth(const char* s, const lv_font_t* f) {
  lv_point_t p;
  lv_text_get_size(&p, s, f, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
  return p.x;
}

// Largest of `fonts` (largest first) that fits `s` in `width`; the last one otherwise.
const lv_font_t* fitFont(const char* s, int width, std::initializer_list<const lv_font_t*> fonts) {
  const lv_font_t* last = nullptr;
  for (const lv_font_t* f : fonts) {
    last = f;
    if (textWidth(s, f) <= width) return f;
  }
  return last;
}

// A rounded label chip ("AMP", "A").
lv_obj_t* chip(lv_obj_t* parent, const char* s, uint32_t color, const lv_font_t* font, int h, lv_obj_t** lblOut = nullptr) {
  lv_obj_t* c = box(parent);
  lv_obj_set_size(c, LV_SIZE_CONTENT, h);
  lv_obj_set_style_pad_hor(c, 8, 0);
  lv_obj_set_style_radius(c, 6, 0);
  const uint32_t f = paint(color);
  fill(c, f);
  lv_obj_t* l = text(c, font, theme::onColor(f), s);
  lv_obj_center(l);
  if (lblOut) *lblOut = l;
  return c;
}

bool paramsReady() { return gM.ready() && gM.haveParams && gM.paramsPreset == gM.activePreset(); }

uint32_t presetColor(int preset, uint32_t fallback) {
  if (preset < 0 || preset >= kNumPresets || !gM.state.colorsValid) return fallback;
  return theme::presetDisplayColor(gM.state.colors[preset]);
}

uint32_t slotColor(int slot) {
  return presetColor(gM.haveState ? gM.state.slotPreset[slot] : -1, theme::kSlotColor[slot]);
}

// Colour roles. Every accent (slot, block, preset colours) goes through one
// of these before it is drawn, so contrast holds whatever the pedal's preset
// colours are (tools/contrast_audit.py checks the same rules):
//   ink()   coloured text or marks on our dark backgrounds,
//   paint() a coloured fill that carries text (use onColor() for the text).
uint32_t ink(uint32_t rgb, float target) {
  // Measured against the lightest dark background in use, so it holds on all.
  return theme::readable(rgb, theme::kSurface2, target);
}
uint32_t paint(uint32_t rgb, float target) { return theme::fillFor(rgb, target); }

const char* presetName(int p) {
  if (p < 0 || p >= kNumPresets) return "-";
  return gM.nameKnown[p] ? gM.names[p] : "...";
}

float globalFromModel(int g) {
  const StateFields& s = gM.state;
  switch (g) {
    case G_MASTER_VOLUME: return gM.masterVolume;
    case G_INPUT_TRIM: return s.inputTrim;
    case G_BYPASS: return s.bypass ? 1 : 0;
    case G_CAB_SIM_BYPASS: return s.cabSimBypass ? 1 : 0;
    case G_TEMPO_SOURCE: return s.tempoSource;
    case G_BPM: return s.tempoSource ? gM.presetTempo : s.bpm;
    case G_TUNING_REF: return s.tuningRef;
    case G_DIRECT_MONITOR: return s.directMonitor ? 1 : 0;
  }
  return 0;
}

// Short message floating over everything, fades by itself.
void toast(const char* msg, uint32_t color) {
  lv_obj_t* t = box(lv_layer_top());
  fill(t, theme::kSurface2);
  lv_obj_set_style_radius(t, 12, 0);
  lv_obj_set_style_border_width(t, 3, 0);
  lv_obj_set_style_border_color(t, theme::c(ink(color, theme::kMarkContrast)), 0);
  lv_obj_set_style_pad_hor(t, 18, 0);
  lv_obj_set_style_pad_ver(t, 10, 0);
  lv_obj_set_size(t, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
  lv_obj_t* l = text(t, fitFont(msg, 270, {FONT_L, FONT_M, FONT_S}), theme::kText, msg);
  lv_obj_set_style_max_width(l, 280, 0);
  lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_DOTS);
  lv_obj_center(l);
  lv_obj_align(t, LV_ALIGN_CENTER, 0, 0);
  lv_obj_fade_out(t, 300, 1200);
  lv_obj_delete_delayed(t, 1550);
}

// ---------------------------------------------------------------- screens --

class Screen {
 public:
  virtual ~Screen() = default;
  virtual void build(lv_obj_t* scr) = 0;
  virtual void refresh() = 0;
  virtual void input(const InputEvent& ev) = 0;
  virtual void tick() {}
};

std::vector<std::unique_ptr<Screen>> gStack;
std::unique_ptr<Screen> gRetired;  // popped screen kept alive until the next frame

void showTop(lv_screen_load_anim_t anim) {
  lv_obj_t* scr = lv_obj_create(nullptr);
  lv_obj_remove_style_all(scr);
  fill(scr, theme::kBg);
  lv_obj_remove_flag(scr, LV_OBJ_FLAG_SCROLLABLE);
  gStack.back()->build(scr);
  gStack.back()->refresh();
  lv_screen_load_anim(scr, anim, anim == LV_SCREEN_LOAD_ANIM_NONE ? 0 : 160, 0, true);
}

void push(Screen* s) {
  gStack.emplace_back(s);
  showTop(LV_SCREEN_LOAD_ANIM_MOVE_LEFT);
}

void pop() {
  if (gStack.size() <= 1) return;
  gRetired = std::move(gStack.back());
  gStack.pop_back();
  showTop(LV_SCREEN_LOAD_ANIM_MOVE_RIGHT);
}

void replaceAll(Screen* s) {
  // The caller may be the screen being replaced: keep it alive until the
  // next loop, like pop() does.
  if (!gStack.empty()) gRetired = std::move(gStack.back());
  gStack.clear();
  gStack.emplace_back(s);
  showTop(LV_SCREEN_LOAD_ANIM_FADE_IN);
}

// Title bar shared by the list-style screens: [chip] Title ........ right
struct TitleBar {
  lv_obj_t *chipObj = nullptr, *chipLbl = nullptr, *title = nullptr, *right = nullptr;

  void build(lv_obj_t* scr, const std::string& chipText, uint32_t chipColor) {
    lv_obj_t* bar = box(scr);
    lv_obj_set_size(bar, kScreenW, kBarH);
    fill(bar, theme::kSurface);
    int x = 10;
    if (!chipText.empty()) {
      chipObj = chip(bar, chipText.c_str(), chipColor, FONT_S, 24, &chipLbl);
      lv_obj_align(chipObj, LV_ALIGN_LEFT_MID, 6, 0);
      lv_obj_update_layout(chipObj);
      x = 6 + lv_obj_get_width(chipObj) + 8;
    }
    title = text(bar, FONT_M, theme::kText);
    lv_label_set_long_mode(title, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_align(title, LV_ALIGN_LEFT_MID, x, 0);
    titleX = x;
    right = text(bar, FONT_S, theme::kMuted);
    lv_obj_align(right, LV_ALIGN_RIGHT_MID, -10, 0);
  }

  void set(const std::string& chipText, uint32_t chipColor, const std::string& t, const std::string& r) {
    if (chipObj) {
      lv_label_set_text(chipLbl, chipText.c_str());
      const uint32_t f = paint(chipColor);
      fill(chipObj, f);
      lv_obj_set_style_text_color(chipLbl, theme::c(theme::onColor(f)), 0);
    }
    lv_label_set_text(right, r.c_str());
    const int rw = r.empty() ? 0 : textWidth(r.c_str(), FONT_S) + 12;
    lv_obj_set_width(title, kScreenW - titleX - 10 - rw);
    lv_label_set_text(title, t.c_str());
  }

  int titleX = 10;
};

// ------------------------------------------------------------ list screen --

struct Row {
  std::string label;
  uint32_t color = 0;  // accent of this row (block colour), 0 = screen accent
  const ParamDef* def = nullptr;
  std::function<float()> get;
  std::function<void(float)> set;
  std::function<std::string()> value;
  std::function<void()> press;
  std::function<int()> dot;  // -1 none, 0 off, 1 on
  bool header = false;
  bool arrow = false;
  bool smallValue = false;
  // widgets
  lv_obj_t* obj = nullptr;
  lv_obj_t* lbl = nullptr;
  lv_obj_t* val = nullptr;
  lv_obj_t* arrowObj = nullptr;
  lv_obj_t* dotObj = nullptr;
};

class ListScreen : public Screen {
 public:
  void build(lv_obj_t* scr) override {
    scr_ = scr;
    editor_ = nullptr;
    editing_ = -1;
    bar_ = TitleBar();
    bar_.build(scr, titleChip_, titleColor_);

    list_ = lv_obj_create(scr);
    lv_obj_remove_style_all(list_);
    lv_obj_set_pos(list_, 0, kBarH);
    lv_obj_set_size(list_, kScreenW, kScreenH - kBarH);
    lv_obj_set_style_pad_hor(list_, 4, 0);
    lv_obj_set_style_pad_top(list_, 3, 0);
    lv_obj_set_style_pad_bottom(list_, 4, 0);
    lv_obj_set_style_pad_row(list_, 2, 0);
    lv_obj_set_flex_flow(list_, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_scrollbar_mode(list_, LV_SCROLLBAR_MODE_OFF);
    lv_obj_remove_flag(list_, LV_OBJ_FLAG_CLICKABLE);
    rebuildList();
  }

  void refresh() override {
    bar_.set(titleChip_, titleColor_, title_, titleRight());
    for (size_t i = 0; i < rows_.size(); i++) updateRow(static_cast<int>(i));
    // The accent follows the pedal (a slot's preset colour): a screen built
    // before the model caught up (right after loading a preset) restyles.
    if (accent_ != drawnAccent_) restyleAccent();
    if (editing_ >= 0) updateEditor();
  }

  void input(const InputEvent& ev) override {
    if (editing_ >= 0) {
      Row& r = rows_[editing_];
      if (ev.type == InputType::Turn) {
        const int steps = r.def->kind == Kind::Range ? ev.accel : ev.steps;
        r.set(stepValue(*r.def, r.get(), steps));
        updateRow(editing_);
        updateEditor();
      } else if (ev.type == InputType::Press || ev.type == InputType::LongPress || ev.type == InputType::Back) {
        closeEditor();
      }
      return;
    }
    switch (ev.type) {
      case InputType::Turn: moveFocus(ev.steps); break;
      case InputType::Press: activate(focus_); break;
      case InputType::LongPress:
      case InputType::Back: pop(); break;
      default: break;
    }
  }

 protected:
  virtual void buildRows() = 0;
  virtual std::string titleRight() { return ""; }
  virtual std::string editorContext() { return title_; }

  void rebuildList() {
    if (editor_) closeEditor();
    lv_obj_clean(list_);
    rows_.clear();
    buildRows();
    for (Row& r : rows_) makeRow(r);
    drawnAccent_ = accent_;
    if (rows_.empty()) return;
    if (focus_ >= static_cast<int>(rows_.size())) focus_ = static_cast<int>(rows_.size()) - 1;
    if (focus_ < 0) focus_ = 0;
    while (focus_ < static_cast<int>(rows_.size()) - 1 && rows_[focus_].header) focus_++;
    applyFocus(false);
  }

  uint32_t rowAccent(const Row& r) const { return r.color ? r.color : accent_; }

  void restyleAccent() {
    drawnAccent_ = accent_;
    for (Row& r : rows_)
      if (r.header) lv_obj_set_style_text_color(r.lbl, theme::c(ink(accent_)), 0);
    applyFocus(false);
  }

  void makeRow(Row& r) {
    constexpr int w = kScreenW - 8;
    r.obj = box(list_);
    lv_obj_set_size(r.obj, w, r.header ? kHeaderH : kRowH);
    lv_obj_set_style_radius(r.obj, 8, 0);
    if (r.header) {
      r.lbl = text(r.obj, FONT_S, theme::kAccent, r.label.c_str());
      lv_obj_set_style_text_color(r.lbl, theme::c(ink(accent_)), 0);
      lv_obj_align(r.lbl, LV_ALIGN_BOTTOM_LEFT, 8, -2);
      return;
    }
    int x = 12;
    if (r.dot) {
      r.dotObj = box(r.obj);
      lv_obj_set_size(r.dotObj, 14, 14);
      lv_obj_set_style_radius(r.dotObj, LV_RADIUS_CIRCLE, 0);
      lv_obj_align(r.dotObj, LV_ALIGN_LEFT_MID, 12, 0);
      x = 36;
    }
    r.lbl = text(r.obj, FONT_M, theme::kText, r.label.c_str());
    lv_obj_align(r.lbl, LV_ALIGN_LEFT_MID, x, 0);
    int right = 12;
    if (r.arrow) {
      r.arrowObj = text(r.obj, FONT_S, theme::kMuted, LV_SYMBOL_RIGHT);
      lv_obj_align(r.arrowObj, LV_ALIGN_RIGHT_MID, -10, 0);
      right = 30;
    }
    const int labelW = textWidth(r.label.c_str(), FONT_M);
    r.val = text(r.obj, r.smallValue ? FONT_S : FONT_M, theme::kMuted, "");
    lv_label_set_long_mode(r.val, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_style_text_align(r.val, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_set_width(r.val, std::max(60, w - x - labelW - 14 - right));
    lv_obj_align(r.val, LV_ALIGN_RIGHT_MID, -right, 0);
  }

  std::string rowValue(const Row& r) {
    if (r.def && r.get) {
      char buf[32];
      formatValue(*r.def, r.get(), buf, sizeof buf);
      return buf;
    }
    return r.value ? r.value() : std::string();
  }

  void updateRow(int i) {
    Row& r = rows_[i];
    if (r.header) return;
    if (r.val) lv_label_set_text(r.val, rowValue(r).c_str());
    if (r.dotObj) styleDot(r, i == focus_);
  }

  void styleDot(Row& r, bool focused) {
    const int d = r.dot();
    const uint32_t ac = focused ? theme::onColor(paint(rowAccent(r))) : ink(rowAccent(r), theme::kMarkContrast);
    lv_obj_set_style_border_width(r.dotObj, d < 0 ? 0 : 2, 0);
    lv_obj_set_style_border_color(r.dotObj, theme::c(d > 0 ? ac : (focused ? ac : theme::kDim)), 0);
    fill(r.dotObj, ac, d > 0 ? LV_OPA_COVER : LV_OPA_TRANSP);
  }

  void applyFocus(bool anim) {
    for (size_t i = 0; i < rows_.size(); i++) {
      Row& r = rows_[i];
      if (r.header) continue;
      const bool f = static_cast<int>(i) == focus_;
      const uint32_t ac = paint(rowAccent(r));
      const uint32_t on = theme::onColor(ac);
      fill(r.obj, ac, f ? LV_OPA_COVER : LV_OPA_TRANSP);
      lv_obj_set_style_text_color(r.lbl, theme::c(f ? on : theme::kText), 0);
      if (r.val) lv_obj_set_style_text_color(r.val, theme::c(f ? on : theme::kMuted), 0);
      if (r.arrowObj) lv_obj_set_style_text_color(r.arrowObj, theme::c(f ? on : theme::kMuted), 0);
      if (r.dotObj) styleDot(r, f);
    }
    if (focus_ >= 0 && focus_ < static_cast<int>(rows_.size())) {
      // Keep a section header visible above the first row of its section.
      if (focus_ > 0 && rows_[focus_ - 1].header) lv_obj_scroll_to_view(rows_[focus_ - 1].obj, anim ? LV_ANIM_ON : LV_ANIM_OFF);
      lv_obj_scroll_to_view(rows_[focus_].obj, anim ? LV_ANIM_ON : LV_ANIM_OFF);
    }
  }

  void moveFocus(int steps) {
    int f = focus_;
    const int dir = steps > 0 ? 1 : -1;
    for (int n = 0; n < std::abs(steps); n++) {
      int t = f + dir;
      while (t >= 0 && t < static_cast<int>(rows_.size()) && rows_[t].header) t += dir;
      if (t < 0 || t >= static_cast<int>(rows_.size())) break;
      f = t;
    }
    if (f != focus_) {
      focus_ = f;
      applyFocus(true);
    }
  }

  void activate(int i) {
    if (i < 0 || i >= static_cast<int>(rows_.size())) return;
    Row& r = rows_[i];
    if (r.press) {
      r.press();
      return;
    }
    if (!r.def || !r.get || !r.set) return;
    if (r.def->kind == Kind::Switch) {
      r.set(stepValue(*r.def, r.get(), 1));
      updateRow(i);
      return;
    }
    openEditor(i);
  }

  // Full-screen value editor: the value at 48 px, readable from standing.
  void openEditor(int i) {
    editing_ = i;
    const Row& r = rows_[i];
    const uint32_t ac = rowAccent(r);
    editor_ = box(scr_);
    lv_obj_set_size(editor_, kScreenW, kScreenH);
    fill(editor_, theme::kBg);

    lv_obj_t* top = box(editor_);
    lv_obj_set_size(top, kScreenW, kBarH);
    fill(top, theme::kSurface);
    lv_obj_t* ctx = chip(top, editorContext().c_str(), ac, FONT_S, 24);
    lv_obj_align(ctx, LV_ALIGN_LEFT_MID, 6, 0);
    lv_obj_t* name = text(top, FONT_M, theme::kText, r.label.c_str());
    lv_obj_align_to(name, ctx, LV_ALIGN_OUT_RIGHT_MID, 10, 0);

    edVal_ = text(editor_, FONT_XXL, theme::kText, "");
    lv_obj_set_width(edVal_, kScreenW - 20);
    lv_obj_set_style_text_align(edVal_, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(edVal_, LV_ALIGN_TOP_MID, 0, 46);

    edBar_ = nullptr;
    edSub_ = nullptr;
    if (r.def->kind == Kind::Range) {
      edBar_ = lv_bar_create(editor_);
      lv_obj_remove_style_all(edBar_);
      lv_obj_set_size(edBar_, kScreenW - 32, 14);
      fill(edBar_, theme::kSurface2);
      lv_obj_set_style_radius(edBar_, 7, 0);
      lv_obj_set_style_bg_color(edBar_, theme::c(ink(ac, theme::kMarkContrast)), LV_PART_INDICATOR);
      lv_obj_set_style_bg_opa(edBar_, LV_OPA_COVER, LV_PART_INDICATOR);
      lv_obj_set_style_radius(edBar_, 7, LV_PART_INDICATOR);
      lv_bar_set_range(edBar_, 0, 1000);
      lv_obj_align(edBar_, LV_ALIGN_TOP_MID, 0, 112);
    } else {
      edSub_ = text(editor_, FONT_S, theme::kMuted, "");
      lv_obj_align(edSub_, LV_ALIGN_TOP_MID, 0, 110);
      lv_obj_t* l = text(editor_, FONT_XL, ink(ac, theme::kLargeContrast), LV_SYMBOL_LEFT);
      lv_obj_align(l, LV_ALIGN_TOP_LEFT, 10, 58);
      lv_obj_t* rr = text(editor_, FONT_XL, ink(ac, theme::kLargeContrast), LV_SYMBOL_RIGHT);
      lv_obj_align(rr, LV_ALIGN_TOP_RIGHT, -10, 58);
    }
    lv_obj_t* hint = text(editor_, FONT_S, theme::kMuted, "Turn to change  -  press when done");
    lv_obj_align(hint, LV_ALIGN_BOTTOM_MID, 0, -8);
    updateEditor();
    lv_obj_fade_in(editor_, 120, 0);
  }

  void updateEditor() {
    if (!editor_ || editing_ < 0) return;
    const Row& r = rows_[editing_];
    char buf[32];
    formatValue(*r.def, r.get(), buf, sizeof buf);
    lv_obj_set_style_text_font(edVal_, fitFont(buf, kScreenW - (edBar_ ? 20 : 90), {FONT_XXL, FONT_XL, FONT_M}), 0);
    lv_label_set_text(edVal_, buf);
    if (edBar_) {
      const float span = r.def->max - r.def->min;
      lv_bar_set_value(edBar_, span > 0 ? static_cast<int32_t>((r.get() - r.def->min) / span * 1000) : 0, LV_ANIM_OFF);
    }
    if (edSub_ && r.def->optionCount > 0) {
      char s[24];
      snprintf(s, sizeof s, "%d of %d", static_cast<int>(std::lround(r.get() - r.def->min)) + 1, r.def->optionCount);
      lv_label_set_text(edSub_, s);
    }
  }

  void closeEditor() {
    if (!editor_) return;
    lv_obj_delete(editor_);
    editor_ = nullptr;
    editing_ = -1;
    refresh();
    applyFocus(false);
  }

  std::string title_;
  std::string titleChip_;
  uint32_t titleColor_ = theme::kMuted;
  uint32_t accent_ = theme::kAccent;
  uint32_t drawnAccent_ = theme::kAccent;  // the accent rows were last styled with
  std::vector<Row> rows_;
  int focus_ = 0;
  int editing_ = -1;
  lv_obj_t* scr_ = nullptr;
  lv_obj_t* list_ = nullptr;
  TitleBar bar_;
  lv_obj_t* editor_ = nullptr;
  lv_obj_t* edVal_ = nullptr;
  lv_obj_t* edBar_ = nullptr;
  lv_obj_t* edSub_ = nullptr;
};

// ------------------------------------------------------------ block screen --

class BlockScreen : public ListScreen {
 public:
  BlockScreen(int slot, int block) : slot_(slot), block_(block) {
    const BlockDef& d = blockDef(block);
    titleChip_ = d.tag;
    titleColor_ = d.color;
    accent_ = d.color;
    title_ = d.name;
  }

  void refresh() override {
    uint8_t now[16];
    const int n = blockParams(block_, gM.params, now);
    if (n != shownCount_ || memcmp(now, shown_, n) != 0) rebuildList();
    ListScreen::refresh();
  }

 protected:
  void buildRows() override {
    shownCount_ = blockParams(block_, gM.params, shown_);
    const BlockDef& bd = blockDef(block_);
    for (int i = 0; i < shownCount_; i++) {
      const int p = shown_[i];
      Row r;
      r.def = &paramDef(p);
      r.label = r.def->label;
      r.get = [p]() { return gM.params[p]; };
      r.set = [p](float v) {
        gM.params[p] = v;
        client::setParam(p, v);
      };
      if (p == bd.enableParam) r.label = "Power";
      rows_.push_back(std::move(r));
    }
  }

  std::string titleRight() override {
    if (!paramsReady()) return "loading";
    return blockEnabled(block_, gM.params) ? "ON" : "OFF";
  }
  std::string editorContext() override { return blockDef(block_).tag; }

 private:
  int slot_, block_;
  uint8_t shown_[16] = {};
  int shownCount_ = 0;
};

// ---------------------------------------------------------- preset picker --

class PresetPicker : public ListScreen {
 public:
  explicit PresetPicker(int slot) : slot_(slot) {
    titleChip_ = kSlotName[slot];
    titleColor_ = slotColor(slot);
    accent_ = titleColor_;
    title_ = "Load preset";
    focus_ = gM.state.slotPreset[slot] % kNumPresets;
  }

 protected:
  void buildRows() override {
    for (int i = 0; i < kNumPresets; i++) {
      Row r;
      char lbl[48];
      snprintf(lbl, sizeof lbl, "%02d  %s", i + 1, presetName(i));
      r.label = lbl;
      r.color = presetColor(i, accent_);
      r.dot = []() { return 1; };
      const int slot = slot_;
      r.value = [i]() -> std::string {
        std::string s;
        for (int k = 0; k < 3; k++)
          if (gM.state.slotPreset[k] == i) s += kSlotName[k];
        return s;
      };
      // Load and go straight back: the slot screen shows the new preset at
      // once (the model updates before the pedal answers), so no toast
      // covering the screen while the knob is wanted again.
      r.press = [i, slot]() {
        client::loadPreset(static_cast<Slot>(slot), i);
        pop();
      };
      rows_.push_back(std::move(r));
    }
  }

  std::string titleRight() override { return "into slot " + std::string(kSlotName[slot_]); }

 private:
  int slot_;
};

// ------------------------------------------------------------ slot screen --

class SlotScreen : public ListScreen {
 public:
  explicit SlotScreen(int slot) : slot_(slot) {
    titleChip_ = kSlotName[slot];
    focus_ = 0;
  }

  void build(lv_obj_t* scr) override {
    // Only the live preset can be edited, so opening a slot makes it live.
    if (gM.ready() && static_cast<int>(gM.state.currentSlot) != slot_) client::activateSlot(static_cast<Slot>(slot_));
    syncTitle();
    ListScreen::build(scr);
  }

  void refresh() override {
    syncTitle();
    ListScreen::refresh();
  }

 protected:
  void syncTitle() {
    const int p = gM.state.slotPreset[slot_];
    title_ = presetName(p);
    titleColor_ = slotColor(slot_);
    accent_ = titleColor_;
  }

  void buildRows() override {
    const int slot = slot_;
    Row pr;
    pr.label = "Preset";
    pr.arrow = true;
    pr.value = [slot]() {
      char b[8];
      snprintf(b, sizeof b, "%02d", gM.state.slotPreset[slot] + 1);
      return std::string(b);
    };
    pr.press = [slot]() { push(new PresetPicker(slot)); };
    rows_.push_back(std::move(pr));

    Row h;
    h.header = true;
    h.label = "SIGNAL CHAIN";
    rows_.push_back(std::move(h));

    for (int b = 0; b < B_COUNT; b++) {
      const BlockDef& d = blockDef(b);
      Row r;
      r.color = d.color;
      r.label = d.name;
      r.arrow = true;
      r.smallValue = true;
      r.value = [b]() -> std::string {
        if (!paramsReady()) return "...";
        char s[48];
        blockSummary(b, gM.params, s, sizeof s);
        return s;
      };
      r.dot = [b]() { return paramsReady() ? (blockEnabled(b, gM.params) ? 1 : 0) : -1; };
      r.press = [slot, b]() { push(new BlockScreen(slot, b)); };
      rows_.push_back(std::move(r));
    }
  }

  std::string titleRight() override {
    if (!gM.ready()) return "offline";
    char s[8];
    snprintf(s, sizeof s, "%02d", gM.state.slotPreset[slot_] + 1);
    return s;
  }

 private:
  int slot_;
};

// --------------------------------------------------------- colour screen --

// Panel colour calibration: turn until the swatches match their names.
class ColorScreen : public Screen {
 public:
  ColorScreen() : original_(settings().colorMode), mode_(settings().colorMode) {}

  void build(lv_obj_t* scr) override {
    TitleBar bar;
    bar.build(scr, LV_SYMBOL_EYE_OPEN, theme::kAccent);
    bar.set(LV_SYMBOL_EYE_OPEN, theme::kAccent, "Display colors", "");
    struct Sw { const char* name; uint32_t rgb; };
    // GREY catches a wrong byte order, which leaves white and black alone.
    static const Sw kSw[] = {
        {"RED", 0xFF0000}, {"GREEN", 0x00FF00}, {"BLUE", 0x0000FF}, {"GREY", 0x808080}, {"WHITE", 0xFFFFFF}};
    for (int i = 0; i < 5; i++) {
      lv_obj_t* s = box(scr);
      lv_obj_set_size(s, 58, 50);
      lv_obj_set_pos(s, 6 + i * 62, kBarH + 6);
      lv_obj_set_style_radius(s, 6, 0);
      fill(s, kSw[i].rgb);
      lv_obj_t* l = text(scr, FONT_S, theme::kText, kSw[i].name);
      lv_obj_align_to(l, s, LV_ALIGN_OUT_BOTTOM_MID, 0, 2);
    }
    mode_lbl_ = text(scr, FONT_M, theme::kText, "");
    lv_obj_align(mode_lbl_, LV_ALIGN_BOTTOM_MID, 0, -30);
    lv_obj_t* hint = text(scr, FONT_S, theme::kMuted, "Turn to cycle  -  press to keep");
    lv_obj_align(hint, LV_ALIGN_BOTTOM_MID, 0, -6);
  }

  void refresh() override {
    char s[40];
    snprintf(s, sizeof s, LV_SYMBOL_LEFT "  Mode %d of %d  " LV_SYMBOL_RIGHT, mode_ + 1, kColorModeCount);
    lv_label_set_text(mode_lbl_, s);
  }

  void input(const InputEvent& ev) override {
    switch (ev.type) {
      case InputType::Turn:
        mode_ = static_cast<uint8_t>((mode_ + kColorModeCount + (ev.steps > 0 ? 1 : -1)) % kColorModeCount);
        displaySetColorMode(mode_);
        refresh();
        break;
      case InputType::Press:
        settings().colorMode = mode_;
        settingsSave();
        toast("Colors saved", theme::kGood);
        pop();
        break;
      case InputType::Back:
      case InputType::LongPress:
        displaySetColorMode(original_);
        pop();
        break;
      default:
        break;
    }
  }

 private:
  uint8_t original_, mode_;
  lv_obj_t* mode_lbl_ = nullptr;
};

// ---------------------------------------------------------- phone screen --

// How to connect a phone: Wi-Fi join code, app address with PIN, Bluetooth.
class PhoneScreen : public Screen {
 public:
  void build(lv_obj_t* scr) override {
    scr_ = scr;
    bar_.build(scr, LV_SYMBOL_WIFI, theme::kAccent);
    body_ = box(scr);
    lv_obj_set_pos(body_, 0, kBarH);
    lv_obj_set_size(body_, kScreenW, kScreenH - kBarH);
    page_ = 0;
    buildPage();
  }

  void refresh() override {
    static const char* const kTitles[] = {"1  Join Wi-Fi", "2  Open the app", "3  Bluetooth"};
    char r[16];
    snprintf(r, sizeof r, "%d/3  " LV_SYMBOL_RIGHT, page_ + 1);
    bar_.set(LV_SYMBOL_WIFI, theme::kAccent, kTitles[page_], r);
    if (status_) {
      char s[48];
      if (page_ == 2) {
        snprintf(s, sizeof s, "%s", !net::bleOn() ? "Bluetooth is off" : net::bleConnected() ? "Connected" : "Waiting...");
      } else {
        snprintf(s, sizeof s, "%s", !net::wifiOn() ? "Wi-Fi is off" : net::wifiClients() ? "Phone connected" : "");
      }
      lv_label_set_text(status_, s);
      lv_obj_set_style_text_color(status_, theme::c(ink(strstr(s, "onnected") ? theme::kGood : theme::kWarn)), 0);
    }
  }

  void tick() override {
    if (millis() - lastPoll_ > 500) {
      lastPoll_ = millis();
      refresh();
    }
  }

  void input(const InputEvent& ev) override {
    switch (ev.type) {
      case InputType::Turn: {
        const int p = std::max(0, std::min(2, page_ + (ev.steps > 0 ? 1 : -1)));
        if (p != page_) {
          page_ = p;
          buildPage();
        }
        break;
      }
      case InputType::Press:
        if (page_ < 2) {
          page_++;
          buildPage();
        } else {
          pop();
        }
        break;
      case InputType::Back:
      case InputType::LongPress: pop(); break;
      default: break;
    }
  }

 private:
  lv_obj_t* qr(const std::string& data) {
    lv_obj_t* q = lv_qrcode_create(body_);
    lv_qrcode_set_size(q, 124);
    lv_qrcode_set_dark_color(q, lv_color_black());
    lv_qrcode_set_light_color(q, lv_color_white());
    lv_qrcode_update(q, data.c_str(), data.size());
    lv_obj_set_style_border_color(q, lv_color_white(), 0);
    lv_obj_set_style_border_width(q, 5, 0);
    lv_obj_set_pos(q, 6, 2);
    return q;
  }

  // Label + big value pair in the right column.
  void field(int y, const char* label, const char* value, const lv_font_t* font = FONT_M) {
    lv_obj_t* l = text(body_, FONT_S, theme::kMuted, label);
    lv_obj_set_pos(l, 148, y);
    lv_obj_t* v = text(body_, fitFont(value, 166, {font, FONT_M, FONT_S}), theme::kText, value);
    lv_label_set_long_mode(v, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_width(v, 168);
    lv_obj_set_pos(v, 148, y + 18);
  }

  void buildPage() {
    lv_obj_clean(body_);
    status_ = nullptr;
    const Settings& s = settings();
    if (page_ == 0) {
      qr(std::string("WIFI:T:WPA;S:") + net::ssid() + ";P:" + s.wifiPass + ";;");
      field(4, "Network", net::ssid());
      field(50, "Password", s.wifiPass, FONT_L);
    } else if (page_ == 1) {
      qr(std::string("http://") + net::address() + "/#pin=" + s.pin);
      field(4, "Address", net::address());
      field(50, "PIN", s.pin, FONT_XL);
    } else {
      lv_obj_t* t = text(body_, FONT_M, theme::kText,
                         "In the app, tap Bluetooth and pick this name. Pairing shows a code here.");
      lv_label_set_long_mode(t, LV_LABEL_LONG_MODE_WRAP);
      lv_obj_set_width(t, 300);
      lv_obj_set_pos(t, 10, 6);
      field(76, "Name", net::bleName());
      lv_obj_set_x(lv_obj_get_child(body_, -1), 10);
      lv_obj_set_x(lv_obj_get_child(body_, -2), 10);
    }
    status_ = text(body_, FONT_S, theme::kWarn, "");
    lv_obj_set_pos(status_, page_ == 2 ? 180 : 148, 112);
    refresh();
  }

  lv_obj_t* scr_ = nullptr;
  lv_obj_t* body_ = nullptr;
  lv_obj_t* status_ = nullptr;
  TitleBar bar_;
  int page_ = 0;
  uint32_t lastPoll_ = 0;
};

// ------------------------------------------------------- settings screen --

const ParamDef kBrightnessDef = {"Brightness", 5, 100, 5, Kind::Range, "%", 0, nullptr, 0};
const char* const kOffOn[] = {"Off", "On"};
const ParamDef kOnOffDef = {"", 0, 1, 1, Kind::Switch, "", 0, kOffOn, 2};

class SettingsScreen : public ListScreen {
 public:
  SettingsScreen() {
    title_ = "Settings";
    titleChip_ = LV_SYMBOL_SETTINGS;
    titleColor_ = theme::kAccent;
    accent_ = theme::kAccent;
  }
  ~SettingsScreen() override {
    if (dirty_) settingsSave();
  }
  std::string editorContext() override { return LV_SYMBOL_SETTINGS; }

 protected:
  void header(const char* label) {
    Row h;
    h.header = true;
    h.label = label;
    rows_.push_back(std::move(h));
  }

  void toggle(const char* label, std::function<bool()> get, std::function<void(bool)> set) {
    Row r;
    r.def = &kOnOffDef;
    r.label = label;
    r.get = [get]() { return get() ? 1.0f : 0.0f; };
    r.set = [this, set](float v) {
      set(v >= 0.5f);
      dirty_ = true;
    };
    rows_.push_back(std::move(r));
  }

  void link(const char* label, std::function<std::string()> value, std::function<void()> press) {
    Row r;
    r.label = label;
    r.arrow = true;
    r.value = std::move(value);
    r.press = std::move(press);
    rows_.push_back(std::move(r));
  }

  void buildRows() override {
    header("PEDAL");
    for (int g : {G_MASTER_VOLUME, G_INPUT_TRIM, G_BYPASS, G_TEMPO_SOURCE, G_BPM, G_TUNING_REF, G_CAB_SIM_BYPASS,
                  G_DIRECT_MONITOR}) {
      Row r;
      r.def = &globalDef(g);
      r.label = r.def->label;
      r.get = [g]() { return globalFromModel(g); };
      r.set = [g](float v) { client::setGlobal(g, v); };
      rows_.push_back(std::move(r));
    }

    header("PHONE");
    link("Connect phone", []() { return std::string(); }, []() { push(new PhoneScreen()); });
    toggle("Wi-Fi", []() { return net::wifiOn(); }, [](bool on) { net::setWifi(on); });
    toggle("Bluetooth", []() { return net::bleOn(); }, [](bool on) { net::setBle(on); });
    link("New password", []() { return std::string(); }, []() {
      settingsNewSecrets();
      if (net::wifiOn()) {
        net::setWifi(false);
        net::setWifi(true);
      }
      toast("New Wi-Fi password + PIN", theme::kWarn);
    });

    header("DISPLAY");
    {
      Row r;
      r.def = &kBrightnessDef;
      r.label = r.def->label;
      r.get = []() { return static_cast<float>(settings().brightness); };
      r.set = [this](float v) {
        settings().brightness = static_cast<uint8_t>(v);
        displaySetBrightness(settings().brightness);
        dirty_ = true;
      };
      rows_.push_back(std::move(r));
    }
    link("Colors", []() {
      char s[12];
      snprintf(s, sizeof s, "Mode %d", settings().colorMode + 1);
      return std::string(s);
    }, []() { push(new ColorScreen()); });
    toggle("Flip screen", []() { return settings().flipScreen; }, [](bool on) {
      settings().flipScreen = on;
      displaySetFlipped(on);
    });
    toggle("Reverse knob", []() { return settings().reverseKnob; }, [](bool on) {
      settings().reverseKnob = on;
      inputSetReversed(on);
    });

    header("PEDAL LINK");
    link("Resync", []() { return std::string(); }, []() {
      client::resync();
      toast("Resyncing...", theme::kWarn);
    });
    auto info = [this](const char* label, std::function<std::string()> f) {
      Row r;
      r.label = label;
      r.value = std::move(f);
      r.smallValue = true;
      rows_.push_back(std::move(r));
    };
    info("Status", []() {
      return gBoot.simulator ? std::string("Simulator") : std::string(UsbTransport::status());
    });
    info("Sync", []() { return std::string(phaseName(gM.phase)); });
    info("Frames", []() {
      char b[32];
      snprintf(b, sizeof b, "%lu ok  %lu bad", static_cast<unsigned long>(gM.framesRx),
               static_cast<unsigned long>(gM.frameErrors));
      return std::string(b);
    });
    info("Firmware", []() { return std::string(FW_VERSION); });
  }

 private:
  bool dirty_ = false;
};

// ------------------------------------------------------------ home screen --

// Three slot tabs across the top, the focused slot's preset name large in
// the middle, status and settings along the bottom.
class HomeScreen : public Screen {
 public:
  HomeScreen() {
    if (gM.haveState && settings().startOnLiveSlot) focus_ = static_cast<int>(gM.state.currentSlot);
  }

  void build(lv_obj_t* scr) override {
    for (int i = 0; i < 3; i++) {
      Tab& t = tabs_[i];
      t.obj = box(scr);
      lv_obj_set_pos(t.obj, 5 + i * 105, 5);
      lv_obj_set_size(t.obj, 100, 58);
      lv_obj_set_style_radius(t.obj, 10, 0);
      lv_obj_set_style_border_width(t.obj, 2, 0);
      lv_obj_set_style_outline_color(t.obj, theme::c(theme::kFocus), 0);
      lv_obj_set_style_outline_pad(t.obj, 2, 0);
      t.letter = text(t.obj, FONT_XL, theme::kSlotColor[i], kSlotName[i]);
      lv_obj_align(t.letter, LV_ALIGN_LEFT_MID, 10, 0);
      t.num = text(t.obj, FONT_L, theme::kText, "--");
      lv_obj_align(t.num, LV_ALIGN_RIGHT_MID, -10, 1);
    }

    name_ = text(scr, FONT_XL, theme::kText, "");
    lv_label_set_long_mode(name_, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_width(name_, kScreenW - 20);
    lv_obj_set_pos(name_, 10, 74);
    hint_ = text(scr, FONT_S, theme::kMuted, "");
    lv_obj_set_pos(hint_, 10, 108);

    // Bottom bar: status dot + text | volume / bypass | phone | gear
    lv_obj_t* bottom = box(scr);
    lv_obj_set_size(bottom, kScreenW, 36);
    lv_obj_align(bottom, LV_ALIGN_BOTTOM_MID, 0, 0);
    fill(bottom, theme::kSurface);
    dot_ = box(bottom);
    lv_obj_set_size(dot_, 12, 12);
    lv_obj_set_style_radius(dot_, LV_RADIUS_CIRCLE, 0);
    lv_obj_align(dot_, LV_ALIGN_LEFT_MID, 10, 0);
    status_ = text(bottom, FONT_M, theme::kText, "");
    lv_label_set_long_mode(status_, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_width(status_, 186);
    lv_obj_align(status_, LV_ALIGN_LEFT_MID, 30, 0);
    phone_ = text(bottom, FONT_M, ink(theme::kAccent), "");
    lv_obj_align(phone_, LV_ALIGN_RIGHT_MID, -56, 0);
    gear_ = box(bottom);
    lv_obj_set_size(gear_, 44, 30);
    lv_obj_set_style_radius(gear_, 8, 0);
    lv_obj_align(gear_, LV_ALIGN_RIGHT_MID, -4, 0);
    lv_obj_set_style_outline_color(gear_, theme::c(theme::kFocus), 0);
    gearIcon_ = text(gear_, FONT_M, theme::kMuted, LV_SYMBOL_SETTINGS);
    lv_obj_center(gearIcon_);
  }

  void refresh() override {
    const bool ready = gM.ready();
    const int live = static_cast<int>(gM.state.currentSlot);
    // Live slot changed elsewhere (phone, pedal): focus follows it.
    if (ready && live != lastLive_) {
      if (lastLive_ >= 0 && focus_ < 3) focus_ = live;
      lastLive_ = live;
    }
    for (int i = 0; i < 3; i++) {
      Tab& t = tabs_[i];
      const bool isLive = ready && live == i;
      const uint32_t col = slotColor(i);
      const uint32_t liveFill = paint(col, theme::kLargeContrast);  // tab text is 24-28 px
      if (gM.haveState) {
        char n[8];
        snprintf(n, sizeof n, "%02d", gM.state.slotPreset[i] + 1);
        lv_label_set_text(t.num, n);
      } else {
        lv_label_set_text(t.num, "--");
      }
      fill(t.obj, isLive ? liveFill : theme::kSurface);
      lv_obj_set_style_border_color(t.obj, theme::c(isLive ? liveFill : theme::kBorder), 0);
      const uint32_t fg = isLive ? theme::onColor(liveFill) : ink(col, theme::kLargeContrast);
      lv_obj_set_style_text_color(t.letter, theme::c(fg), 0);
      lv_obj_set_style_text_color(t.num, theme::c(isLive ? fg : theme::kText), 0);
      lv_obj_set_style_outline_width(t.obj, focus_ == i ? 3 : 0, 0);
    }

    // Middle: what the focused item is and what pressing does.
    const char* hint = "";
    if (focus_ == 3) {
      lv_label_set_text(name_, "Settings");
      lv_obj_set_style_text_color(name_, theme::c(theme::kText), 0);
      hint = "Pedal, phone, display";
    } else if (!gM.haveState) {
      lv_label_set_text(name_, gM.phase == Phase::Disconnected ? "No pedal" : "Connecting...");
      lv_obj_set_style_text_color(name_, theme::c(theme::kMuted), 0);
    } else {
      const char* n = presetName(gM.state.slotPreset[focus_]);
      lv_obj_set_style_text_font(name_, fitFont(n, kScreenW - 20, {FONT_XL, FONT_L}), 0);
      lv_label_set_text(name_, n);
      lv_obj_set_style_text_color(name_, theme::c(theme::kText), 0);
      hint = !ready ? "" : live == focus_ ? "Press to edit this sound" : "Press to play  -  hold to edit";
    }
    lv_label_set_text(hint_, hint);

    // Bottom bar.
    char s[64];
    uint32_t dot = theme::kGood, sc = theme::kText;
    if (ready && gM.state.bypass) {
      snprintf(s, sizeof s, "BYPASS");
      dot = sc = theme::kBad;
    } else if (ready) {
      if (gM.haveMasterVolume) snprintf(s, sizeof s, "Volume %.1f", static_cast<double>(gM.masterVolume));
      else snprintf(s, sizeof s, "Ready");
    } else {
      dot = gM.phase == Phase::Disconnected ? theme::kBad : theme::kWarn;
      sc = theme::kMuted;
      switch (gM.phase) {
        case Phase::Disconnected:
          snprintf(s, sizeof s, "%s", gBoot.simulator ? "Simulator offline" : UsbTransport::status());
          break;
        case Phase::Names: snprintf(s, sizeof s, "Presets %d/%d", gM.namesLoaded, kNumPresets); break;
        default: snprintf(s, sizeof s, "Connecting...");
      }
    }
    fill(dot_, dot);
    lv_label_set_text(status_, s);
    lv_obj_set_style_text_color(status_, theme::c(ink(sc)), 0);

    std::string ph;
    if (net::wifiClients() > 0) ph += LV_SYMBOL_WIFI;
    if (net::bleConnected()) ph += (ph.empty() ? "" : " ") + std::string(LV_SYMBOL_BLUETOOTH);
    lv_label_set_text(phone_, ph.c_str());

    const bool gf = focus_ == 3;
    fill(gear_, gf ? theme::kText : theme::kSurface);
    lv_obj_set_style_text_color(gearIcon_, theme::c(gf ? theme::kBg : theme::kMuted), 0);
  }

  void tick() override {
    // Phone links change outside the model: poll them for the status icons.
    if (millis() - lastPoll_ > 700) {
      lastPoll_ = millis();
      const int links = net::wifiClients() * 2 + (net::bleConnected() ? 1 : 0);
      if (links != lastLinks_) {
        lastLinks_ = links;
        refresh();
      }
    }
  }

  void input(const InputEvent& ev) override {
    switch (ev.type) {
      case InputType::Turn:
        focus_ = std::max(0, std::min(3, focus_ + ev.steps));
        refresh();
        break;
      case InputType::Press:
        if (focus_ == 3) {
          push(new SettingsScreen());
        } else if (!gM.ready()) {
          toast("No pedal connected", theme::kBad);
        } else if (static_cast<int>(gM.state.currentSlot) != focus_) {
          client::activateSlot(static_cast<Slot>(focus_));
        } else {
          push(new SlotScreen(focus_));
        }
        break;
      case InputType::LongPress:
        if (focus_ < 3 && gM.ready()) push(new SlotScreen(focus_));
        break;
      default:
        break;
    }
  }

 private:
  struct Tab {
    lv_obj_t *obj, *letter, *num;
  };
  Tab tabs_[3] = {};
  lv_obj_t *name_ = nullptr, *hint_ = nullptr, *dot_ = nullptr, *status_ = nullptr, *phone_ = nullptr;
  lv_obj_t *gear_ = nullptr, *gearIcon_ = nullptr;
  int focus_ = 0;
  uint32_t lastPoll_ = 0;
  int lastLinks_ = -1;
  int lastLive_ = -1;
};

// ---------------------------------------------------------- splash screen --

class SplashScreen : public Screen {
 public:
  void build(lv_obj_t* scr) override {
    start_ = millis();
    for (int i = 0; i < 3; i++) {
      lv_obj_t* b = box(scr);
      lv_obj_set_size(b, 14, 46);
      lv_obj_set_style_radius(b, 4, 0);
      fill(b, theme::kSlotColor[i]);
      lv_obj_set_pos(b, 40 + i * 20, 44);
    }
    lv_obj_t* t1 = text(scr, FONT_XL, theme::kText, "TONEX ONE");
    lv_obj_set_pos(t1, 112, 40);
    lv_obj_t* t2 = text(scr, FONT_M, theme::kMuted, "knob controller");
    lv_obj_set_pos(t2, 112, 72);
    lv_obj_t* t3 = text(scr, FONT_S, ink(gBoot.simulator ? theme::kWarn : theme::kMuted), "");
    lv_label_set_text_fmt(t3, "v%s  -  %s", FW_VERSION, gBoot.mode);
    lv_obj_align(t3, LV_ALIGN_BOTTOM_MID, 0, -12);
  }
  void refresh() override {}
  void input(const InputEvent&) override { start_ = 0; }
  void tick() override {
    if (millis() - start_ > 1400) replaceAll(new HomeScreen());
  }

 private:
  uint32_t start_ = 0;
};

// ----------------------------------------------------- Bluetooth pairing --

// Shown over everything while a phone is pairing: the code to type there.
class PairingOverlay {
 public:
  void update() {
    const uint32_t key = net::blePasskey();
    if (key == shown_) return;
    shown_ = key;
    if (obj_) {
      lv_obj_delete(obj_);
      obj_ = nullptr;
    }
    if (!key) return;
    obj_ = box(lv_layer_top());
    lv_obj_set_size(obj_, kScreenW, kScreenH);
    fill(obj_, theme::kBg);
    lv_obj_t* t = text(obj_, FONT_M, ink(theme::kAccent), LV_SYMBOL_BLUETOOTH "  Pairing a phone");
    lv_obj_align(t, LV_ALIGN_TOP_MID, 0, 12);
    char code[12];
    snprintf(code, sizeof code, "%06lu", static_cast<unsigned long>(key % 1000000));
    lv_obj_t* c = text(obj_, FONT_XXL, theme::kText, code);
    lv_obj_align(c, LV_ALIGN_CENTER, 0, 0);
    lv_obj_t* h = text(obj_, FONT_S, theme::kMuted, "Type this code on the phone");
    lv_obj_align(h, LV_ALIGN_BOTTOM_MID, 0, -14);
  }

 private:
  uint32_t shown_ = 0;
  lv_obj_t* obj_ = nullptr;
};
PairingOverlay gPairing;

// The ambient LED in a screen colour: the WS2812 is linear, screen colours
// are sRGB, so decode them first or every hue washes towards white (orange
// shows as yellow). Then scale so the brightest channel is `level`: dark
// preset colours keep their hue instead of rounding down to a few steps.
uint32_t ledColor(uint32_t rgb, uint8_t level) {
  float lin[3];
  float top = 0;
  for (int i = 0; i < 3; ++i) {
    lin[i] = powf(((rgb >> (16 - 8 * i)) & 0xFF) / 255.0f, 2.2f);
    top = std::max(top, lin[i]);
  }
  if (top <= 0) return 0;
  uint32_t out = 0;
  for (int i = 0; i < 3; ++i) out = (out << 8) | static_cast<uint32_t>(lroundf(lin[i] / top * level));
  return out;
}

void updateLed() {
  if (gM.version == gLastLedVersion) return;
  gLastLedVersion = gM.version;
  uint32_t c = 0;
  if (gM.ready() && gM.haveState) {
    // The live preset's colour, as the screen and the app show it.
    c = gM.state.bypass ? 0x200000 : ledColor(slotColor(static_cast<int>(gM.state.currentSlot)), 64);
  } else if (gM.phase != Phase::Disconnected) {
    c = 0x100800;
  }
  static uint32_t shown = 0xFFFFFFFF;
  if (c == shown) return;
  shown = c;
  logf("led", "#%06lX", static_cast<unsigned long>(c));
  // This board's LED takes RGB, not the WS2812B's usual GRB (red showed green).
  rgbLedWriteOrdered(PIN_RGB_LED, LED_COLOR_ORDER_RGB, (c >> 16) & 0xFF, (c >> 8) & 0xFF, c & 0xFF);
}

}  // namespace

void init(const BootInfo& info) {
  gBoot = info;
  client::snapshot(gM, 0xFFFFFFFE);
  gSeen = gM.version;
  gStack.emplace_back(new SplashScreen());
  showTop(LV_SCREEN_LOAD_ANIM_NONE);
}

void loop() {
  gRetired.reset();
  if (client::snapshot(gM, gSeen)) {
    gSeen = gM.version;
    if (!gStack.empty()) gStack.back()->refresh();
    updateLed();
  }
  gPairing.update();
  const InputEvent ev = inputPoll();
  if (ev.type == InputType::BackLong) {
    // Anywhere: hold BOOT to toggle bypass. Not on the hub (no screen): there
    // a 10 s hold forgets every paired device (net.cpp), and a bypass
    // toggled on the way, unseen, would mute the pedal.
#ifndef KNOB_HUB
    if (gM.ready()) {
      const bool b = !gM.state.bypass;
      client::setGlobal(G_BYPASS, b ? 1 : 0);
      toast(b ? "BYPASS" : "ACTIVE", b ? theme::kBad : theme::kGood);
    }
#endif
  } else if (ev.type != InputType::None && !gStack.empty()) {
    gStack.back()->input(ev);
  }
  if (!gStack.empty()) gStack.back()->tick();
  displayTick();
}

}  // namespace ui
