#include "settings.h"

#include <Preferences.h>
#include <esp_random.h>

#include <cstdio>
#include <cstring>

namespace {
Settings gSettings;
}

Settings& settings() { return gSettings; }

void settingsLoad() {
  Preferences p;
  p.begin("tonexknob", true);
  gSettings.brightness = p.getUChar("bright", gSettings.brightness);
  gSettings.flipScreen = p.getBool("flip", gSettings.flipScreen);
  gSettings.reverseKnob = p.getBool("revknob", gSettings.reverseKnob);
  gSettings.startOnLiveSlot = p.getBool("livefocus", gSettings.startOnLiveSlot);
  gSettings.colorMode = p.getUChar("colormode2", gSettings.colorMode);
  gSettings.wifiOn = p.getBool("wifi", gSettings.wifiOn);
  gSettings.bleOn = p.getBool("ble", gSettings.bleOn);
  p.getString("wifipass", gSettings.wifiPass, sizeof gSettings.wifiPass);
  p.getString("pin", gSettings.pin, sizeof gSettings.pin);
  p.end();
  if (strlen(gSettings.wifiPass) < 8 || strlen(gSettings.pin) != 6) settingsNewSecrets();
}

void settingsNewSecrets() {
  // No 0/O, 1/l/I: the password is read off a small screen.
  static const char kAlpha[] = "abcdefghjkmnpqrstuvwxyz23456789";
  for (int i = 0; i < 10; i++) gSettings.wifiPass[i] = kAlpha[esp_random() % (sizeof kAlpha - 1)];
  gSettings.wifiPass[10] = 0;
  snprintf(gSettings.pin, sizeof gSettings.pin, "%06lu", static_cast<unsigned long>(esp_random() % 1000000));
  settingsSave();
}

void settingsSave() {
  Preferences p;
  p.begin("tonexknob", false);
  p.putUChar("bright", gSettings.brightness);
  p.putBool("flip", gSettings.flipScreen);
  p.putBool("revknob", gSettings.reverseKnob);
  p.putBool("livefocus", gSettings.startOnLiveSlot);
  p.putUChar("colormode2", gSettings.colorMode);
  p.putBool("wifi", gSettings.wifiOn);
  p.putBool("ble", gSettings.bleOn);
  p.putString("wifipass", gSettings.wifiPass);
  p.putString("pin", gSettings.pin);
  p.end();
}
