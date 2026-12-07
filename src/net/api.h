#pragma once

// JSON control API shared by every phone link (WebSocket, Bluetooth LE) and
// the serial console. Messages are single JSON objects.
//
// Phone -> device ("cmd"):
//   {"cmd":"hello","pin":"123456"}        must come first on Wi-Fi
//   {"cmd":"meta"} / {"cmd":"state"}      ask for a full message
//   {"cmd":"param","id":12,"value":6.5}   preset parameter (active preset)
//   {"cmd":"global","id":0,"value":7}     pedal-wide setting (params.h Global)
//   {"cmd":"slot","slot":1}               make slot A/B/C (0..2) live
//   {"cmd":"load","slot":1,"preset":6}    load preset 0..19 into a slot
//   {"cmd":"resync"}
//   {"cmd":"pair","action":"open"}        Bluetooth pairing for one new device
//   {"cmd":"pair","action":"stop"}        close pairing
//   {"cmd":"pair","action":"forget","addr":"aa:bb:cc:dd:ee:ff","random":true}
// Device -> phone ("type"): hello, meta (parameter/block definitions),
// state (everything shown, sent on every change; state.pair: the paired
// devices and the pairing window), error.

#include <stddef.h>

#include <string>
#include <vector>

#include "tonex/session.h"

namespace api {

struct Client {
  bool authed = false;  // Wi-Fi clients after a correct PIN; BLE/serial always
  int badPins = 0;
};

void setSimulator(bool sim);
// What the knob's pedal port is doing ("Waiting for ToneX One", "Not a ToneX
// One (1234:5678)"...): sent in every state as link.usb. A change of it
// alone is pushed to clients too (net.cpp).
void setLinkStatus(const char* (*status)());
const char* linkStatus();
// Bluetooth pairing (net.cpp): state.pair as a JSON object, and the "pair"
// command (false with `err` set when refused).
void setPairing(std::string (*json)(),
                bool (*command)(const char* action, const char* addr, bool random, std::string& err));
std::string meta();
std::string state(const tonex::Model& m);
// Handles one message; appends complete reply messages to `out`.
void handle(const char* msg, size_t len, Client& c, std::vector<std::string>& out);

}  // namespace api
