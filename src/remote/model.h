#pragma once

// The remote's view of the pedal: what the hub last sent (net/api.h state),
// and commands back to it. Lives on the UI task: apply() is fed from
// hublink::receive() there.

#include <stdint.h>

#include <string>
#include <vector>

namespace remote {

constexpr int kPresets = 20;

struct Range {
  float min = 0, max = 10, step = 0.1f;
  int decimals = 1;
};

struct Bond {
  std::string addr;
  bool random = false, on = false;
};

struct Model {
  uint32_t version = 0;  // bumped on every change
  bool haveHello = false, haveState = false;
  std::string fw;
  bool sim = false;
  std::string phase;  // "ready", "names", ...
  bool ready = false;
  std::string usb;    // the hub's pedal port status
  std::string names[kPresets];
  uint32_t colors[kPresets] = {};
  bool haveSlots = false;
  int slots[3] = {0, 1, 2};
  int current = 0;
  float volume = 0;  // G_MASTER_VOLUME
  bool bypass = false;
  Range volumeRange;
  // Pairing on the hub (state.pair)
  bool pairKnown = false, pairFixed = false;
  std::string pairMode, pairLast;  // "closed" | "auto" | "request" | "screen"
  int pairLeft = 0, pairFails = 0, pairMax = 3;
  uint32_t pairAt = 0;  // millis() when pairLeft arrived
  std::vector<Bond> bonds;
  std::string error;  // the hub's last error message, for a toast
  uint32_t errorSeq = 0;

  const std::string& livePreset() const { return names[slots[current]]; }
  uint32_t slotColor(int s) const { return colors[slots[s]]; }
};

const Model& model();
void apply(const std::string& msg);  // one message from the hub
void reset();                         // the link dropped

// Commands (sent at once; the hub answers with a state).
void activateSlot(int slot);
void loadPreset(int slot, int preset);
void setVolume(float v);
void setBypass(bool on);
void pairOpen();
void pairStop();
void askState();

}  // namespace remote
