#pragma once

// A simulated ToneX One at the byte level: takes the framed requests the
// client sends and returns framed replies in the pedal's formats. Lets the
// whole stack (client state machine, parsers, UI) run with no pedal attached:
// dev mode on the board, and the host tests.
//
// It answers exactly the requests the client uses and reproduces only the
// structure our parsers rely on. It is not evidence the real pedal behaves
// the same way; that's what the hardware test checklist is for.

#include <cstdint>
#include <vector>

#include "tonex/protocol.h"

namespace tonex {

class MockDevice {
 public:
  MockDevice();

  // Feed one framed request; returns zero or more framed replies.
  std::vector<std::vector<uint8_t>> handle(const uint8_t* framed, size_t len);

  // For tests: the state blob the mock currently holds.
  const std::vector<uint8_t>& stateBlob() const { return state_; }
  float param(int preset, int p) const { return params_[preset][p]; }
  float masterVolume() const { return masterVolume_; }
  void setActiveParam(int p, float v);  // simulate a knob turned on the pedal
  std::vector<uint8_t> buildParamChanged(uint8_t kind, uint8_t index, float v) const;

 private:
  std::vector<uint8_t> reply(uint16_t type, const std::vector<uint8_t>& payload) const;
  std::vector<uint8_t> buildStateBlob() const;
  std::vector<uint8_t> buildDetails(int preset) const;
  int activePreset() const;

  std::vector<uint8_t> state_;
  char names_[kNumPresets][kPresetNameLen + 1];
  float params_[kNumPresets][kNumParams];
  float tempo_[kNumPresets];
  float masterVolume_ = 7.5f;
};

}  // namespace tonex
