// The remote's screens (240x240, touch):
//   Connect   pick a hub to pair with, or wait for the paired one
//   Keypad    the hub's 6-digit pairing code
//   Main      slots A/B/C, the live preset; Bypass, Presets, Volume below
//   Picker    load one of the 20 presets into a slot
//   Preset    the live preset's signal chain (second tap on the live slot)
//   Block     one block's parameters
//   Param     one parameter: slider and -/+ one step, a switch, or a list
//   Volume    master volume, full screen
//   Settings  brightness, the hub's pairing window, another hub, forget it
//   Brightness  the screen's, full screen (saved)
// Buttons: PLUS next slot, BOOT bypass, PWR back (hold: power off).
#include "remote/ui.h"

#include <Arduino.h>
#include <Preferences.h>
#include <lvgl.h>

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

#include "log.h"
#include "remote/board.h"
#include "remote/link.h"
#include "remote/model.h"
#include "ui/theme.h"
#include "version.h"

namespace ui {
namespace {

using remote::model;
constexpr int W = board::kScreenW, H = board::kScreenH;
constexpr int kHeaderH = 42;

enum class Scr : uint8_t {
  Connect, Keypad, Main, Picker, Preset, Block, Param, Volume, Settings, Brightness, DimAfter, OffAfter, SleepAfter,
  Buttons, ButtonPick
};
Scr gScr = Scr::Connect;
bool gDirty = true;  // rebuild the screen
int gPickSlot = 0;   // Picker: the slot to load into
int gBlock = 0;      // Block: which one
int gParam = 0;      // Param: which one
size_t gKeyHub = 0;  // Keypad: found()[i]
std::string gCode;   // Keypad: digits so far
bool gForgetArmed = false;

Scr parentOf(Scr s) {
  switch (s) {
    case Scr::Block: return Scr::Preset;
    case Scr::Param: return Scr::Block;
    case Scr::Brightness:
    case Scr::DimAfter:
    case Scr::OffAfter:
    case Scr::SleepAfter:
    case Scr::Buttons: return Scr::Settings;
    case Scr::ButtonPick: return Scr::Buttons;
    default: return Scr::Main;
  }
}

// ---- brightness (its own namespace: forgetting the hub clears "remote") ----

remote::Def brightnessDef() {
  remote::Def d;
  d.name = "Brightness";
  d.unit = "%";
  d.min = 10;  // never black: the screen is the only way to set it back
  d.max = 100;
  d.step = 5;
  d.decimals = 0;
  return d;
}
const remote::Def kBrightness = brightnessDef();
float gBrightness = 80;
uint32_t gBrightnessSeq = 0;  // bumped on a change: the editor redraws

void loadBrightness() {
  Preferences p;
  p.begin("remoteui", true);
  gBrightness = kBrightness.snap(p.getUChar("bright", 80));
  p.end();
}

void setBrightness(float v) {
  v = kBrightness.snap(v);
  if (v == gBrightness) return;
  gBrightness = v;
  gBrightnessSeq++;
  board::setBrightness(static_cast<uint8_t>(v));
  Preferences p;
  p.begin("remoteui", false);
  p.putUChar("bright", static_cast<uint8_t>(v));
  p.end();
}

// ---- screen saver: dim, then dark, after a while untouched ----

constexpr uint16_t kDimSecs[] = {0, 15, 30, 60, 120, 300};
constexpr uint16_t kOffSecs[] = {0, 60, 120, 300, 600, 1800};
constexpr uint16_t kSleepSecs[] = {0, 900, 1800, 3600, 7200};
constexpr int kDimDefault = 3, kOffDefault = 3, kSleepDefault = 2;  // 1 min, 5 min, 30 min

remote::Def choiceDef(const char* name, const uint16_t* secs, size_t n) {
  remote::Def d;
  d.name = name;
  d.kind = remote::Kind::Select;
  d.min = 0;
  d.max = static_cast<float>(n - 1);
  d.step = 1;
  d.decimals = 0;
  for (size_t i = 0; i < n; i++) {
    char t[16];
    if (!secs[i]) snprintf(t, sizeof t, "Never");
    else if (secs[i] < 60) snprintf(t, sizeof t, "%u s", secs[i]);
    else if (secs[i] >= 3600) snprintf(t, sizeof t, "%u h", secs[i] / 3600);
    else snprintf(t, sizeof t, "%u min", secs[i] / 60);
    d.options.push_back(t);
  }
  return d;
}
const remote::Def kDimAfter = choiceDef("Dim after", kDimSecs, sizeof kDimSecs / sizeof *kDimSecs);
const remote::Def kOffAfter = choiceDef("Screen off after", kOffSecs, sizeof kOffSecs / sizeof *kOffSecs);
const remote::Def kSleepAfter = choiceDef("Sleep after", kSleepSecs, sizeof kSleepSecs / sizeof *kSleepSecs);
float gDimAfter = kDimDefault, gOffAfter = kOffDefault, gSleepAfter = kSleepDefault;  // indexes into the lists

void loadSaver() {
  Preferences p;
  p.begin("remoteui", true);
  gDimAfter = kDimAfter.snap(p.getUChar("dim", kDimDefault));
  gOffAfter = kOffAfter.snap(p.getUChar("off", kOffDefault));
  gSleepAfter = kSleepAfter.snap(p.getUChar("sleep", kSleepDefault));
  p.end();
}

void setSaver(float& field, const remote::Def& d, const char* key, float v) {
  v = d.snap(v);
  if (v == field) return;
  field = v;
  gBrightnessSeq++;  // the open list redraws
  Preferences p;
  p.begin("remoteui", false);
  p.putUChar(key, static_cast<uint8_t>(v));
  p.end();
}

// ---- what BOOT and PLUS do (PWR is fixed: back, hold to power off) ----

enum Action : uint8_t {
  kNothing, kBypass, kNextSlot, kPrevSlot, kSlotA, kSlotB, kSlotC, kVolUp, kVolDown, kNextPreset, kPrevPreset,
  kVolumeScreen, kActions
};
const char* const kActionNames[kActions] = {"Nothing",     "Bypass on/off",   "Next slot",      "Previous slot",
                                            "Slot A",      "Slot B",          "Slot C",         "Volume +1",
                                            "Volume -1",   "Next preset",     "Previous preset", "Volume screen"};
constexpr float kButtonVolStep = 1.0f;  // a press is a bigger step than the editor's 0.1

// The four configurable presses: BOOT press, BOOT hold, PLUS press, PLUS hold.
constexpr int kButtonSlots = 4;
const char* const kButtonNames[kButtonSlots] = {"BOOT press", "BOOT hold", "PLUS press", "PLUS hold"};
const char* const kButtonKeys[kButtonSlots] = {"bs", "bl", "ps", "pl"};
constexpr uint8_t kButtonDefaults[kButtonSlots] = {kBypass, kNothing, kNextSlot, kPrevSlot};
float gButton[kButtonSlots] = {kBypass, kNothing, kNextSlot, kPrevSlot};
int gButtonPick = 0;  // ButtonPick: which of the four

remote::Def actionDef(const char* name) {
  remote::Def d;
  d.name = name;
  d.kind = remote::Kind::Select;
  d.min = 0;
  d.max = kActions - 1;
  d.step = 1;
  d.decimals = 0;
  for (int i = 0; i < kActions; i++) d.options.push_back(kActionNames[i]);
  return d;
}
const remote::Def kButtonDef[kButtonSlots] = {actionDef(kButtonNames[0]), actionDef(kButtonNames[1]),
                                              actionDef(kButtonNames[2]), actionDef(kButtonNames[3])};

void loadButtons() {
  Preferences p;
  p.begin("remoteui", true);
  for (int i = 0; i < kButtonSlots; i++) gButton[i] = kButtonDef[i].snap(p.getUChar(kButtonKeys[i], kButtonDefaults[i]));
  p.end();
}

void setButton(int i, float v) {
  v = kButtonDef[i].snap(v);
  if (v == gButton[i]) return;
  gButton[i] = v;
  gBrightnessSeq++;  // the open list redraws
  Preferences p;
  p.begin("remoteui", false);
  p.putUChar(kButtonKeys[i], static_cast<uint8_t>(v));
  p.end();
  logf("UI", "%s: %s", kButtonNames[i], kActionNames[static_cast<int>(v)]);
}

void go(Scr s);

void runAction(int a) {
  const auto& m = model();
  if (a == kNothing || !m.haveSlots) return;
  switch (a) {
    case kBypass: remote::setBypass(!m.bypass); break;
    case kNextSlot: remote::activateSlot((m.current + 1) % 3); break;
    case kPrevSlot: remote::activateSlot((m.current + 2) % 3); break;
    case kSlotA: remote::activateSlot(0); break;
    case kSlotB: remote::activateSlot(1); break;
    case kSlotC: remote::activateSlot(2); break;
    case kVolUp: remote::setVolume(m.volume + kButtonVolStep); break;
    case kVolDown: remote::setVolume(m.volume - kButtonVolStep); break;
    case kNextPreset: remote::loadPreset(m.current, (m.slots[m.current] + 1) % remote::kPresets); break;
    case kPrevPreset:
      remote::loadPreset(m.current, (m.slots[m.current] + remote::kPresets - 1) % remote::kPresets);
      break;
    case kVolumeScreen: go(Scr::Volume); break;
    default: break;
  }
}

enum class Lit : uint8_t { Awake, Dim, Off };
Lit gLit = Lit::Awake;

// From how long it has been untouched: full, dimmed (a quarter, at least 3 %)
// or dark. The press that wakes it only wakes it (board::setAsleep).
void screenSaver() {
  const uint32_t idle = board::idleMs();
  // Deep sleep after a long while untouched: Bluetooth off, about nothing
  // drawn; PWR or PLUS wakes it (a restart that reconnects in about 1 s).
  // Not while plugged into a computer (its console).
  const uint32_t sleepMs = kSleepSecs[static_cast<int>(gSleepAfter)] * 1000u;
  if (sleepMs && idle >= sleepMs && !board::usbHost()) {
    hublink::stop();
    board::deepSleep();
  }
  const uint32_t dimMs = kDimSecs[static_cast<int>(gDimAfter)] * 1000u;
  const uint32_t offMs = kOffSecs[static_cast<int>(gOffAfter)] * 1000u;
  const Lit want = offMs && idle >= offMs ? Lit::Off : dimMs && idle >= dimMs ? Lit::Dim : Lit::Awake;
  if (want == gLit) return;
  gLit = want;
  board::setAsleep(want != Lit::Awake);
  const int full = static_cast<int>(gBrightness);
  board::setBrightness(static_cast<uint8_t>(want == Lit::Off ? 0 : want == Lit::Dim ? std::max(3, full / 4) : full));
  logf("UI", "screen %s", want == Lit::Off ? "off" : want == Lit::Dim ? "dimmed" : "on");
}

// ---- helpers ----

uint32_t ink(uint32_t rgb, float target = theme::kTextContrast) {
  return theme::readable(rgb, theme::kSurface2, target);
}
uint32_t paint(uint32_t rgb) { return theme::fillFor(rgb, theme::kTextContrast); }

lv_obj_t* box(lv_obj_t* parent) {
  lv_obj_t* o = lv_obj_create(parent);
  lv_obj_remove_style_all(o);
  lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
  return o;
}

lv_obj_t* text(lv_obj_t* parent, const lv_font_t* font, uint32_t color, const char* s = "") {
  lv_obj_t* l = lv_label_create(parent);
  lv_obj_set_style_text_font(l, font, 0);
  lv_obj_set_style_text_color(l, theme::c(color), 0);
  lv_label_set_text(l, s);
  return l;
}

// A label that stays inside `w` pixels: wrapped, or cut with "..."
lv_obj_t* fitText(lv_obj_t* parent, const lv_font_t* font, uint32_t color, const char* s, int w, bool wrap) {
  lv_obj_t* l = text(parent, font, color, s);
  lv_obj_set_width(l, w);
  lv_label_set_long_mode(l, wrap ? LV_LABEL_LONG_WRAP : LV_LABEL_LONG_DOT);
  // "..." needs a fixed height: else the label just wraps onto more lines.
  if (!wrap) lv_obj_set_height(l, lv_font_get_line_height(font));
  return l;
}

void fill(lv_obj_t* o, uint32_t color) {
  lv_obj_set_style_bg_color(o, theme::c(color), 0);
  lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
}

void pressable(lv_obj_t* o, uint32_t bg, lv_event_cb_t cb, intptr_t arg) {
  fill(o, bg);
  lv_obj_set_style_bg_color(o, theme::c(theme::mix(bg, 0xFFFFFF, 48)), LV_STATE_PRESSED);
  lv_obj_add_flag(o, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(o, cb, LV_EVENT_CLICKED, reinterpret_cast<void*>(arg));
}

uint32_t textOn(uint32_t bg) { return theme::onColor(bg) == 0 ? 0x000000 : theme::kText; }

// A tappable rounded button at a fixed place; `cb` gets `arg` back.
lv_obj_t* button(lv_obj_t* parent, int x, int y, int w, int h, const char* label, uint32_t bg, lv_event_cb_t cb,
                 intptr_t arg = 0, const lv_font_t* font = FONT_M) {
  lv_obj_t* b = box(parent);
  lv_obj_set_pos(b, x, y);
  lv_obj_set_size(b, w, h);
  lv_obj_set_style_radius(b, 10, 0);
  pressable(b, bg, cb, arg);
  if (label && *label) {
    lv_obj_t* l = fitText(b, font, textOn(bg), label, w - 12, false);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_center(l);
  }
  return b;
}

// A full-width button in a column: as tall as its (wrapped) label needs.
lv_obj_t* rowButton(lv_obj_t* col, const char* label, uint32_t bg, lv_event_cb_t cb, intptr_t arg = 0,
                    lv_obj_t** lblOut = nullptr) {
  lv_obj_t* b = box(col);
  lv_obj_set_size(b, LV_PCT(100), LV_SIZE_CONTENT);
  lv_obj_set_style_min_height(b, 44, 0);
  lv_obj_set_style_radius(b, 10, 0);
  lv_obj_set_style_pad_ver(b, 10, 0);
  lv_obj_set_style_pad_hor(b, 10, 0);
  pressable(b, bg, cb, arg);
  lv_obj_t* l = text(b, FONT_M, textOn(bg), label);
  lv_obj_set_width(l, LV_PCT(100));
  lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
  lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_center(l);
  if (lblOut) *lblOut = l;
  return b;
}

// A scrolling column from `y` to the bottom: its children never overlap.
lv_obj_t* column(lv_obj_t* scr, int y, int gap = 8) {
  lv_obj_t* c = lv_obj_create(scr);
  lv_obj_remove_style_all(c);
  lv_obj_set_pos(c, 0, y);
  lv_obj_set_size(c, W, H - y);
  lv_obj_set_flex_flow(c, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_style_pad_row(c, gap, 0);
  lv_obj_set_style_pad_hor(c, 6, 0);
  lv_obj_set_style_pad_bottom(c, 10, 0);
  lv_obj_set_scroll_dir(c, LV_DIR_VER);
  lv_obj_set_scrollbar_mode(c, LV_SCROLLBAR_MODE_ACTIVE);
  return c;
}

lv_obj_t* colText(lv_obj_t* col, const lv_font_t* font, uint32_t color, const char* s) {
  lv_obj_t* l = text(col, font, color, s);
  lv_obj_set_width(l, LV_PCT(100));
  lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
  return l;
}

intptr_t arg(lv_event_t* e) { return reinterpret_cast<intptr_t>(lv_event_get_user_data(e)); }

void go(Scr s) {
  gScr = s;
  gDirty = true;
  gForgetArmed = false;
}

lv_obj_t* gToast = nullptr;
uint32_t gToastUntil = 0;
void toast(const std::string& msg, uint32_t color = theme::kBad) {
  if (gToast) lv_obj_delete(gToast);
  gToast = box(lv_layer_top());
  lv_obj_set_size(gToast, W - 16, LV_SIZE_CONTENT);
  lv_obj_align(gToast, LV_ALIGN_BOTTOM_MID, 0, -6);
  lv_obj_set_style_radius(gToast, 10, 0);
  lv_obj_set_style_pad_all(gToast, 8, 0);
  fill(gToast, paint(color));
  fitText(gToast, FONT_S, theme::onColor(paint(color)), msg.c_str(), W - 32, true);
  gToastUntil = millis() + 3500;
}

// Back arrow (to the parent screen) and a title cut to fit.
lv_obj_t* header(lv_obj_t* scr, const char* title) {
  button(scr, 0, 0, 48, 40, LV_SYMBOL_LEFT, theme::kBg, [](lv_event_t*) { go(parentOf(gScr)); });
  lv_obj_t* t = fitText(scr, FONT_M, theme::kText, title, W - 56, false);
  lv_obj_set_pos(t, 50, 10);
  return t;
}

// ---- Connect ----

void buildConnect(lv_obj_t* scr) {
  const hublink::Phase ph = hublink::phase();
  const std::string hub = hublink::hubName();
  const char* title = ph == hublink::Phase::Scanning     ? "Looking for hubs"
                      : ph == hublink::Phase::Pairing    ? "Pairing"
                      : ph == hublink::Phase::Connecting ? hub.c_str()
                                                         : "Pair with a hub";
  lv_obj_t* col = column(scr, 6);
  // Bluetooth (under the title), pulsing while it works on it; amber while
  // the last try failed.
  const bool working = ph != hublink::Phase::NoHub;
  const uint32_t iconCol = ph == hublink::Phase::Connecting && !hublink::problem().empty() ? theme::kWarn
                           : working                                                       ? theme::kAccent
                                                                                           : theme::kMuted;
  lv_obj_t* icon = colText(col, FONT_XXL, iconCol, LV_SYMBOL_BLUETOOTH);
  lv_obj_set_style_text_align(icon, LV_TEXT_ALIGN_CENTER, 0);
  if (working) {
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, icon);
    lv_anim_set_values(&a, LV_OPA_30, LV_OPA_COVER);
    lv_anim_set_duration(&a, 900);
    lv_anim_set_playback_duration(&a, 900);
    lv_anim_set_repeat_count(&a, LV_ANIM_REPEAT_INFINITE);
    lv_anim_set_exec_cb(&a, [](void* o, int32_t v) {
      lv_obj_set_style_opa(static_cast<lv_obj_t*>(o), static_cast<lv_opa_t>(v), 0);
    });
    lv_anim_start(&a);
  }
  lv_obj_t* t = colText(col, FONT_L, theme::kText, title);
  lv_obj_move_to_index(t, 0);  // the title first, the icon under it
  lv_label_set_long_mode(t, LV_LABEL_LONG_DOT);
  lv_obj_set_height(t, lv_font_get_line_height(FONT_L));
  std::string st = hublink::status();
  if (st.empty())
    st = ph == hublink::Phase::NoHub ? "The hub is the knob wired to the ToneX One. Its pairing must be open."
                                     : "Connecting...";
  const std::string why = hublink::problem();
  // The title already names the hub.
  if (ph == hublink::Phase::Connecting && st.rfind("Connecting to ", 0) == 0)
    st = why.empty() ? "Connecting..." : "Still trying, every few seconds...";
  colText(col, FONT_S, theme::kMuted, st.c_str());
  if (ph == hublink::Phase::Connecting && !why.empty()) colText(col, FONT_S, theme::kWarn, why.c_str());

  const bool busy = ph == hublink::Phase::Scanning || ph == hublink::Phase::Pairing;
  if (busy) return;
  const auto found = hublink::found();
  for (size_t i = 0; i < found.size() && i < 4; i++) {
    rowButton(col, found[i].name.empty() ? found[i].addr.c_str() : found[i].name.c_str(), theme::kSurface2,
              [](lv_event_t* e) {
                gKeyHub = static_cast<size_t>(arg(e));
                gCode.clear();
                go(Scr::Keypad);
              },
              static_cast<intptr_t>(i));
  }
  rowButton(col, ph == hublink::Phase::Connecting ? "Pair another hub" : "Find hubs", theme::kAccent,
            [](lv_event_t*) { hublink::scan(); });
}

// ---- Keypad ----

lv_obj_t* gCodeLbl = nullptr;

void showCode() {
  std::string spaced;
  for (int i = 0; i < 6; i++) {
    spaced += i < static_cast<int>(gCode.size()) ? gCode[i] : '_';
    if (i < 5) spaced += ' ';
  }
  lv_label_set_text(gCodeLbl, spaced.c_str());
}

void onKey(lv_event_t* e) {
  const int k = static_cast<int>(arg(e));
  if (k == 10) {  // backspace; on an empty code: cancel
    if (gCode.empty()) {
      go(Scr::Connect);
      return;
    }
    gCode.pop_back();
  } else if (k == 11) {  // OK
    if (gCode.size() != 6) return;
    hublink::pair(gKeyHub, static_cast<uint32_t>(atol(gCode.c_str())));
    gCode.clear();
    go(Scr::Connect);
    return;
  } else if (gCode.size() < 6) {
    gCode += static_cast<char>('0' + k);
  }
  showCode();
}

void buildKeypad(lv_obj_t* scr) {
  const auto found = hublink::found();
  const std::string hub = gKeyHub < found.size() ? found[gKeyHub].name : "the hub";
  lv_obj_t* t = fitText(scr, FONT_S, theme::kMuted, ("Pairing code of " + hub).c_str(), W - 8, false);
  lv_obj_set_pos(t, 4, 2);
  gCodeLbl = text(scr, FONT_XL, theme::kText, "");
  lv_obj_align(gCodeLbl, LV_ALIGN_TOP_MID, 0, 22);
  showCode();
  static const char* const kLabels[12] = {"1", "2", "3", "4", "5", "6", "7", "8", "9",
                                          LV_SYMBOL_BACKSPACE, "0", LV_SYMBOL_OK};
  static const int kKeys[12] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 0, 11};
  const int bw = 76, bh = 42, gap = 4, x0 = (W - 3 * bw - 2 * gap) / 2, y0 = 58;
  for (int i = 0; i < 12; i++) {
    const uint32_t bg = kKeys[i] == 11 ? theme::kAccent : theme::kSurface2;
    button(scr, x0 + (i % 3) * (bw + gap), y0 + (i / 3) * (bh + gap), bw, bh, kLabels[i], bg, onKey, kKeys[i],
           FONT_L);
  }
}

// ---- Main ----

struct MainUi {
  lv_obj_t* dot;
  lv_obj_t* hub;
  lv_obj_t* slot[3];
  lv_obj_t* slotLetter[3];
  lv_obj_t* slotNum[3];
  lv_obj_t* name;
  lv_obj_t* info;
  lv_obj_t* bypass;
  lv_obj_t* bypassIcon;
  lv_obj_t* bypassLbl;
  lv_obj_t* volLbl;
  lv_obj_t* bat;
} gMain;

// The battery as an icon, with its charge, and the colour to show it in.
std::string batteryText(const board::Battery& b, uint32_t& color) {
  color = theme::kMuted;
  if (!b.present) return LV_SYMBOL_USB;  // no battery: on USB power
  const char* sym = b.percent > 85   ? LV_SYMBOL_BATTERY_FULL
                    : b.percent > 60 ? LV_SYMBOL_BATTERY_3
                    : b.percent > 35 ? LV_SYMBOL_BATTERY_2
                    : b.percent > 12 ? LV_SYMBOL_BATTERY_1
                                     : LV_SYMBOL_BATTERY_EMPTY;
  if (b.charging) color = theme::kGood;
  else if (b.percent <= 15) color = theme::kBad;
  char t[32];
  snprintf(t, sizeof t, "%s%s %d%%", b.charging ? LV_SYMBOL_CHARGE " " : "", sym, b.percent);
  return t;
}
uint32_t gSeen = ~0u;  // model version the open screen shows

void onSlot(lv_event_t* e) {
  const int s = static_cast<int>(arg(e));
  const auto& m = model();
  if (!m.haveSlots) return;
  if (m.current == s) go(Scr::Preset);  // second tap: the preset's details
  else remote::activateSlot(s);
}

// One of the three large buttons at the bottom: icon over a caption.
lv_obj_t* bigButton(lv_obj_t* scr, int i, const char* icon, const char* caption, lv_event_cb_t cb,
                    lv_obj_t** iconOut, lv_obj_t** lblOut) {
  constexpr int bw = 74, gap = 4, y = 174, h = 62;
  lv_obj_t* b = button(scr, 4 + i * (bw + gap), y, bw, h, "", theme::kSurface2, cb);
  lv_obj_t* ic = text(b, FONT_L, theme::kText, icon);
  lv_obj_align(ic, LV_ALIGN_TOP_MID, 0, 6);
  lv_obj_t* l = fitText(b, FONT_S, theme::kText, caption, bw - 6, false);
  lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_align(l, LV_ALIGN_BOTTOM_MID, 0, -6);
  if (iconOut) *iconOut = ic;
  if (lblOut) *lblOut = l;
  return b;
}

void buildMain(lv_obj_t* scr) {
  gMain.dot = box(scr);
  lv_obj_set_size(gMain.dot, 10, 10);
  lv_obj_set_style_radius(gMain.dot, 5, 0);
  lv_obj_set_pos(gMain.dot, 8, 10);
  gMain.hub = fitText(scr, FONT_S, theme::kMuted, "", W - 80, false);
  lv_obj_set_pos(gMain.hub, 24, 5);
  button(scr, W - 44, 0, 44, 30, LV_SYMBOL_SETTINGS, theme::kBg, [](lv_event_t*) { go(Scr::Settings); });
  gMain.bat = text(scr, FONT_S, theme::kMuted, "");
  lv_obj_align(gMain.bat, LV_ALIGN_TOP_RIGHT, -44, 6);

  for (int s = 0; s < 3; s++) {
    lv_obj_t* b = button(scr, 4 + s * 79, 32, 74, 84, "", theme::kSurface, onSlot, s);
    lv_obj_set_style_border_width(b, 2, 0);
    gMain.slot[s] = b;
    const char letter[2] = {static_cast<char>('A' + s), 0};
    gMain.slotLetter[s] = text(b, FONT_XL, theme::kText, letter);
    lv_obj_set_pos(gMain.slotLetter[s], 8, 6);
    gMain.slotNum[s] = text(b, FONT_M, theme::kText, "");
    lv_obj_align(gMain.slotNum[s], LV_ALIGN_BOTTOM_RIGHT, -8, -8);
  }
  gMain.name = fitText(scr, FONT_L, theme::kText, "", W - 12, false);
  lv_obj_set_pos(gMain.name, 6, 122);
  gMain.info = fitText(scr, FONT_S, theme::kMuted, "", W - 12, false);
  lv_obj_set_pos(gMain.info, 6, 151);

  gMain.bypass = bigButton(scr, 0, LV_SYMBOL_POWER, "Bypass", [](lv_event_t*) {
    if (model().haveSlots) remote::setBypass(!model().bypass);
  }, &gMain.bypassIcon, &gMain.bypassLbl);
  bigButton(scr, 1, LV_SYMBOL_LIST, "Presets", [](lv_event_t*) {
    gPickSlot = model().current;
    go(Scr::Picker);
  }, nullptr, nullptr);
  bigButton(scr, 2, LV_SYMBOL_VOLUME_MAX, "", [](lv_event_t*) { go(Scr::Volume); }, nullptr, &gMain.volLbl);
}

void refreshMain() {
  const auto& m = model();
  const bool online = hublink::phase() == hublink::Phase::Online;
  fill(gMain.dot, online && m.ready ? theme::kGood : theme::kWarn);
  uint32_t batCol;
  lv_label_set_text(gMain.bat, batteryText(board::battery(), batCol).c_str());
  lv_obj_set_style_text_color(gMain.bat, theme::c(batCol), 0);
  // The hub's name takes what the battery leaves (shortened with dots).
  lv_obj_update_layout(gMain.bat);
  lv_obj_set_width(gMain.hub, std::max(40, static_cast<int>(lv_obj_get_x(gMain.bat)) - 24 - 6));
  // Only the hub's id ("ToneX Knob 1370" -> "1370"): the full name didn't
  // fit beside the battery; Settings shows it whole.
  std::string id = hublink::hubName();
  const size_t sp = id.rfind(' ');
  if (sp != std::string::npos) id.erase(0, sp + 1);
  lv_label_set_text(gMain.hub, (id + (m.sim ? " (sim)" : "")).c_str());
  for (int s = 0; s < 3; s++) {
    const uint32_t col = m.haveSlots ? m.slotColor(s) : theme::kSlotColor[s];
    const bool live = m.haveSlots && m.current == s;
    const uint32_t bg = live ? paint(col) : theme::kSurface;
    fill(gMain.slot[s], bg);
    lv_obj_set_style_bg_color(gMain.slot[s], theme::c(theme::mix(bg, 0xFFFFFF, 48)), LV_STATE_PRESSED);
    lv_obj_set_style_border_color(gMain.slot[s], theme::c(live ? 0xFFFFFF : ink(col, theme::kMarkContrast)), 0);
    const uint32_t fg = live ? theme::onColor(bg) : ink(col);
    lv_obj_set_style_text_color(gMain.slotLetter[s], theme::c(fg), 0);
    lv_obj_set_style_text_color(gMain.slotNum[s], theme::c(live ? fg : theme::kText), 0);
    char n[4];
    snprintf(n, sizeof n, "%02d", m.haveSlots ? m.slots[s] + 1 : 0);
    lv_label_set_text(gMain.slotNum[s], m.haveSlots ? n : "--");
  }
  if (m.haveSlots && m.ready) {
    const std::string& nm = m.livePreset();
    lv_label_set_text(gMain.name, nm.empty() ? "..." : nm.c_str());
    char b[48];
    snprintf(b, sizeof b, "Tap %c again to edit", 'A' + m.current);
    lv_label_set_text(gMain.info, b);
  } else {
    lv_label_set_text(gMain.name, m.haveState ? "Pedal not ready" : "Waiting for the hub...");
    lv_label_set_text(gMain.info, m.usb.empty() ? m.phase.c_str() : m.usb.c_str());
  }
  const uint32_t bb = m.bypass ? paint(theme::kBad) : theme::kSurface2;
  fill(gMain.bypass, bb);
  lv_obj_set_style_bg_color(gMain.bypass, theme::c(theme::mix(bb, 0xFFFFFF, 48)), LV_STATE_PRESSED);
  lv_obj_set_style_text_color(gMain.bypassLbl, theme::c(textOn(bb)), 0);
  lv_obj_set_style_text_color(gMain.bypassIcon, theme::c(textOn(bb)), 0);
  // The same word both ways: the red fill says it is on ("BYPASSED" didn't fit).
  lv_label_set_text(gMain.bypassLbl, "Bypass");
  lv_label_set_text(gMain.volLbl, m.volumeRange.format(m.volume).c_str());
}

// ---- Picker ----

void buildPicker(lv_obj_t* scr) {
  char t[24];
  snprintf(t, sizeof t, "Load into %c", 'A' + gPickSlot);
  header(scr, t);
  lv_obj_t* list = column(scr, kHeaderH, 4);
  const auto& m = model();
  lv_obj_t* current = nullptr;
  for (int p = 0; p < remote::kPresets; p++) {
    const bool here = m.haveSlots && m.slots[gPickSlot] == p;
    lv_obj_t* row = box(list);
    lv_obj_set_size(row, LV_PCT(100), 42);
    lv_obj_set_style_radius(row, 8, 0);
    pressable(row, here ? theme::kSurface2 : theme::kSurface, [](lv_event_t* e) {
      remote::loadPreset(gPickSlot, static_cast<int>(arg(e)));
      go(Scr::Main);
    }, p);
    lv_obj_t* chip = box(row);
    lv_obj_set_size(chip, 8, 26);
    lv_obj_set_style_radius(chip, 4, 0);
    lv_obj_align(chip, LV_ALIGN_LEFT_MID, 8, 0);
    fill(chip, ink(m.colors[p], theme::kMarkContrast));
    char b[64];
    snprintf(b, sizeof b, "%02d  %s", p + 1, m.names[p].empty() ? "..." : m.names[p].c_str());
    lv_obj_t* l = fitText(row, FONT_M, theme::kText, b, W - 50, false);
    lv_obj_align(l, LV_ALIGN_LEFT_MID, 24, 0);
    if (here) current = row;
  }
  if (current) lv_obj_scroll_to_view(current, LV_ANIM_OFF);
}

// ---- Preset: the live preset's signal chain ----

struct BlockRow {
  lv_obj_t* chip;
  lv_obj_t* name;
  lv_obj_t* sum;
  lv_obj_t* onoff;
};
std::vector<BlockRow> gRows;
lv_obj_t* gTitle = nullptr;
bool gBuiltWithParams = false;

bool paramsReady() {
  const auto& m = model();
  return m.haveParams && !m.defs.empty() && !m.blocks.empty() && m.blockStates.size() >= m.blocks.size();
}

void buildPreset(lv_obj_t* scr) {
  gTitle = header(scr, "");
  gRows.clear();
  gBuiltWithParams = paramsReady();
  lv_obj_t* col = column(scr, kHeaderH, 4);
  if (!gBuiltWithParams) {
    colText(col, FONT_M, theme::kMuted, "Reading the preset...");
    remote::askState();
    return;
  }
  const auto& m = model();
  for (size_t b = 0; b < m.blocks.size(); b++) {
    lv_obj_t* row = box(col);
    lv_obj_set_size(row, LV_PCT(100), 54);
    lv_obj_set_style_radius(row, 8, 0);
    pressable(row, theme::kSurface, [](lv_event_t* e) {
      gBlock = static_cast<int>(arg(e));
      go(Scr::Block);
    }, static_cast<intptr_t>(b));
    BlockRow r;
    r.chip = box(row);
    lv_obj_set_size(r.chip, 8, 38);
    lv_obj_set_style_radius(r.chip, 4, 0);
    lv_obj_align(r.chip, LV_ALIGN_LEFT_MID, 8, 0);
    r.name = fitText(row, FONT_M, theme::kText, m.blocks[b].name.c_str(), W - 100, false);
    lv_obj_set_pos(r.name, 24, 5);
    r.sum = fitText(row, FONT_S, theme::kMuted, "", W - 46, false);
    lv_obj_set_pos(r.sum, 24, 30);
    r.onoff = text(row, FONT_S, theme::kMuted, "");
    lv_obj_align(r.onoff, LV_ALIGN_TOP_RIGHT, -8, 7);
    gRows.push_back(r);
  }
}

void refreshPreset() {
  const auto& m = model();
  if (paramsReady() != gBuiltWithParams) {
    gDirty = true;
    return;
  }
  lv_label_set_text(gTitle, m.haveSlots ? m.livePreset().c_str() : "Preset");
  if (!gBuiltWithParams) return;
  for (size_t b = 0; b < gRows.size() && b < m.blockStates.size(); b++) {
    const auto& st = m.blockStates[b];
    const uint32_t col = m.blocks[b].color;
    fill(gRows[b].chip, st.on ? ink(col, theme::kMarkContrast) : theme::kDim);
    lv_label_set_text(gRows[b].sum, st.sum.c_str());
    const bool switchable = m.blocks[b].en >= 0;
    lv_label_set_text(gRows[b].onoff, !switchable ? "" : st.on ? "ON" : "OFF");
    lv_obj_set_style_text_color(gRows[b].onoff, theme::c(st.on ? ink(theme::kGood) : theme::kMuted), 0);
  }
}

// ---- Block: one block's parameters ----

struct ParamRow {
  int id;
  lv_obj_t* value;
};
std::vector<ParamRow> gParamRows;
std::vector<int> gBuiltIds;

void onParamRow(lv_event_t* e) {
  const int id = static_cast<int>(arg(e));
  const auto& m = model();
  if (id < 0 || id >= static_cast<int>(m.defs.size()) || id >= static_cast<int>(m.values.size())) return;
  if (m.defs[id].kind == remote::Kind::Switch) {
    remote::setParam(id, m.values[id] >= 0.5f ? 0 : 1);  // a switch flips in place
  } else {
    gParam = id;
    go(Scr::Param);
  }
}

void buildBlock(lv_obj_t* scr) {
  const auto& m = model();
  gParamRows.clear();
  gBuiltIds.clear();
  const bool ok = paramsReady() && gBlock < static_cast<int>(m.blocks.size());
  header(scr, ok ? m.blocks[gBlock].name.c_str() : "Block");
  lv_obj_t* col = column(scr, kHeaderH, 4);
  if (!ok) {
    colText(col, FONT_M, theme::kMuted, "Reading the preset...");
    return;
  }
  gBuiltIds = m.blockStates[gBlock].p;
  for (int id : gBuiltIds) {
    if (id < 0 || id >= static_cast<int>(m.defs.size())) continue;
    lv_obj_t* row = box(col);
    lv_obj_set_size(row, LV_PCT(100), 46);
    lv_obj_set_style_radius(row, 8, 0);
    pressable(row, theme::kSurface, onParamRow, id);
    lv_obj_t* n = fitText(row, FONT_S, theme::kText, m.defs[id].name.c_str(), 110, false);
    lv_obj_align(n, LV_ALIGN_LEFT_MID, 10, 0);
    lv_obj_t* v = fitText(row, FONT_M, ink(m.blocks[gBlock].color), "", W - 12 - 128, false);
    lv_obj_set_style_text_align(v, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_align(v, LV_ALIGN_RIGHT_MID, -10, 0);
    gParamRows.push_back({id, v});
  }
}

void refreshBlock() {
  const auto& m = model();
  // The list depends on the values (a model change shows other parameters).
  const bool ok = paramsReady() && gBlock < static_cast<int>(m.blocks.size());
  if (!ok || m.blockStates[gBlock].p != gBuiltIds) {
    if (ok || !gBuiltIds.empty()) gDirty = true;
    return;
  }
  for (auto& r : gParamRows)
    if (r.id < static_cast<int>(m.values.size()))
      lv_label_set_text(r.value, m.defs[r.id].format(m.values[r.id]).c_str());
}

// ---- Param and Volume: one value, full screen ----
// The same editor for both: a parameter of the live preset (gEdId >= 0) or
// the master volume (gEdId < 0). Range: big value, slider, -/+ one step.

int gEdId = -1;  // a parameter; -1 master volume, -2 screen brightness, -3/-4 dim/off times
constexpr int kEdVolume = -1, kEdBrightness = -2, kEdDim = -3, kEdOff = -4, kEdButton = -5, kEdSleep = -6;
struct EditorUi {
  lv_obj_t* value;
  lv_obj_t* slider;
  lv_obj_t* toggle;
  lv_obj_t* toggleLbl;
  std::vector<lv_obj_t*> options;
} gEd;
float gSliderPending = NAN;  // a value dragged to, not sent yet
uint32_t gSliderSent = 0;

const remote::Def* edDef() {
  const auto& m = model();
  if (gEdId == kEdBrightness) return &kBrightness;
  if (gEdId == kEdDim) return &kDimAfter;
  if (gEdId == kEdOff) return &kOffAfter;
  if (gEdId == kEdButton) return &kButtonDef[gButtonPick];
  if (gEdId == kEdSleep) return &kSleepAfter;
  if (gEdId < 0) return &m.volumeRange;
  return gEdId < static_cast<int>(m.defs.size()) ? &m.defs[gEdId] : nullptr;
}

float edValue() {
  const auto& m = model();
  if (gEdId == kEdBrightness) return gBrightness;
  if (gEdId == kEdDim) return gDimAfter;
  if (gEdId == kEdOff) return gOffAfter;
  if (gEdId == kEdButton) return gButton[gButtonPick];
  if (gEdId == kEdSleep) return gSleepAfter;
  if (gEdId < 0) return m.volume;
  return gEdId < static_cast<int>(m.values.size()) ? m.values[gEdId] : 0;
}

void edSet(float v) {
  if (gEdId == kEdBrightness) setBrightness(v);
  else if (gEdId == kEdDim) setSaver(gDimAfter, kDimAfter, "dim", v);
  else if (gEdId == kEdOff) setSaver(gOffAfter, kOffAfter, "off", v);
  else if (gEdId == kEdButton) setButton(gButtonPick, v);
  else if (gEdId == kEdSleep) setSaver(gSleepAfter, kSleepAfter, "sleep", v);
  else if (gEdId == kEdVolume) remote::setVolume(v);
  else remote::setParam(gEdId, v);
}

void edStep(lv_event_t* e) {
  const remote::Def* d = edDef();
  if (d) edSet(edValue() + static_cast<int>(arg(e)) * d->step);
}

void onSlider(lv_event_t* e) {
  const remote::Def* d = edDef();
  if (!d) return;
  const float v = d->snap(d->min + lv_slider_get_value(gEd.slider) * d->step);
  const lv_event_code_t code = lv_event_get_code(e);
  if (code == LV_EVENT_VALUE_CHANGED) {
    gSliderPending = v;
    lv_label_set_text(gEd.value, d->format(v).c_str());
    // While dragging, a few updates a second: each is a Bluetooth write.
    if (millis() - gSliderSent > 120) {
      gSliderSent = millis();
      edSet(v);
      gSliderPending = NAN;
    }
  } else if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
    edSet(v);
    gSliderPending = NAN;
  }
}

void buildEditor(lv_obj_t* scr) {
  gEd = EditorUi();
  const remote::Def* d = edDef();
  const bool volume = gEdId == kEdVolume, bright = gEdId == kEdBrightness, local = gEdId < 0;
  std::string title = volume ? "Master volume" : d ? d->name : "Parameter";
  const auto& m = model();
  if (!local && gBlock < static_cast<int>(m.blocks.size())) title = m.blocks[gBlock].name + ": " + title;
  header(scr, title.c_str());
  if (!d || (!local && !paramsReady())) {
    lv_obj_t* l = text(scr, FONT_M, theme::kMuted, "Reading the preset...");
    lv_obj_align(l, LV_ALIGN_CENTER, 0, 0);
    return;
  }
  if (d->kind == remote::Kind::Select) {
    lv_obj_t* col = column(scr, kHeaderH, 4);
    for (size_t i = 0; i < d->options.size(); i++) {
      lv_obj_t* row = box(col);
      lv_obj_set_size(row, LV_PCT(100), 42);
      lv_obj_set_style_radius(row, 8, 0);
      pressable(row, theme::kSurface, [](lv_event_t* e) {
        const remote::Def* dd = edDef();
        if (dd) edSet(dd->min + static_cast<float>(arg(e)));
      }, static_cast<intptr_t>(i));
      lv_obj_t* l = fitText(row, FONT_M, theme::kText, d->options[i].c_str(), W - 40, false);
      lv_obj_align(l, LV_ALIGN_LEFT_MID, 12, 0);
      gEd.options.push_back(row);
    }
    const long cur = std::lround(edValue() - d->min);
    if (cur >= 0 && cur < static_cast<long>(gEd.options.size()))
      lv_obj_scroll_to_view(gEd.options[cur], LV_ANIM_OFF);
    return;
  }
  if (d->kind == remote::Kind::Switch) {
    gEd.toggle = button(scr, 20, 80, W - 40, 90, "", theme::kSurface2, [](lv_event_t*) {
      edSet(edValue() >= 0.5f ? 0 : 1);
    });
    gEd.toggleLbl = text(gEd.toggle, FONT_XL, theme::kText, "");
    lv_obj_center(gEd.toggleLbl);
    return;
  }
  // Range: value (with an icon for volume and brightness), slider, -/+ one step.
  if (local) {
    lv_obj_t* icon = text(scr, FONT_XXL, theme::kAccent, volume ? LV_SYMBOL_VOLUME_MAX : LV_SYMBOL_EYE_OPEN);
    lv_obj_set_pos(icon, 22, 52);
    gEd.value = fitText(scr, FONT_XXL, theme::kText, "", W - 110, false);
    lv_obj_set_style_text_align(gEd.value, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(gEd.value, 96, 52);
  } else {
    gEd.value = fitText(scr, FONT_XL, theme::kText, "", W - 16, false);
    lv_obj_set_style_text_align(gEd.value, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(gEd.value, 8, 64);
  }
  gEd.slider = lv_slider_create(scr);
  lv_obj_set_size(gEd.slider, W - 56, 14);
  lv_obj_set_pos(gEd.slider, 28, 128);
  lv_obj_set_ext_click_area(gEd.slider, 18);
  lv_slider_set_range(gEd.slider, 0, d->steps());
  lv_obj_set_style_bg_color(gEd.slider, theme::c(theme::kSurface2), LV_PART_MAIN);
  lv_obj_set_style_bg_opa(gEd.slider, LV_OPA_COVER, LV_PART_MAIN);
  lv_obj_set_style_bg_color(gEd.slider, theme::c(theme::kAccent), LV_PART_INDICATOR);
  lv_obj_set_style_bg_color(gEd.slider, theme::c(0xFFFFFF), LV_PART_KNOB);
  lv_obj_set_style_pad_all(gEd.slider, 6, LV_PART_KNOB);
  lv_obj_add_event_cb(gEd.slider, onSlider, LV_EVENT_ALL, nullptr);
  button(scr, 6, 166, (W - 18) / 2, 66, LV_SYMBOL_MINUS, theme::kSurface2, edStep, -1, FONT_XL);
  button(scr, 12 + (W - 18) / 2, 166, (W - 18) / 2, 66, LV_SYMBOL_PLUS, theme::kSurface2, edStep, 1, FONT_XL);
}

void refreshEditor() {
  const remote::Def* d = edDef();
  if (!d) return;
  const float v = edValue();
  if (gEd.value && gEd.slider) {
    const bool dragging = lv_obj_has_state(gEd.slider, LV_STATE_PRESSED) || !std::isnan(gSliderPending);
    if (!dragging) {
      lv_label_set_text(gEd.value, d->format(v).c_str());
      lv_slider_set_value(gEd.slider, static_cast<int32_t>(std::lround((v - d->min) / d->step)), LV_ANIM_OFF);
    }
  }
  if (gEd.toggle) {
    const bool on = v >= 0.5f;
    const uint32_t bg = on ? paint(theme::kGood) : theme::kSurface2;
    fill(gEd.toggle, bg);
    lv_obj_set_style_text_color(gEd.toggleLbl, theme::c(textOn(bg)), 0);
    lv_label_set_text(gEd.toggleLbl, d->format(v).c_str());
  }
  for (size_t i = 0; i < gEd.options.size(); i++) {
    const bool here = std::lround(v - d->min) == static_cast<long>(i);
    fill(gEd.options[i], here ? paint(theme::kAccent) : theme::kSurface);
    lv_obj_t* l = lv_obj_get_child(gEd.options[i], 0);
    lv_obj_set_style_text_color(l, theme::c(here ? textOn(paint(theme::kAccent)) : theme::kText), 0);
  }
}

// ---- Buttons: what BOOT and PLUS do ----

void buildButtons(lv_obj_t* scr) {
  header(scr, "Buttons");
  lv_obj_t* col = column(scr, kHeaderH);
  for (int i = 0; i < kButtonSlots; i++) {
    const std::string t = std::string(kButtonNames[i]) + "\n" + kActionNames[static_cast<int>(gButton[i])];
    rowButton(col, t.c_str(), theme::kSurface2, [](lv_event_t* e) {
      gButtonPick = static_cast<int>(arg(e));
      go(Scr::ButtonPick);
    }, i);
  }
  colText(col, FONT_S, theme::kMuted, "PWR: back one screen; hold to power off. A press on a dimmed or dark screen only wakes it.");
}

// ---- Settings ----

struct SettingsUi {
  lv_obj_t* brightLbl;
  lv_obj_t* dimLbl;
  lv_obj_t* offLbl;
  lv_obj_t* sleepLbl;
  lv_obj_t* bat;
  lv_obj_t* pairStatus;
  lv_obj_t* pairBtn;
  lv_obj_t* pairBtnLbl;
  lv_obj_t* forgetLbl;
} gSet;
uint32_t gSetSecond = 0;

void buildSettings(lv_obj_t* scr) {
  header(scr, "Settings");
  const auto& m = model();
  lv_obj_t* col = column(scr, kHeaderH);
  rowButton(col, "", theme::kSurface2, [](lv_event_t*) { go(Scr::Brightness); }, 0, &gSet.brightLbl);
  rowButton(col, "", theme::kSurface2, [](lv_event_t*) { go(Scr::DimAfter); }, 0, &gSet.dimLbl);
  rowButton(col, "", theme::kSurface2, [](lv_event_t*) { go(Scr::OffAfter); }, 0, &gSet.offLbl);
  rowButton(col, "", theme::kSurface2, [](lv_event_t*) { go(Scr::SleepAfter); }, 0, &gSet.sleepLbl);
  rowButton(col, LV_SYMBOL_KEYBOARD "  Buttons", theme::kSurface2, [](lv_event_t*) { go(Scr::Buttons); });
  gSet.bat = colText(col, FONT_S, theme::kText, "");
  const std::string about = "Hub: " + hublink::hubName() + "\nHub firmware " + (m.fw.empty() ? "?" : m.fw) +
                            ", remote " + FW_VERSION;
  colText(col, FONT_S, theme::kMuted, about.c_str());
  gSet.pairStatus = colText(col, FONT_S, theme::kText, "");
  gSet.pairBtn = rowButton(col, "", theme::kAccent, [](lv_event_t*) {
    const auto& mm = model();
    const bool open = mm.pairMode == "auto" || mm.pairMode == "request";
    open ? remote::pairStop() : remote::pairOpen();
  }, 0, &gSet.pairBtnLbl);
  rowButton(col, "Pair another hub", theme::kSurface2, [](lv_event_t*) {
    hublink::scan();
    go(Scr::Connect);
  });
  rowButton(col, "Forget this hub", paint(theme::kBad), [](lv_event_t*) {
    if (!gForgetArmed) {
      gForgetArmed = true;
      lv_label_set_text(gSet.forgetLbl, "Tap again to forget");
      return;
    }
    hublink::forgetHub();
    go(Scr::Connect);
  }, 0, &gSet.forgetLbl);
}

void refreshSettings() {
  const auto& m = model();
  {
    const board::Battery bat = board::battery();
    char t[64];
    if (!bat.present) snprintf(t, sizeof t, "No battery: on USB power");
    else
      snprintf(t, sizeof t, "Battery %d %%, %.2f V%s", bat.percent, bat.mv / 1000.0,
               bat.charging ? ", charging" : "");
    lv_label_set_text(gSet.bat, t);
  }
  const bool open = m.pairMode == "auto" || m.pairMode == "request";
  char b[160];
  if (!m.pairKnown) {
    snprintf(b, sizeof b, "The hub's firmware doesn't report pairing.");
  } else if (!m.pairFixed) {
    snprintf(b, sizeof b, "This hub shows a code on its screen: devices pair with it any time. %d of %d paired.",
             static_cast<int>(m.bonds.size()), m.pairMax);
  } else if (open) {
    const int left = std::max(0, m.pairLeft - static_cast<int>((millis() - m.pairAt) / 1000));
    if (m.pairLeft)
      snprintf(b, sizeof b, "Pairing open, %d:%02d left: enter the hub's code on the new device.", left / 60,
               left % 60);
    else
      snprintf(b, sizeof b, "Pairing open until a device pairs: enter the hub's code on it.");
  } else {
    snprintf(b, sizeof b, "Pairing closed. %d of %d places used%s%s.", static_cast<int>(m.bonds.size()), m.pairMax,
             m.pairLast.empty() ? "" : ", last: ", m.pairLast.c_str());
  }
  lv_label_set_text(gSet.pairStatus, b);
  lv_label_set_text(gSet.brightLbl, (std::string(LV_SYMBOL_EYE_OPEN "  Brightness ") + kBrightness.format(gBrightness)).c_str());
  lv_label_set_text(gSet.dimLbl, (std::string(LV_SYMBOL_EYE_CLOSE "  Dim after ") + kDimAfter.format(gDimAfter)).c_str());
  lv_label_set_text(gSet.offLbl, (std::string(LV_SYMBOL_POWER "  Off after ") + kOffAfter.format(gOffAfter)).c_str());
  lv_label_set_text(gSet.sleepLbl, (std::string(LV_SYMBOL_BATTERY_EMPTY "  Sleep after ") + kSleepAfter.format(gSleepAfter)).c_str());
  if (m.pairKnown && m.pairFixed) lv_obj_remove_flag(gSet.pairBtn, LV_OBJ_FLAG_HIDDEN);
  else lv_obj_add_flag(gSet.pairBtn, LV_OBJ_FLAG_HIDDEN);
  lv_label_set_text(gSet.pairBtnLbl, open ? "Stop pairing" : "Pair a new device");
}

// ---- the loop ----

uint32_t gLinkSeen = ~0u;
hublink::Phase gLastPhase = hublink::Phase::NoHub;
uint32_t gErrSeen = 0;

void build() {
  lv_obj_t* scr = lv_screen_active();
  lv_obj_clean(scr);
  fill(scr, theme::kBg);
  lv_obj_remove_flag(scr, LV_OBJ_FLAG_SCROLLABLE);
  gSeen = ~0u;
  gSliderPending = NAN;
  switch (gScr) {
    case Scr::Connect: buildConnect(scr); break;
    case Scr::Keypad: buildKeypad(scr); break;
    case Scr::Main: buildMain(scr); break;
    case Scr::Picker: buildPicker(scr); break;
    case Scr::Preset: buildPreset(scr); break;
    case Scr::Block: buildBlock(scr); break;
    case Scr::Param: gEdId = gParam; buildEditor(scr); break;
    case Scr::Volume: gEdId = kEdVolume; buildEditor(scr); break;
    case Scr::Brightness: gEdId = kEdBrightness; buildEditor(scr); break;
    case Scr::DimAfter: gEdId = kEdDim; buildEditor(scr); break;
    case Scr::OffAfter: gEdId = kEdOff; buildEditor(scr); break;
    case Scr::SleepAfter: gEdId = kEdSleep; buildEditor(scr); break;
    case Scr::Buttons: buildButtons(scr); break;
    case Scr::ButtonPick: gEdId = kEdButton; buildEditor(scr); break;
    case Scr::Settings: buildSettings(scr); break;
  }
  gDirty = false;
}

void refresh() {
  const auto& m = model();
  const uint32_t second = millis() / 1000;
  const bool tick = gScr == Scr::Settings && second != gSetSecond;  // the pairing countdown
  static uint32_t brightSeen = ~0u;
  // The battery redraws when what it shows changes (not every millivolt).
  const board::Battery bat = board::battery();
  const uint32_t batKey = (bat.present << 9) | (bat.charging << 8) | bat.percent;
  static uint32_t batSeen = ~0u;
  const bool batChanged = batKey != batSeen && (gScr == Scr::Main || gScr == Scr::Settings);
  if (m.version == gSeen && !tick && gBrightnessSeq == brightSeen && !batChanged) return;
  batSeen = batKey;
  gSeen = m.version;
  brightSeen = gBrightnessSeq;
  gSetSecond = second;
  switch (gScr) {
    case Scr::Main: refreshMain(); break;
    case Scr::Preset: refreshPreset(); break;
    case Scr::Block: refreshBlock(); break;
    case Scr::Param:
    case Scr::Volume:
    case Scr::Brightness:
    case Scr::DimAfter:
    case Scr::OffAfter:
    case Scr::SleepAfter:
    case Scr::ButtonPick: refreshEditor(); break;
    case Scr::Settings: refreshSettings(); break;
    default: break;
  }
}

}  // namespace

void debugStep(int dir) {
  if (gScr != Scr::Param && gScr != Scr::Volume && gScr != Scr::Brightness && gScr != Scr::DimAfter &&
      gScr != Scr::OffAfter && gScr != Scr::ButtonPick && gScr != Scr::SleepAfter)
    return;
  const remote::Def* d = edDef();
  if (d) edSet(edValue() + dir * d->step);
}

void debugValue() {
  const remote::Def* d = edDef();
  if ((gScr == Scr::Param || gScr == Scr::Volume || gScr == Scr::Brightness || gScr == Scr::DimAfter ||
       gScr == Scr::OffAfter || gScr == Scr::ButtonPick || gScr == Scr::SleepAfter) && d)
    logf("UI", "%s = %s", gScr == Scr::Volume ? "volume" : d->name.c_str(), d->format(edValue()).c_str());
}

void debugSleep() {
  hublink::stop();
  board::deepSleep(10);
}

void debugAction(int i) {
  if (i >= 0 && i < kButtonSlots && hublink::phase() == hublink::Phase::Online) runAction(static_cast<int>(gButton[i]));
}

void debugGo(int screen) {
  if (hublink::phase() != hublink::Phase::Online) return;
  const auto& m = model();
  switch (screen) {
    case 1: go(Scr::Main); break;
    case 2: go(Scr::Preset); break;
    case 3: gBlock = 3; go(Scr::Block); break;  // the amp
    case 4:
      gBlock = 3;
      gParam = gBlock < static_cast<int>(m.blockStates.size()) && m.blockStates[gBlock].p.size() > 1
                   ? m.blockStates[gBlock].p[1]
                   : 0;
      go(Scr::Param);
      break;
    case 5: go(Scr::Volume); break;
    case 6: go(Scr::Settings); break;
    case 7: gPickSlot = m.current; go(Scr::Picker); break;
    case 9: go(Scr::Brightness); break;
    case 10: go(Scr::DimAfter); break;
    case 11: go(Scr::OffAfter); break;
    case 12: go(Scr::Buttons); break;
    case 13: gButtonPick = 3; go(Scr::ButtonPick); break;  // PLUS hold
    case 14: go(Scr::SleepAfter); break;
    case 8:  // a select: the amp model, or the first select there is
      gParam = -1;
      for (size_t i = 0; i < m.defs.size() && gParam < 0; i++)
        if (m.defs[i].kind == remote::Kind::Select && m.defs[i].options.size() > 4) gParam = static_cast<int>(i);
      if (gParam < 0) gParam = 0;
      gBlock = 3;
      go(Scr::Param);
      break;
    default: break;
  }
}

void init() {
  go(hublink::phase() == hublink::Phase::Online ? Scr::Main : Scr::Connect);
  build();
  loadBrightness();
  loadSaver();
  loadButtons();
  board::setBrightness(static_cast<uint8_t>(gBrightness));
}

void loop() {
  std::string msg;
  while (hublink::receive(msg)) remote::apply(msg);

  const hublink::Phase ph = hublink::phase();
  if (ph != gLastPhase) {
    if (gLastPhase == hublink::Phase::Online) remote::reset();
    gLastPhase = ph;
  }
  const bool online = ph == hublink::Phase::Online;
  // Off line, only the connect screens; on line, never them.
  if (!online && gScr != Scr::Connect && gScr != Scr::Keypad) go(Scr::Connect);
  if (online && (gScr == Scr::Connect || gScr == Scr::Keypad)) go(Scr::Main);
  if (gScr == Scr::Connect && hublink::version() != gLinkSeen) gDirty = true;
  gLinkSeen = hublink::version();

  const auto& m = model();
  if (m.errorSeq != gErrSeen) {
    gErrSeen = m.errorSeq;
    toast(m.error);
  }
  if (gToast && static_cast<int32_t>(millis() - gToastUntil) >= 0) {
    lv_obj_delete(gToast);
    gToast = nullptr;
  }

  switch (board::pollButtons()) {
    case board::Button::BootShort: if (online) runAction(static_cast<int>(gButton[0])); break;
    case board::Button::BootLong: if (online) runAction(static_cast<int>(gButton[1])); break;
    case board::Button::PlusShort: if (online) runAction(static_cast<int>(gButton[2])); break;
    case board::Button::PlusLong: if (online) runAction(static_cast<int>(gButton[3])); break;
    case board::Button::PwrShort:
      if (online && gScr != Scr::Main) go(parentOf(gScr));
      break;
    case board::Button::PwrLong:
      logf("UI", "power off");
      board::powerOff();
      break;
    default: break;
  }

  screenSaver();
  if (gDirty) build();
  refresh();
  if (gDirty) build();  // a refresh found the screen out of date
  board::tick();
}

}  // namespace ui
