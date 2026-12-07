// The remote's screens (240x240, touch):
//   Connect   pick a hub to pair with, or wait for the paired one
//   Keypad    the hub's 6-digit pairing code
//   Main      slots A/B/C, the live preset, master volume, bypass
//   Picker    load one of the 20 presets into a slot
//   Settings  the hub's pairing window, another hub, forget the hub
// Buttons: PLUS next slot, BOOT bypass, PWR back to Main (hold: power off).
#include "remote/ui.h"

#include <Arduino.h>
#include <lvgl.h>

#include <string>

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

enum class Scr : uint8_t { Connect, Keypad, Main, Picker, Settings };
Scr gScr = Scr::Connect;
bool gDirty = true;      // rebuild the screen
int gPickSlot = 0;       // Picker: the slot to load into
size_t gKeyHub = 0;      // Keypad: found()[i]
std::string gCode;       // Keypad: digits so far
bool gForgetArmed = false;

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

void fill(lv_obj_t* o, uint32_t color) {
  lv_obj_set_style_bg_color(o, theme::c(color), 0);
  lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
}

// A tappable rounded button; `cb` gets `arg` back as the event's user data.
lv_obj_t* button(lv_obj_t* parent, int x, int y, int w, int h, const char* label, uint32_t bg, lv_event_cb_t cb,
                 intptr_t arg = 0, const lv_font_t* font = FONT_M) {
  lv_obj_t* b = box(parent);
  lv_obj_set_pos(b, x, y);
  lv_obj_set_size(b, w, h);
  lv_obj_set_style_radius(b, 10, 0);
  fill(b, bg);
  lv_obj_set_style_bg_color(b, theme::c(theme::mix(bg, 0xFFFFFF, 48)), LV_STATE_PRESSED);
  lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, reinterpret_cast<void*>(arg));
  if (label && *label) {
    lv_obj_t* l = text(b, font, theme::onColor(bg) == 0 ? 0x000000 : theme::kText, label);
    lv_obj_center(l);
  }
  return b;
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
  lv_obj_t* l = text(gToast, FONT_S, theme::onColor(paint(color)), msg.c_str());
  lv_obj_set_width(l, W - 32);
  lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
  gToastUntil = millis() + 3500;
}

lv_obj_t* header(lv_obj_t* scr, const char* title) {
  button(scr, 0, 0, 52, 40, LV_SYMBOL_LEFT, theme::kBg, [](lv_event_t*) { go(Scr::Main); });
  lv_obj_t* t = text(scr, FONT_M, theme::kText, title);
  lv_obj_set_width(t, W - 60);
  lv_label_set_long_mode(t, LV_LABEL_LONG_DOT);
  lv_obj_set_pos(t, 54, 10);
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
  lv_obj_t* t = text(scr, FONT_L, theme::kText, title);
  lv_obj_set_width(t, W - 16);
  lv_label_set_long_mode(t, LV_LABEL_LONG_DOT);
  lv_obj_set_pos(t, 8, 8);
  std::string st = hublink::status();
  if (st.empty())
    st = ph == hublink::Phase::NoHub ? "The hub is the knob wired to the ToneX One. Its pairing must be open."
                                  : "Connecting...";
  lv_obj_t* s = text(scr, FONT_S, theme::kMuted, st.c_str());
  lv_obj_set_width(s, W - 16);
  lv_label_set_long_mode(s, LV_LABEL_LONG_WRAP);
  lv_obj_set_pos(s, 8, 42);

  const bool busy = ph == hublink::Phase::Scanning || ph == hublink::Phase::Pairing;
  if (!busy) {
    const auto found = hublink::found();
    int y = 104;
    for (size_t i = 0; i < found.size() && i < 2; i++) {
      char b[48];
      snprintf(b, sizeof b, "%s", found[i].name.empty() ? found[i].addr.c_str() : found[i].name.c_str());
      button(scr, 8, y, W - 16, 42, b, theme::kSurface2, [](lv_event_t* e) {
        gKeyHub = static_cast<size_t>(arg(e));
        gCode.clear();
        go(Scr::Keypad);
      }, static_cast<intptr_t>(i));
      y += 48;
    }
    button(scr, 8, H - 46, W - 16, 40, ph == hublink::Phase::Connecting ? "Pair another hub" : "Find hubs",
           theme::kAccent, [](lv_event_t*) { hublink::scan(); });
  }
}

