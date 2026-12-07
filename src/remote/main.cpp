// The remote: a Waveshare ESP32-S3-Touch-LCD-1.54 that controls the ToneX
// One through the hub (the knob wired to the pedal) over Bluetooth.
// Build: pio run -e s3-remote (README: "The remote").
#include <Arduino.h>
#include <esp_heap_caps.h>

#include <string>

#include "log.h"
#include "remote/board.h"
#include "remote/link.h"
#include "remote/model.h"
#include "remote/ui.h"
#include "version.h"

void setup() {
  heap_caps_malloc_extmem_enable(256);  // big allocations to PSRAM: internal RAM for Bluetooth
  logInit();
  board::init();  // early: it holds the battery power on
  logf("main", "ToneX Remote %s on ESP32-S3-Touch-LCD-1.54", FW_VERSION);
  hublink::start(board::wokeFromSleep());
  ui::init();
}

void loop() {
  ui::loop();
  // Console (tests): 'r' reboots, 'h' looks for hubs, 'f' forgets the hub,
  // 'n' next slot, 'b' bypass, 'v' volume up, 'm' shows the model, 's'
  // screenshot, '1'..'9' open a screen (ui::debugGo), '+' '-' the editor's
  // buttons, '?' its value, 'c' the battery, 'D' 'O' the dim and
  // screen-off lists, 'K' buttons, 'L' the PLUS hold list, 'w'..'z' run
  // BOOT press/hold, PLUS press/hold;
  // 'p' and 6 digits pairs with the first hub found (as the keypad does).
  static std::string code;
  static bool readingCode = false;
  while (Serial.available()) {
    const int ch = Serial.read();
    if (readingCode) {
      if (ch >= '0' && ch <= '9') code += static_cast<char>(ch);
      if (code.size() == 6) {
        hublink::pair(0, static_cast<uint32_t>(atol(code.c_str())));
        readingCode = false;
      }
      continue;
    }
    if (ch == 'p') {
      code.clear();
      readingCode = true;
    }
    if (ch == 'r') ESP.restart();
    if (ch == 'f') hublink::forgetHub();
    if (ch == 'h') hublink::scan();
    if (ch == 's') board::screenshot();
    if (ch >= '1' && ch <= '9') ui::debugGo(ch - '0');
    if (ch == '+' || ch == '-') ui::debugStep(ch == '+' ? 1 : -1);
    if (ch == '?') ui::debugValue();
    if (ch == 'S') ui::debugGo(14);  // the sleep list; 'Z' sleeps now for 10 s
    if (ch == 'Z') ui::debugSleep();
    if (ch == 'K') ui::debugGo(12);  // the Buttons screen; 'L' the PLUS hold list
    if (ch == 'L') ui::debugGo(13);
    if (ch >= 'w' && ch <= 'z') ui::debugAction(ch - 'w');  // BOOT press/hold, PLUS press/hold
    if (ch == 'D') ui::debugGo(10);  // the dim and screen-off lists
    if (ch == 'O') ui::debugGo(11);
    if (ch == 'c') {
      const board::Battery b = board::battery();
      logf("battery", "%s, %d mV, %d %%, %s", b.present ? "present" : "none", b.mv, b.percent,
           b.charging ? "charging" : "not charging");
    }
    if (ch == 'n') remote::activateSlot((remote::model().current + 1) % 3);
    if (ch == 'b') remote::setBypass(!remote::model().bypass);
    if (ch == 'v') remote::setVolume(remote::model().volume + 0.5f);
    if (ch == 'm') {
      const auto& m = remote::model();
      logf("model", "ready %d, slots %d/%d/%d, current %c \"%s\", volume %.1f, bypass %d, pair %s, %d bonds",
           m.ready, m.slots[0] + 1, m.slots[1] + 1, m.slots[2] + 1, 'A' + m.current, m.livePreset().c_str(),
           m.volume, m.bypass, m.pairMode.c_str(), static_cast<int>(m.bonds.size()));
    }
  }
  delay(5);
}
