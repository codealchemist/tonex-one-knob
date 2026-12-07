#pragma once

// The remote's Bluetooth link to the hub (the knob wired to the ToneX One):
// finds hubs, pairs with the hub's code, reconnects to the paired hub on its
// own, and carries the JSON API (net/api.h) both ways.

#include <stdint.h>

#include <string>
#include <vector>

namespace hublink {

enum class Phase : uint8_t {
  NoHub,       // nothing paired: pick a hub
  Scanning,    // looking for hubs
  Pairing,     // connecting to a new hub with a code
  Connecting,  // to the paired hub
  Online,      // connected, encrypted, messages flow
};

struct Found {
  std::string name;
  std::string addr;  // "aa:bb:cc:dd:ee:ff"
  uint8_t type;      // BLE address type
  int rssi;
};

// The link task; connects to the paired hub if there is one. After a
// stop() (a wake from deep sleep, `fresh`), the first try connects without
// scanning first: the hub already let the old link go.
void start(bool fresh = false);
void stop();  // disconnects cleanly (before deep sleep); no reconnecting

Phase phase();
// What's going on, or why the last attempt failed, for the screen.
std::string status();
// While reconnecting: why the last try failed ("" when none yet). Stays put
// through the retries, beside status(), so the screen doesn't flip between them.
std::string problem();
std::string hubName();  // the paired hub's name ("" with none)

void scan();  // ~5 s; results in found()
std::vector<Found> found();
// Pairs with found()[i] using the hub's 6-digit code; the hub must have
// pairing open (automatic while nothing is paired, or from its app).
void pair(size_t i, uint32_t code);
void forgetHub();  // also drops the bond

// One JSON message to the hub; false while not online.
bool send(const std::string& msg);
// The next complete message from the hub, if any.
bool receive(std::string& msg);
// Bumped on every change of phase, status or found(): the screen redraws.
uint32_t version();

}  // namespace hublink
