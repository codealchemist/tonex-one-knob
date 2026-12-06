#include "tonex/protocol.h"

#include <cstring>

namespace tonex {

// ---------------------------------------------------------------- framing --

uint16_t crc16(const uint8_t* data, size_t len) {
  uint16_t crc = 0xFFFF;
  for (size_t i = 0; i < len; i++) {
    crc ^= data[i];
    for (int b = 0; b < 8; b++) crc = (crc & 1) ? (crc >> 1) ^ 0x8408 : (crc >> 1);
  }
  return static_cast<uint16_t>(~crc);
}

static void pushStuffed(std::vector<uint8_t>& out, uint8_t b) {
  if (b == 0x7E || b == 0x7D) {
    out.push_back(0x7D);
    out.push_back(b ^ 0x20);
  } else {
    out.push_back(b);
  }
}

std::vector<uint8_t> frame(const uint8_t* payload, size_t len) {
  std::vector<uint8_t> out;
  out.reserve(len + len / 16 + 6);
  out.push_back(0x7E);
  for (size_t i = 0; i < len; i++) pushStuffed(out, payload[i]);
  const uint16_t crc = crc16(payload, len);
  pushStuffed(out, crc & 0xFF);
  pushStuffed(out, crc >> 8);
  out.push_back(0x7E);
  return out;
}

FrameError unframe(const uint8_t* in, size_t len, std::vector<uint8_t>& out) {
  out.clear();
  if (len < 4) return FrameError::TooShort;
  if (in[0] != 0x7E || in[len - 1] != 0x7E) return FrameError::BadFlags;
  out.reserve(len);
  for (size_t i = 1; i < len - 1; i++) {
    if (in[i] == 0x7D) {
      if (i + 1 >= len - 1) return FrameError::BadEscape;
      out.push_back(in[++i] ^ 0x20);
    } else if (in[i] == 0x7E) {
      break;
    } else {
      out.push_back(in[i]);
    }
  }
  if (out.size() < 2) return FrameError::TooShort;
  const uint16_t rx = static_cast<uint16_t>(out[out.size() - 2] | (out[out.size() - 1] << 8));
  out.resize(out.size() - 2);
  if (crc16(out.data(), out.size()) != rx) return FrameError::BadCrc;
  return FrameError::Ok;
}

// ---------------------------------------------------------- value coding --

bool readValue(const uint8_t* msg, size_t len, size_t& idx, uint16_t& value) {
  if (idx >= len) return false;
  const uint8_t tag = msg[idx];
  if (tag == 0x81 || tag == 0x82) {
    if (idx + 2 >= len) return false;
    value = static_cast<uint16_t>(msg[idx + 1] | (msg[idx + 2] << 8));
    idx += 3;
  } else if (tag == 0x80) {
    if (idx + 1 >= len) return false;
    value = msg[idx + 1];
    idx += 2;
  } else {
    value = tag;
    idx += 1;
  }
  return true;
}

void writeValue(std::vector<uint8_t>& out, uint16_t value, bool force16) {
  if (force16 || value > 0xFF) {
    out.push_back(0x82);
    out.push_back(value & 0xFF);
    out.push_back(value >> 8);
  } else if (value >= 0x80) {
    out.push_back(0x80);
    out.push_back(static_cast<uint8_t>(value));
  } else {
    out.push_back(static_cast<uint8_t>(value));
  }
}

float readFloatLE(const uint8_t* p) {
  uint32_t u = static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) |
               (static_cast<uint32_t>(p[2]) << 16) | (static_cast<uint32_t>(p[3]) << 24);
  float f;
  std::memcpy(&f, &u, sizeof f);
  return f;
}

void writeFloatLE(uint8_t* p, float f) {
  uint32_t u;
  std::memcpy(&u, &f, sizeof u);
  p[0] = u & 0xFF;
  p[1] = (u >> 8) & 0xFF;
  p[2] = (u >> 16) & 0xFF;
  p[3] = (u >> 24) & 0xFF;
}

