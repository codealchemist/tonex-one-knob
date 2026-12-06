#pragma once

// Local device settings, kept in NVS.

#include <stdint.h>

struct Settings {
  uint8_t brightness = 80;  // percent
  bool flipScreen = false;
  bool reverseKnob = false;
  bool startOnLiveSlot = true;  // home focus starts on the live slot
  uint8_t colorMode = 0;        // displaySetColorMode()
  bool wifiOn = true;           // phone access point
  bool bleOn = true;            // phone Bluetooth LE
  char wifiPass[16] = "";       // WPA2 password of the access point (random)
  char pin[8] = "";             // 6 digits; web clients must send it (random)
};

// Makes a new random access point password and PIN (and saves).
void settingsNewSecrets();

Settings& settings();
void settingsLoad();
void settingsSave();
