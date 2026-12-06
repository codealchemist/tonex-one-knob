#pragma once

// Phone control: a Wi-Fi access point serving the web app (HTTP + WebSocket)
// and a Bluetooth LE service, both speaking the JSON API in net/api.h.

#include <stdint.h>

namespace net {

void start();  // brings up what settings() enables
// Turns either link on/off at runtime (and remembers it in settings).
void setWifi(bool on);
void setBle(bool on);

bool wifiOn();
bool bleOn();
const char* ssid();      // access point name ("ToneX-Knob-1C3D")
const char* bleName();   // advertised name
const char* address();   // "192.168.4.1"
int wifiClients();       // authenticated WebSocket sessions
bool bleConnected();
// Passkey to show while a phone pairs (show it % 1000000), 0 if none.
uint32_t blePasskey();
// Devices bonded over Bluetooth: log them / forget them all (dev console).
void bleListPaired();
void bleForgetPaired();

}  // namespace net