static const uint8_t* findBytes(const uint8_t* hay, size_t hayLen, const uint8_t* needle, size_t nLen) {
  if (nLen == 0 || hayLen < nLen) return nullptr;
  for (size_t i = 0; i + nLen <= hayLen; i++)
    if (std::memcmp(hay + i, needle, nLen) == 0) return hay + i;
  return nullptr;
}

// ------------------------------------------------------------- messages ---

static MsgType typeFromRaw(uint16_t raw) {
  switch (raw) {
    case 0x0002: return MsgType::Hello;
    case 0x0306: return MsgType::State;
    case 0x0304: return MsgType::PresetDetails;
    case 0x0303: return MsgType::PresetFull;
    case 0x0309: return MsgType::ParamChanged;
    default: return MsgType::Unknown;
  }
}

bool parseHeader(const std::vector<uint8_t>& msg, Header& h) {
  if (msg.size() < 5 || msg[0] != 0xB9 || msg[1] != 0x03) return false;
  size_t idx = 2;
  uint16_t type, size, unknown;
  if (!readValue(msg.data(), msg.size(), idx, type)) return false;
  if (!readValue(msg.data(), msg.size(), idx, size)) return false;
  if (!readValue(msg.data(), msg.size(), idx, unknown)) return false;
  h.rawType = type;
  h.type = typeFromRaw(type);
  h.size = size;
  if (msg.size() - idx == size) {
    h.payloadOffset = idx;
    return true;
  }
  // Requests carry one more header value before the payload (see the
  // builders below); accept that form too rather than drop the message.
  uint16_t extra;
  if (readValue(msg.data(), msg.size(), idx, extra) && msg.size() - idx == size) {
    h.payloadOffset = idx;
    return true;
  }
  return false;
}

std::vector<uint8_t> buildHello() {
  return {0xB9, 0x03, 0x00, 0x82, 0x04, 0x00, 0x80, 0x0B, 0x01, 0xB9, 0x02, 0x02, 0x0B};
}

std::vector<uint8_t> buildRequestState() {
  return {0xB9, 0x03, 0x00, 0x82, 0x06, 0x00, 0x80, 0x0B, 0x03, 0xB9, 0x02, 0x81, 0x06, 0x03, 0x0B};
}

std::vector<uint8_t> buildRequestPresetDetails(uint8_t preset, bool full) {
  return {0xB9, 0x03, 0x81, 0x00, 0x03, 0x82, 0x06, 0x00, 0x80, 0x0B, 0x03,
          0xB9, 0x04, 0x0B, 0x01, preset, static_cast<uint8_t>(full ? 1 : 0)};
}

// Shared shape of the 0x0309 "set value" request: kind 1 = preset tempo,
// 2 = preset parameter, 3 = global (index 0 = master volume).
static std::vector<uint8_t> buildSetValue(uint8_t kind, uint8_t a, uint8_t b, float value) {
  std::vector<uint8_t> m = {0xB9, 0x03, 0x81, 0x09, 0x03, 0x82, 0x0A, 0x00, 0x80, 0x0B, 0x03,
                            0xB9, 0x04, kind, a, b, 0x88, 0, 0, 0, 0};
  writeFloatLE(&m[m.size() - 4], value);
  return m;
}

std::vector<uint8_t> buildSetParam(uint8_t paramIndex, float value) {
  // Indices stay below 0x80 (kNumParams = 109), so one raw byte encodes them.
  return buildSetValue(0x02, 0x00, paramIndex, value);
}

std::vector<uint8_t> buildSetMasterVolume(float raw0to10) { return buildSetValue(0x03, 0x00, 0x00, raw0to10); }

std::vector<uint8_t> buildSetPresetTempo(float bpm) { return buildSetValue(0x01, 0x00, 0x01, bpm); }

