#include "tonex/mock_device.h"

#include <cstdio>
#include <cstring>

#include "tonex/params.h"

namespace tonex {

namespace {

const char* const kMockNames[kNumPresets] = {
    "Plexi Crunch",   "Blackface Clean", "5150 Lead",     "AC30 Chime",     "Bassman Blues",
    "JCM800 Rhythm",  "Dumble ODS",      "Recto Modern",  "Tweed Deluxe",   "Klon > Twin",
    "SLO Crunch",     "Matchless DC30",  "Friedman BE",   "Orange Rockerverb", "Silver Jubilee",
    "Hiwatt Custom",  "Jazz Chorus",     "Bogner Uber",   "Two-Rock Clean", "Ambient Swell",
};

const uint8_t kMockColors[kNumPresets][3] = {
    {0xFF, 0x00, 0x00}, {0x00, 0xFF, 0xFF}, {0x2F, 0x00, 0xFF}, {0x9F, 0xFF, 0x00}, {0x00, 0x00, 0xFF},
    {0xFF, 0x3F, 0x00}, {0x00, 0xFF, 0x00}, {0x11, 0x00, 0x00}, {0x9F, 0xFF, 0x00}, {0x0F, 0xFF, 0x2F},
    {0xFF, 0x00, 0xFF}, {0x00, 0x19, 0x19}, {0xFF, 0x00, 0x00}, {0xFF, 0x3F, 0x00}, {0xBF, 0xBF, 0xBF},
    {0x00, 0x11, 0x00}, {0x00, 0xFF, 0xFF}, {0x05, 0x00, 0x11}, {0x0F, 0xFF, 0x2F}, {0x2F, 0x00, 0xFF},
};

void defaults(float* v) {
  for (int p = 0; p < kNumParams; p++) {
    const ParamDef& d = paramDef(p);
    v[p] = d.kind == Kind::Range ? (d.min + d.max) / 2 : d.min;
  }
  v[P_NG_ENABLE] = 1; v[P_NG_THRESHOLD] = -64; v[P_NG_RELEASE] = 20; v[P_NG_DEPTH] = -60;
  v[P_COMP_POST] = 1; v[P_COMP_THRESHOLD] = -14; v[P_COMP_MAKEUP] = -12; v[P_COMP_ATTACK] = 14;
  v[P_EQ_BASS] = 5; v[P_EQ_BASS_FREQ] = 300; v[P_EQ_MID] = 5; v[P_EQ_MID_Q] = 0.7f; v[P_EQ_MID_FREQ] = 750;
  v[P_EQ_TREBLE] = 5; v[P_EQ_TREBLE_FREQ] = 1900;
  v[P_AMP_ENABLE] = 1; v[P_AMP_SW1] = 0; v[P_AMP_GAIN] = 5; v[P_AMP_VOLUME] = 5; v[P_AMP_MIX] = 100;
  v[P_CAB_UNKNOWN] = 1; v[P_CAB_TYPE] = 0; v[P_VIR_BLEND] = 0;
  v[P_RVB_ENABLE] = 1;
  for (int m = 0; m < 6; m++) {
    v[P_RVB_S1_TIME + 4 * m] = 5; v[P_RVB_S1_PREDELAY + 4 * m] = 0;
    v[P_RVB_S1_COLOR + 4 * m] = 0; v[P_RVB_S1_MIX + 4 * m] = 20;
  }
  v[P_MOD_CH_RATE] = v[P_MOD_TR_RATE] = v[P_MOD_PH_RATE] = v[P_MOD_FL_RATE] = 0.5f;
  v[P_DLY_DG_TIME] = v[P_DLY_TP_TIME] = 350; v[P_DLY_DG_FEEDBACK] = v[P_DLY_TP_FEEDBACK] = 30;
  v[P_DLY_DG_MIX] = v[P_DLY_TP_MIX] = 20;
}

}  // namespace

MockDevice::MockDevice() {
  for (int i = 0; i < kNumPresets; i++) {
    std::memset(names_[i], 0, sizeof names_[i]);
    std::snprintf(names_[i], sizeof names_[i], "%s", kMockNames[i]);
    defaults(params_[i]);
    // Give each preset its own character so the UI shows real differences.
    params_[i][P_AMP_GAIN] = static_cast<float>((i * 37 + 62) % 100) / 10.0f;
    params_[i][P_AMP_VOLUME] = 4.0f + static_cast<float>(i % 5) * 0.5f;
    params_[i][P_COMP_ENABLE] = (i % 3 == 0) ? 1 : 0;
    params_[i][P_MOD_ENABLE] = (i % 4 == 1) ? 1 : 0;
    params_[i][P_MOD_MODEL] = static_cast<float>(i % 5);
    params_[i][P_DLY_ENABLE] = (i % 2) ? 1 : 0;
    params_[i][P_DLY_MODEL] = static_cast<float>(i % 2);
    params_[i][P_RVB_MODEL] = static_cast<float>(i % 6);
    params_[i][P_CAB_TYPE] = (i % 7 == 3) ? 1 : 0;
    tempo_[i] = 100.0f + i * 2;
  }
  state_ = buildStateBlob();
}

std::vector<uint8_t> MockDevice::buildStateBlob() const {
  std::vector<uint8_t> b;
  // Head: filler up to the 0x88 float marker at 14, then the fixed fields.
  for (int i = 0; i < 14; i++) b.push_back(static_cast<uint8_t>(0x10 + i));
  b.push_back(0x88);
  b.resize(19, 0);
  writeFloatLE(&b[15], 0.0f);  // input trim
  b.push_back(0);              // 19 stomp mode
  b.push_back(0);              // 20 cab sim bypass
  b.push_back(1);              // 21 tuning mode
  b.push_back(0xBA);           // 22 colours
  b.push_back(kNumPresets);
  for (int p = 0; p < kNumPresets; p++) {
    b.push_back(0xB9);
    b.push_back(0x03);
    for (int c = 0; c < 3; c++) writeValue(b, kMockColors[p][c]);
  }
  for (int i = 0; i < 6; i++) b.push_back(0x20);  // unknown middle section
  // Tail, written by offset-from-end so it matches the parser's view.
  const size_t tailStart = b.size();
  b.resize(tailStart + 18, 0x00);
  const size_t len = b.size();
  b[len - state_off::kTailSlotA] = 0;
  b[len - state_off::kTailSlotB] = 1;
  b[len - state_off::kTailSlotC] = 2;
  b[len - state_off::kTailBypass] = 0;
  b[len - state_off::kTailCurrentSlot] = 0;
  b[len - state_off::kTailTuningRef] = 440 & 0xFF;
  b[len - state_off::kTailTuningRef + 1] = 440 >> 8;
  b[len - state_off::kTailDirectMonitor] = 1;
  b[len - state_off::kTailTempoSource] = 0;
  b[len - 5] = 0x88;
  writeFloatLE(&b[len - state_off::kTailBpm], 120.0f);
  return b;
}

int MockDevice::activePreset() const {
  StateFields s;
  parseState(state_.data(), state_.size(), s);
  return s.slotPreset[static_cast<int>(s.currentSlot)] % kNumPresets;
}

void MockDevice::setActiveParam(int p, float v) { params_[activePreset()][p] = v; }

std::vector<uint8_t> MockDevice::reply(uint16_t type, const std::vector<uint8_t>& payload) const {
  std::vector<uint8_t> m = {0xB9, 0x03};
  writeValue(m, type);
  writeValue(m, static_cast<uint16_t>(payload.size()), true);
  writeValue(m, 0x0B);
  m.insert(m.end(), payload.begin(), payload.end());
  return frame(m);
}

std::vector<uint8_t> MockDevice::buildDetails(int preset) const {
  std::vector<uint8_t> d = {0xB9, 0x02, 0x81, 0x00, 0x01};
  // BA 02 88 <unknown> 88 <preset tempo>
  d.insert(d.end(), {0xBA, 0x02, 0x88, 0, 0, 0, 0, 0x88, 0, 0, 0, 0});
  writeFloatLE(&d[d.size() - 4], tempo_[preset]);
  d.insert(d.end(), {0xB9, 0x04, 0xB9, 0x02, 0xBC, 0x21});
  for (int i = 0; i < kPresetNameLen; i++) d.push_back(static_cast<uint8_t>(names_[preset][i]));
  d.insert(d.end(), {0xBA, 0x03, 0xBA, 0x6D});
  for (int p = 0; p < kNumParams; p++) {
    d.push_back(0x88);
    uint8_t f[4];
    writeFloatLE(f, params_[preset][p]);
    d.insert(d.end(), f, f + 4);
  }
  return d;
}

std::vector<uint8_t> MockDevice::buildParamChanged(uint8_t kind, uint8_t index, float v) const {
  std::vector<uint8_t> p = {0xB9, 0x04, kind, 0x00, index, 0x88, 0, 0, 0, 0};
  writeFloatLE(&p[6], v);
  return reply(0x0309, p);
}

std::vector<std::vector<uint8_t>> MockDevice::handle(const uint8_t* framed, size_t len) {
  std::vector<std::vector<uint8_t>> out;
  std::vector<uint8_t> m;
  if (unframe(framed, len, m) != FrameError::Ok || m.size() < 5 || m[0] != 0xB9 || m[1] != 0x03) return out;

  if (m[2] == 0x00 && m[3] == 0x82 && m[4] == 0x04) {  // hello
    out.push_back(reply(0x0002, {0xB9, 0x02, 0x01, 0x0B}));
  } else if (m[2] == 0x00 && m[3] == 0x82 && m[4] == 0x06) {  // request state
    out.push_back(reply(0x0306, state_));
  } else if (m.size() >= 17 && m[2] == 0x81 && m[3] == 0x00 && m[4] == 0x03) {  // preset details
    out.push_back(reply(0x0304, buildDetails(m[15] % kNumPresets)));
  } else if (m.size() >= 11 && m[2] == 0x81 && m[3] == 0x06 && m[4] == 0x03) {  // set state
    const int before = activePreset();
    state_.assign(m.begin() + 11, m.end());
    out.push_back(reply(0x0306, state_));
    if (activePreset() != before) out.push_back(reply(0x0304, buildDetails(activePreset())));
  } else if (m.size() >= 21 && m[2] == 0x81 && m[3] == 0x09 && m[4] == 0x03) {  // set value
    const uint8_t kind = m[13], index = m[15];
    const float v = readFloatLE(&m[17]);
    if (kind == 2 && index < kNumParams) params_[activePreset()][index] = v;
    if (kind == 3) masterVolume_ = v;
    if (kind == 1) tempo_[activePreset()] = v;
  } else if (m[2] == 0x81 && m[3] == 0x0D && m[4] == 0x03) {  // request master volume
    out.push_back(buildParamChanged(0x03, 0x00, masterVolume_));
  }
  return out;
}

}  // namespace tonex