// ---- Keypad ----

lv_obj_t* gCodeLbl = nullptr;

void showCode() {
  char b[16];
  for (int i = 0; i < 6; i++) b[i] = i < static_cast<int>(gCode.size()) ? gCode[i] : '_';
  b[6] = 0;
  std::string spaced;
  for (int i = 0; i < 6; i++) {
    spaced += b[i];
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
  std::string hub = gKeyHub < found.size() ? found[gKeyHub].name : "the hub";
  lv_obj_t* t = text(scr, FONT_S, theme::kMuted, ("Pairing code of " + hub).c_str());
  lv_obj_set_width(t, W - 8);
  lv_label_set_long_mode(t, LV_LABEL_LONG_DOT);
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
  lv_obj_t* vol;
  lv_obj_t* bypass;
  lv_obj_t* bypassLbl;
} gMain;
uint32_t gMainSeen = ~0u;

void onSlot(lv_event_t* e) {
  const int s = static_cast<int>(arg(e));
  const auto& m = model();
  if (!m.haveSlots) return;
  if (m.current == s) {
    gPickSlot = s;
    go(Scr::Picker);
  } else {
    remote::activateSlot(s);
  }
}

void buildMain(lv_obj_t* scr) {
  gMainSeen = ~0u;
  gMain.dot = box(scr);
  lv_obj_set_size(gMain.dot, 10, 10);
  lv_obj_set_style_radius(gMain.dot, 5, 0);
  lv_obj_set_pos(gMain.dot, 8, 10);
  gMain.hub = text(scr, FONT_S, theme::kMuted, "");
  lv_obj_set_width(gMain.hub, W - 80);
  lv_label_set_long_mode(gMain.hub, LV_LABEL_LONG_DOT);
  lv_obj_set_pos(gMain.hub, 24, 5);
  button(scr, W - 52, 0, 52, 30, LV_SYMBOL_SETTINGS, theme::kBg, [](lv_event_t*) { go(Scr::Settings); });

  for (int s = 0; s < 3; s++) {
    lv_obj_t* b = button(scr, 4 + s * 79, 32, 74, 70, "", theme::kSurface, onSlot, s);
    lv_obj_set_style_border_width(b, 2, 0);
    gMain.slot[s] = b;
    const char letter[2] = {static_cast<char>('A' + s), 0};
    gMain.slotLetter[s] = text(b, FONT_XL, theme::kText, letter);
    lv_obj_set_pos(gMain.slotLetter[s], 8, 4);
    gMain.slotNum[s] = text(b, FONT_M, theme::kText, "");
    lv_obj_align(gMain.slotNum[s], LV_ALIGN_BOTTOM_RIGHT, -8, -6);
  }
  gMain.name = text(scr, FONT_L, theme::kText, "");
  lv_obj_set_width(gMain.name, W - 12);
  lv_label_set_long_mode(gMain.name, LV_LABEL_LONG_DOT);
  lv_obj_set_pos(gMain.name, 6, 106);
  gMain.info = text(scr, FONT_S, theme::kMuted, "");
  lv_obj_set_width(gMain.info, W - 12);
  lv_label_set_long_mode(gMain.info, LV_LABEL_LONG_DOT);
  lv_obj_set_pos(gMain.info, 6, 134);

  button(scr, 4, 156, 58, 40, LV_SYMBOL_MINUS, theme::kSurface2, [](lv_event_t*) {
    remote::setVolume(model().volume - model().volumeRange.step * 5);
  }, 0, FONT_L);
  button(scr, W - 62, 156, 58, 40, LV_SYMBOL_PLUS, theme::kSurface2, [](lv_event_t*) {
    remote::setVolume(model().volume + model().volumeRange.step * 5);
  }, 0, FONT_L);
  gMain.vol = text(scr, FONT_M, theme::kText, "");
  lv_obj_align(gMain.vol, LV_ALIGN_TOP_MID, 0, 166);

  gMain.bypass = button(scr, 4, 200, 114, 38, "", theme::kSurface2, [](lv_event_t*) {
    remote::setBypass(!model().bypass);
  });
  gMain.bypassLbl = text(gMain.bypass, FONT_M, theme::kText, "");
  lv_obj_center(gMain.bypassLbl);
  button(scr, 122, 200, 114, 38, "Presets", theme::kSurface2, [](lv_event_t*) {
    gPickSlot = model().current;
    go(Scr::Picker);
  });
}

void refreshMain() {
  const auto& m = model();
  if (m.version == gMainSeen) return;
  gMainSeen = m.version;
  const bool online = hublink::phase() == hublink::Phase::Online;
  fill(gMain.dot, online && m.ready ? theme::kGood : theme::kWarn);
  lv_label_set_text(gMain.hub, (hublink::hubName() + (m.sim ? " (simulator)" : "")).c_str());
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
    snprintf(b, sizeof b, "Slot %c  -  preset %02d", 'A' + m.current, m.slots[m.current] + 1);
    lv_label_set_text(gMain.info, b);
  } else {
    lv_label_set_text(gMain.name, m.haveState ? "Pedal not ready" : "Waiting for the hub...");
    lv_label_set_text(gMain.info, m.usb.empty() ? m.phase.c_str() : m.usb.c_str());
  }
  char v[24];
  snprintf(v, sizeof v, "Volume %.*f", m.volumeRange.decimals, m.volume);
  lv_label_set_text(gMain.vol, v);
  const uint32_t bb = m.bypass ? paint(theme::kBad) : theme::kSurface2;
  fill(gMain.bypass, bb);
  lv_obj_set_style_text_color(gMain.bypassLbl, theme::c(theme::onColor(bb)), 0);
  lv_label_set_text(gMain.bypassLbl, m.bypass ? "BYPASS" : "Active");
}