std::vector<uint8_t> buildRequestMasterVolume() {
  return {0xB9, 0x03, 0x81, 0x0D, 0x03, 0x82, 0x05, 0x00, 0x80, 0x0B, 0x03, 0xB9, 0x03, 0x03, 0x00, 0x00};
}

std::vector<uint8_t> buildSetState(const std::vector<uint8_t>& blob) {
  std::vector<uint8_t> m = {0xB9, 0x03, 0x81, 0x06, 0x03, 0x82,
                            static_cast<uint8_t>(blob.size() & 0xFF), static_cast<uint8_t>(blob.size() >> 8),
                            0x80, 0x0B, 0x03};
  m.insert(m.end(), blob.begin(), blob.end());
  return m;
}

// ----------------------------------------------------------- state blob ---

bool parseState(const uint8_t* b, size_t len, StateFields& s) {
  using namespace state_off;
  if (len < kMinLength) return false;
  s.inputTrim = readFloatLE(b + kHeadInputTrim);
  s.stompMode = b[kHeadStompMode] != 0;
  s.cabSimBypass = b[kHeadCabBypass] != 0;
  s.tuningMode = b[kHeadTuningMode];
  s.bpm = readFloatLE(b + len - kTailBpm);
  s.tempoSource = b[len - kTailTempoSource];
  s.directMonitor = b[len - kTailDirectMonitor] != 0;
  s.tuningRef = static_cast<uint16_t>(b[len - kTailTuningRef] | (b[len - kTailTuningRef + 1] << 8));
  const uint8_t cur = b[len - kTailCurrentSlot];
  s.currentSlot = cur <= 2 ? static_cast<Slot>(cur) : Slot::A;
  s.bypass = b[len - kTailBypass] != 0;
  s.slotPreset[0] = b[len - kTailSlotA];
  s.slotPreset[1] = b[len - kTailSlotB];
  s.slotPreset[2] = b[len - kTailSlotC];

  // Preset colours: BA 14 then 20 x (B9 03 r g b).
  s.colorsValid = false;
  size_t idx = kHeadColors;
  if (idx + 2 < len && b[idx] == 0xBA && b[idx + 1] == kNumPresets) {
    idx += 2;
    bool ok = true;
    for (int p = 0; p < kNumPresets && ok; p++) {
      if (idx + 2 > len || b[idx] != 0xB9 || b[idx + 1] != 0x03) { ok = false; break; }
      idx += 2;
      for (int c = 0; c < 3 && ok; c++) {
        uint16_t v;
        ok = readValue(b, len, idx, v);
        s.colors[p][c] = static_cast<uint8_t>(v);
      }
    }
    s.colorsValid = ok;
  }
  return true;
}

bool writeState(std::vector<uint8_t>& blob, const StateFields& s) {
  using namespace state_off;
  const size_t len = blob.size();
  if (len < kMinLength) return false;
  uint8_t* b = blob.data();
  writeFloatLE(b + kHeadInputTrim, s.inputTrim);
  b[kHeadStompMode] = s.stompMode ? 1 : 0;
  b[kHeadCabBypass] = s.cabSimBypass ? 1 : 0;
  b[kHeadTuningMode] = s.tuningMode;
  writeFloatLE(b + len - kTailBpm, s.bpm);
  b[len - kTailTempoSource] = s.tempoSource;
  b[len - kTailDirectMonitor] = s.directMonitor ? 1 : 0;
  b[len - kTailTuningRef] = s.tuningRef & 0xFF;
  b[len - kTailTuningRef + 1] = s.tuningRef >> 8;
  b[len - kTailCurrentSlot] = static_cast<uint8_t>(s.currentSlot);
  b[len - kTailBypass] = s.bypass ? 1 : 0;
  b[len - kTailSlotA] = s.slotPreset[0];
  b[len - kTailSlotB] = s.slotPreset[1];
  b[len - kTailSlotC] = s.slotPreset[2];
  return true;
}

