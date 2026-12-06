#pragma once

// ToneX One USB control protocol: framing, message builders and parsers.
//
// Pure C++ (no ESP-IDF / Arduino), so it builds and is tested on the host:
// tools/test_protocol.sh.
//
// Protocol knowledge comes from Builty/TonexOneController (Greg Smith,
// Apache-2.0, https://github.com/Builty/TonexOneController), which in turn
// credits vit3k/tonex_controller. This is an independent re-implementation;
// see NOTICE. Facts used:
//   - Transport: the pedal's CDC-ACM "ToneX Control VCOM" interface,
//     VID 0x1963 / PID 0x00D1, 115200 8N1, DTR+RTS on.
//   - Framing: HDLC-like. 0x7E start/end flag, 0x7D escape (byte ^ 0x20) for
//     0x7E/0x7D, CRC-16/X.25 (poly 0x8408 reflected, init 0xFFFF, final ~)
//     appended little-endian before the end flag, computed on unescaped data.
//   - Message: B9 03 <type> <size> <unknown> <payload...>. Integers are
//     encoded as a single byte, 0x80 <u8>, or 0x81/0x82 <u16 LE>.
//   - 0x88 prefixes a little-endian IEEE-754 float.

#include <cstddef>
#include <cstdint>
#include <vector>

namespace tonex {

constexpr uint16_t kUsbVid = 0x1963;
constexpr uint16_t kUsbPidToneXOne = 0x00D1;
constexpr int kNumPresets = 20;
constexpr int kPresetNameLen = 32;

enum class MsgType : uint8_t {
  Unknown,
  Hello,          // 0x0002
  State,          // 0x0306
  PresetDetails,  // 0x0304 (short "summary" form, ~2 kB)
  PresetFull,     // 0x0303 (full form, ~30 kB, ignored)
  ParamChanged,   // 0x0309
};

enum class Slot : uint8_t { A = 0, B = 1, C = 2 };

// ---------------------------------------------------------------- framing --

uint16_t crc16(const uint8_t* data, size_t len);

// Wraps `payload` in flags, escapes it and appends the CRC.
std::vector<uint8_t> frame(const uint8_t* payload, size_t len);
inline std::vector<uint8_t> frame(const std::vector<uint8_t>& p) { return frame(p.data(), p.size()); }

enum class FrameError { Ok, TooShort, BadFlags, BadEscape, BadCrc };

// Unescapes one complete frame (0x7E ... 0x7E) and checks its CRC. On Ok,
// `out` is the payload without CRC.
FrameError unframe(const uint8_t* in, size_t len, std::vector<uint8_t>& out);

// Byte-stream reassembler: USB bulk transfers can split or merge frames.
// Feed raw bytes in; complete frames (flags included) come out.
class Deframer {
 public:
  explicit Deframer(size_t maxFrame = 16384) : max_(maxFrame) {}
  // Calls onFrame(const uint8_t*, size_t) for every complete frame.
  template <typename F>
  void feed(const uint8_t* data, size_t len, F&& onFrame) {
    for (size_t i = 0; i < len; i++) {
      const uint8_t b = data[i];
      if (!inFrame_) {
        if (b == 0x7E) {
          buf_.clear();
          buf_.push_back(b);
          inFrame_ = true;
        }
        continue;
      }
      if (b == 0x7E) {
        if (buf_.size() == 1) continue;  // back-to-back flags: still at start
        buf_.push_back(b);
        onFrame(buf_.data(), buf_.size());
        buf_.clear();
        inFrame_ = false;
        continue;
      }
      if (buf_.size() >= max_) {  // runaway: drop and resync on next flag
        buf_.clear();
        inFrame_ = false;
        overflows_++;
        continue;
      }
      buf_.push_back(b);
    }
  }
  void reset() { buf_.clear(); inFrame_ = false; }
  uint32_t overflows() const { return overflows_; }