// ---- Picker ----

void buildPicker(lv_obj_t* scr) {
  char t[24];
  snprintf(t, sizeof t, "Load into %c", 'A' + gPickSlot);
  header(scr, t);
  lv_obj_t* list = lv_obj_create(scr);
  lv_obj_remove_style_all(list);
  lv_obj_set_pos(list, 0, 42);
  lv_obj_set_size(list, W, H - 42);
  lv_obj_set_flex_flow(list, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_style_pad_row(list, 4, 0);
  lv_obj_set_style_pad_hor(list, 4, 0);
  lv_obj_set_style_pad_bottom(list, 8, 0);
  lv_obj_set_scroll_dir(list, LV_DIR_VER);
  const auto& m = model();
  lv_obj_t* current = nullptr;
  for (int p = 0; p < remote::kPresets; p++) {
    const bool here = m.haveSlots && m.slots[gPickSlot] == p;
    lv_obj_t* row = box(list);
    lv_obj_set_size(row, W - 8, 42);
    lv_obj_set_style_radius(row, 8, 0);
    fill(row, here ? theme::kSurface2 : theme::kSurface);
    lv_obj_set_style_bg_color(row, theme::c(theme::kBorder), LV_STATE_PRESSED);
    lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(row, [](lv_event_t* e) {
      remote::loadPreset(gPickSlot, static_cast<int>(arg(e)));
      go(Scr::Main);
    }, LV_EVENT_CLICKED, reinterpret_cast<void*>(static_cast<intptr_t>(p)));
    lv_obj_t* chip = box(row);
    lv_obj_set_size(chip, 8, 26);
    lv_obj_set_style_radius(chip, 4, 0);
    lv_obj_align(chip, LV_ALIGN_LEFT_MID, 8, 0);
    fill(chip, ink(m.colors[p], theme::kMarkContrast));
    char b[64];
    snprintf(b, sizeof b, "%02d  %s", p + 1, m.names[p].empty() ? "..." : m.names[p].c_str());
    lv_obj_t* l = text(row, FONT_M, theme::kText, b);
    lv_obj_set_width(l, W - 44);
    lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
    lv_obj_align(l, LV_ALIGN_LEFT_MID, 24, 0);
    if (here) current = row;
  }
  if (current) lv_obj_scroll_to_view(current, LV_ANIM_OFF);
}

// ---- Settings ----

struct SettingsUi {
  lv_obj_t* pairStatus;
  lv_obj_t* pairBtn;
  lv_obj_t* pairBtnLbl;
  lv_obj_t* forgetLbl;
} gSet;
uint32_t gSetSeen = ~0u;
uint32_t gSetSecond = 0;

void buildSettings(lv_obj_t* scr) {
  gSetSeen = ~0u;
  header(scr, "Settings");
  const auto& m = model();
  std::string about = "Hub: " + hublink::hubName() + "\nHub firmware " + (m.fw.empty() ? "?" : m.fw) + ", remote " +
                      FW_VERSION;
  lv_obj_t* a = text(scr, FONT_S, theme::kMuted, about.c_str());
  lv_obj_set_width(a, W - 12);
  lv_label_set_long_mode(a, LV_LABEL_LONG_DOT);
  lv_obj_set_pos(a, 6, 44);
  gSet.pairStatus = text(scr, FONT_S, theme::kText, "");
  lv_obj_set_width(gSet.pairStatus, W - 12);
  lv_label_set_long_mode(gSet.pairStatus, LV_LABEL_LONG_WRAP);
  lv_obj_set_pos(gSet.pairStatus, 6, 88);
  gSet.pairBtn = button(scr, 6, 140, W - 12, 42, "", theme::kAccent, [](lv_event_t*) {
    const auto& m = model();
    const bool open = m.pairMode == "auto" || m.pairMode == "request";
    open ? remote::pairStop() : remote::pairOpen();
  });
  gSet.pairBtnLbl = text(gSet.pairBtn, FONT_M, 0x000000, "");
  lv_obj_center(gSet.pairBtnLbl);
  button(scr, 6, 190, (W - 18) / 2, 44, "New hub", theme::kSurface2, [](lv_event_t*) {
    hublink::scan();
    go(Scr::Connect);
  });
  lv_obj_t* f = button(scr, 12 + (W - 18) / 2, 190, (W - 18) / 2, 44, "", paint(theme::kBad), [](lv_event_t*) {
    if (!gForgetArmed) {
      gForgetArmed = true;
      lv_label_set_text(gSet.forgetLbl, "Sure?");
      return;
    }
    hublink::forgetHub();
    go(Scr::Connect);
  });
  gSet.forgetLbl = text(f, FONT_M, theme::onColor(paint(theme::kBad)), "Forget hub");
  lv_obj_center(gSet.forgetLbl);
}

void refreshSettings() {
  const auto& m = model();
  const uint32_t second = millis() / 1000;
  if (m.version == gSetSeen && second == gSetSecond) return;
  gSetSeen = m.version;
  gSetSecond = second;
  const bool open = m.pairMode == "auto" || m.pairMode == "request";
  char b[160];
  if (!m.pairKnown) {
    snprintf(b, sizeof b, "The hub's firmware doesn't report pairing.");
  } else if (!m.pairFixed) {
    snprintf(b, sizeof b, "This hub shows a code on its screen: phones pair with it any time. %d of %d paired.",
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
  const bool canPair = m.pairKnown && m.pairFixed;
  if (canPair) lv_obj_remove_flag(gSet.pairBtn, LV_OBJ_FLAG_HIDDEN);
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
  switch (gScr) {
    case Scr::Connect: buildConnect(scr); break;
    case Scr::Keypad: buildKeypad(scr); break;
    case Scr::Main: buildMain(scr); break;
    case Scr::Picker: buildPicker(scr); break;
    case Scr::Settings: buildSettings(scr); break;
  }
  gDirty = false;
}

}  // namespace

void init() {
  go(hublink::phase() == hublink::Phase::Online ? Scr::Main : Scr::Connect);
  build();
  board::setBrightness(80);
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
    case board::Button::PlusShort:
      if (gScr == Scr::Main && m.haveSlots) remote::activateSlot((m.current + 1) % 3);
      break;
    case board::Button::BootShort:
      if (online && m.haveSlots) remote::setBypass(!m.bypass);
      break;
    case board::Button::PwrShort:
      if (online) go(Scr::Main);
      break;
    case board::Button::PwrLong:
      logf("UI", "power off");
      board::powerOff();
      break;
    default: break;
  }

  if (gDirty) build();
  if (gScr == Scr::Main) refreshMain();
  if (gScr == Scr::Settings) refreshSettings();
  board::tick();
}

}  // namespace ui