// --------------------------------------------------------- preset details --

bool parsePresetDetails(const uint8_t* p, size_t len, PresetDetails& d) {
  static const uint8_t kNameMarker[] = {0xB9, 0x04, 0xB9, 0x02, 0xBC, 0x21};
  static const uint8_t kParamMarker[] = {0xBA, 0x03, 0xBA, 0x6D};
  static const uint8_t kTempoMarker[] = {0xBA, 0x02};

  d.hasName = false;
  if (const uint8_t* m = findBytes(p, len, kNameMarker, sizeof kNameMarker)) {
    const size_t start = static_cast<size_t>(m - p) + sizeof kNameMarker;
    if (start + kPresetNameLen <= len) {
      std::memcpy(d.name, p + start, kPresetNameLen);
      d.name[kPresetNameLen] = 0;
      // Names are padded; strip trailing NULs/spaces and replace anything
      // the UI font can't draw.
      int n = static_cast<int>(strnlen(d.name, kPresetNameLen));
      while (n > 0 && (d.name[n - 1] == ' ' || d.name[n - 1] == 0)) d.name[--n] = 0;
      for (int i = 0; i < n; i++)
        if (static_cast<unsigned char>(d.name[i]) < 0x20 || static_cast<unsigned char>(d.name[i]) > 0x7E) d.name[i] = '?';
      d.hasName = true;
    }
  }

  d.hasTempo = false;
  if (const uint8_t* m = findBytes(p, len, kTempoMarker, sizeof kTempoMarker)) {
    // BA 02 88 <unknown f32> 88 <preset tempo f32>
    const size_t i = static_cast<size_t>(m - p) + sizeof kTempoMarker + 5;
    if (i + 5 <= len && p[i - 5] == 0x88 && p[i] == 0x88) {
      d.presetTempo = readFloatLE(p + i + 1);
      d.hasTempo = true;
    }
  }

  d.hasParams = false;
  if (const uint8_t* m = findBytes(p, len, kParamMarker, sizeof kParamMarker)) {
    size_t i = static_cast<size_t>(m - p) + sizeof kParamMarker;
    int n = 0;
    for (; n < kNumParams; n++) {
      if (i + 5 > len || p[i] != 0x88) break;
      d.params[n] = readFloatLE(p + i + 1);
      i += 5;
    }
    d.hasParams = (n == kNumParams);
  }
  return d.hasName || d.hasParams;
}

// --------------------------------------------------------- param changed ---

bool parseParamChanged(const uint8_t* p, size_t len, ParamChange& c) {
  c = ParamChange{};
  for (size_t i = 0; i + 3 < len; i++) {
    if (p[i] != 0xB9 || p[i + 1] != 0x04) continue;
    const uint8_t kind = p[i + 2];
    if (kind < 1 || kind > 3) continue;
    size_t idx = i + 3;
    uint16_t a, b;
    if (!readValue(p, len, idx, a) || !readValue(p, len, idx, b)) continue;
    if (idx + 5 > len || p[idx] != 0x88) continue;
    const float v = readFloatLE(p + idx + 1);
    if (kind == 3 && a == 0 && b == 0) {
      c.hasMasterVolume = true;
      c.masterVolume = v;
    } else if (kind == 1 && b == 1) {
      c.hasPresetTempo = true;
      c.presetTempo = v;
    } else if (kind == 2 && b < kNumParams) {
      // Not in the reference: by symmetry with the set-parameter request we
      // also accept B9 04 02 00 <index> 88 <float> as a parameter report,
      // e.g. a knob turned on the pedal. Unverified on hardware; harmless
      // if the pedal never sends it.
      c.hasParam = true;
      c.paramIndex = static_cast<uint8_t>(b);
      c.paramValue = v;
    }
  }
  return c.hasMasterVolume || c.hasPresetTempo || c.hasParam;
}

}  // namespace tonex
