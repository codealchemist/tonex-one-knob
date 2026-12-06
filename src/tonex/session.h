#pragma once

// Talks to one ToneX One over a byte transport: handshake, sync of preset
// names and the active preset, and the edits the UI asks for. Pure C++ and
// single-threaded; src/tonex/client.* runs it on a FreeRTOS task.
//
// Boot sequence (as the reference project does it):
//   hello -> state -> details of presets 0..19 (names) -> details of the
//   active preset (parameters) -> master volume -> Ready.

#include <cstdint>
#include <functional>
#include <vector>

#include "tonex/params.h"
#include "tonex/protocol.h"

namespace tonex {

enum class Phase : uint8_t { Disconnected, Hello, State, Names, Details, Ready };

struct Model {
  Phase phase = Phase::Disconnected;
  int namesLoaded = 0;  // during Phase::Names, 0..20

  char names[kNumPresets][kPresetNameLen + 1] = {};
  bool nameKnown[kNumPresets] = {};

  bool haveState = false;
  StateFields state;

  // Parameters of the active preset (the pedal only edits the active one).
  bool haveParams = false;
  int paramsPreset = -1;
  float params[kNumParams] = {};

  bool haveMasterVolume = false;
  float masterVolume = 0;  // raw 0..10
  float presetTempo = 120;

  uint32_t version = 0;  // bumped on every change the UI should redraw for
  uint32_t framesRx = 0, frameErrors = 0, unknownMsgs = 0;

  int activePreset() const { return state.slotPreset[static_cast<int>(state.currentSlot)] % kNumPresets; }
  bool ready() const { return phase == Phase::Ready; }
};

class Session {
 public:
  using SendFn = std::function<bool(const std::vector<uint8_t>& framed)>;
  using LogFn = std::function<void(const char* msg)>;

  explicit Session(SendFn send, LogFn log = nullptr) : send_(std::move(send)), log_(std::move(log)) {}

  void onConnected(uint32_t nowMs);
  void onDisconnected();
  void onBytes(const uint8_t* data, size_t len, uint32_t nowMs);
  void tick(uint32_t nowMs);

  // UI commands. They update the model at once (so the UI is responsive)
  // and are sent coalesced: a knob spun fast sends the latest value only.
  void setParam(int p, float value, uint32_t nowMs);
  void setGlobal(int g, float value, uint32_t nowMs);
  void activateSlot(Slot s, uint32_t nowMs);
  void loadPreset(Slot s, int preset, uint32_t nowMs);
  void resync(uint32_t nowMs);

  float globalValue(int g) const;
  const Model& model() const { return m_; }

 private:
  void handleFrame(const uint8_t* f, size_t len, uint32_t now);
  void handleMessage(const std::vector<uint8_t>& msg, uint32_t now);
  void request(const std::vector<uint8_t>& payload, uint32_t now, bool expectReply = true);
  void sendState(uint32_t now);
  void changed() { m_.version++; }
  void log(const char* fmt, ...);

  SendFn send_;
  LogFn log_;
  Model m_;
  Deframer deframer_;
  std::vector<uint8_t> blob_;  // last state blob, edited and written back whole

  // Request/retry bookkeeping.
  std::vector<uint8_t> lastRequest_;
  bool awaiting_ = false;
  uint32_t sentAtMs_ = 0;
  int retries_ = 0;

  // Coalesced outgoing edits.
  static constexpr uint32_t kSendIntervalMs = 25;
  static constexpr uint32_t kEchoGuardMs = 400;
  bool paramDirty_[kNumParams] = {};
  bool anyParamDirty_ = false;
  bool stateDirty_ = false;
  bool volumeDirty_ = false;
  bool tempoDirty_ = false;
  uint32_t lastSendMs_ = 0;
  uint32_t lastLocalParamEditMs_ = 0;
  uint32_t lastLocalStateEditMs_ = 0;
  bool editedSinceBoot_ = false;
  int detailsWantedFor_ = -1;
  uint32_t detailsDueMs_ = 0;
};

const char* phaseName(Phase p);

}  // namespace tonex