 private:
  std::vector<uint8_t> buf_;
  size_t max_;
  bool inFrame_ = false;
  uint32_t overflows_ = 0;
};

// ---------------------------------------------------------- value coding --

// Reads one encoded integer at `idx`, advancing it. Returns false if it
// would read past `len`.
bool readValue(const uint8_t* msg, size_t len, size_t& idx, uint16_t& value);
void writeValue(std::vector<uint8_t>& out, uint16_t value, bool force16 = false);
float readFloatLE(const uint8_t* p);
void writeFloatLE(uint8_t* p, float f);

// ------------------------------------------------------------- messages ---

struct Header {
  MsgType type = MsgType::Unknown;
  uint16_t rawType = 0;
  uint16_t size = 0;
  size_t payloadOffset = 0;  // index of the first payload byte in the unframed message
};

// Parses the header of an unframed message and checks that the declared
// size matches the bytes present (the same check the reference uses).
bool parseHeader(const std::vector<uint8_t>& msg, Header& h);

// Request builders (payloads before framing).
std::vector<uint8_t> buildHello();
std::vector<uint8_t> buildRequestState();
std::vector<uint8_t> buildRequestPresetDetails(uint8_t preset, bool full = false);
std::vector<uint8_t> buildSetParam(uint8_t paramIndex, float value);  // active preset only
std::vector<uint8_t> buildSetMasterVolume(float raw0to10);
std::vector<uint8_t> buildRequestMasterVolume();
std::vector<uint8_t> buildSetPresetTempo(float bpm);
std::vector<uint8_t> buildSetState(const std::vector<uint8_t>& stateBlob);

// ----------------------------------------------------------- state blob ---
//
// The pedal's global state, as sent in a State message and written back
// whole to change anything in it. Field offsets are relative to the start
// (head) or end (tail) of the blob, as found by the reference project.

struct StateFields {
  float inputTrim = 0;   // dB, -15..15
  bool stompMode = false;  // false = A/B mode, true = stomp (slot C)
  bool cabSimBypass = false;
  uint8_t tuningMode = 0;  // 0 mute, 1 through
  uint8_t slotPreset[3] = {0, 1, 2};
  Slot currentSlot = Slot::A;
  bool bypass = false;
  uint16_t tuningRef = 440;
  bool directMonitor = false;
  uint8_t tempoSource = 0;  // 0 global, 1 preset
  float bpm = 120;
  uint8_t colors[kNumPresets][3] = {};
  bool colorsValid = false;
};

namespace state_off {
constexpr size_t kHeadInputTrim = 15;  // float (0x88 at 14)
constexpr size_t kHeadStompMode = 19;
constexpr size_t kHeadCabBypass = 20;
constexpr size_t kHeadTuningMode = 21;
constexpr size_t kHeadColors = 22;
constexpr size_t kTailBpm = 4;
constexpr size_t kTailTempoSource = 6;
constexpr size_t kTailDirectMonitor = 7;
constexpr size_t kTailTuningRef = 9;
constexpr size_t kTailCurrentSlot = 11;
constexpr size_t kTailBypass = 12;
constexpr size_t kTailSlotC = 14;
constexpr size_t kTailSlotB = 16;
constexpr size_t kTailSlotA = 18;
constexpr size_t kMinLength = 64;
}  // namespace state_off

bool parseState(const uint8_t* blob, size_t len, StateFields& s);
// Writes the editable fields of `s` back into `blob` in place (colors untouched).
bool writeState(std::vector<uint8_t>& blob, const StateFields& s);

// --------------------------------------------------------- preset details --

constexpr int kNumParams = 109;  // see params.h, TONEX_PARAM_LAST

struct PresetDetails {
  bool hasName = false;
  char name[kPresetNameLen + 1] = {};
  bool hasParams = false;
  float params[kNumParams] = {};
  bool hasTempo = false;
  float presetTempo = 0;
};

bool parsePresetDetails(const uint8_t* payload, size_t len, PresetDetails& d);

// --------------------------------------------------------- param changed ---

struct ParamChange {
  bool hasMasterVolume = false;
  float masterVolume = 0;  // raw 0..10
  bool hasPresetTempo = false;
  float presetTempo = 0;
  bool hasParam = false;  // unverified extension, see protocol.cpp
  uint8_t paramIndex = 0;
  float paramValue = 0;
};

bool parseParamChanged(const uint8_t* payload, size_t len, ParamChange& c);

}  // namespace tonex
