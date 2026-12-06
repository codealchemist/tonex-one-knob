#include "tonex/params.h"

#include <cmath>
#include <cstdio>
#include <cstring>

namespace tonex {

namespace {

const char* const kOnOff[] = {"Off", "On"};
const char* const kPrePost[] = {"Pre", "Post"};
const char* const kPosAB[] = {"Pre", "Post"};
const char* const kReverbModels[] = {"Spring 1", "Spring 2", "Spring 3", "Spring 4", "Room", "Plate"};
const char* const kModModels[] = {"Chorus", "Tremolo", "Phaser", "Flanger", "Rotary"};
const char* const kDelayModels[] = {"Digital", "Tape"};
const char* const kCabTypes[] = {"Tone Model", "VIR", "Off"};
const char* const kMics[] = {"Mic 1", "Mic 2", "Mic 3"};
const char* const kDelayMode[] = {"Normal", "Ping-pong"};
const char* const kTempoSource[] = {"Global", "Preset"};
// The pedal's tempo-sync divisions (0..17). Their musical names aren't
// documented anywhere we could verify, so show the index rather than guess.
const char* const kDivs[] = {"Div 1",  "Div 2",  "Div 3",  "Div 4",  "Div 5",  "Div 6",
                             "Div 7",  "Div 8",  "Div 9",  "Div 10", "Div 11", "Div 12",
                             "Div 13", "Div 14", "Div 15", "Div 16", "Div 17", "Div 18"};

#define SW(label, opts) {label, 0, 1, 1, Kind::Switch, "", 0, opts, 2}
#define SEL(label, n, opts) {label, 0, (n) - 1, 1, Kind::Select, "", 0, opts, (n)}
#define RNG(label, lo, hi, st, unit, dec) {label, lo, hi, st, Kind::Range, unit, dec, nullptr, 0}

const ParamDef kParams[] = {
    // Noise gate
    SW("Position", kPrePost),
    SW("Power", kOnOff),
    RNG("Threshold", -100, 0, 1, "dB", 0),
    RNG("Release", 5, 500, 5, "ms", 0),
    RNG("Depth", -100, -20, 1, "dB", 0),
    // Compressor
    SW("Position", kPrePost),
    SW("Power", kOnOff),
    RNG("Threshold", -40, 0, 0.5f, "dB", 1),
    RNG("Make-up", -30, 10, 0.5f, "dB", 1),
    RNG("Attack", 1, 51, 1, "ms", 0),
    // EQ
    SW("Position", kPrePost),
    RNG("Bass", 0, 10, 0.1f, "", 1),
    RNG("Bass freq", 75, 600, 5, "Hz", 0),
    RNG("Mid", 0, 10, 0.1f, "", 1),
    RNG("Mid Q", 0.2f, 3.0f, 0.05f, "", 2),
    RNG("Mid freq", 150, 5000, 10, "Hz", 0),
    RNG("Treble", 0, 10, 0.1f, "", 1),
    RNG("Treble freq", 1000, 4000, 10, "Hz", 0),
    // Amp model
    SW("Amp", kOnOff),
    SW("SW1", kOnOff),  // never shown: switching it mutes the pedal
    RNG("Gain", 0, 10, 0.1f, "", 1),
    RNG("Volume", 0, 10, 0.1f, "", 1),
    RNG("Mix", 0, 100, 1, "%", 0),
    SW("Cab ?", kOnOff),  // never shown: unknown, always 1
    SEL("Cabinet", 3, kCabTypes),
    RNG("VIR model", 0, 10, 1, "", 0),
    RNG("Resonance", 0, 10, 0.1f, "", 1),
    SEL("Mic 1", 3, kMics),
    RNG("Mic 1 X", 0, 10, 0.1f, "", 1),
    RNG("Mic 1 Z", 0, 10, 0.1f, "", 1),
    SEL("Mic 2", 3, kMics),
    RNG("Mic 2 X", 0, 10, 0.1f, "", 1),
    RNG("Mic 2 Z", 0, 10, 0.1f, "", 1),
    RNG("Mic blend", -100, 100, 1, "", 0),
    RNG("Presence", 0, 10, 0.1f, "", 1),
    RNG("Depth", 0, 10, 0.1f, "", 1),
    // Reverb
    SW("Position", kPosAB),
    SW("Power", kOnOff),
    SEL("Model", 6, kReverbModels),
#define RVB_SET RNG("Time", 0, 10, 0.1f, "", 1), RNG("Pre-delay", 0, 500, 5, "ms", 0), \
                RNG("Color", -10, 10, 0.1f, "", 1), RNG("Mix", 0, 100, 1, "%", 0)
    RVB_SET, RVB_SET, RVB_SET, RVB_SET, RVB_SET, RVB_SET,
#undef RVB_SET
    // Modulation
    SW("Position", kPrePost),
    SW("Power", kOnOff),
    SEL("Model", 5, kModModels),
    SW("Sync", kOnOff), SEL("Division", 18, kDivs), RNG("Rate", 0.1f, 10, 0.1f, "Hz", 1),
    RNG("Depth", 0, 100, 1, "%", 0), RNG("Level", 0, 10, 0.1f, "", 1),
    SW("Sync", kOnOff), SEL("Division", 18, kDivs), RNG("Rate", 0.1f, 10, 0.1f, "Hz", 1),
    RNG("Shape", 0, 10, 0.1f, "", 1), RNG("Spread", 0, 100, 1, "%", 0), RNG("Level", 0, 10, 0.1f, "", 1),
    SW("Sync", kOnOff), SEL("Division", 18, kDivs), RNG("Rate", 0.1f, 10, 0.1f, "Hz", 1),
    RNG("Depth", 0, 100, 1, "%", 0), RNG("Level", 0, 10, 0.1f, "", 1),
    SW("Sync", kOnOff), SEL("Division", 18, kDivs), RNG("Rate", 0.1f, 10, 0.1f, "Hz", 1),
    RNG("Depth", 0, 100, 1, "%", 0), RNG("Feedback", 0, 100, 1, "%", 0), RNG("Level", 0, 10, 0.1f, "", 1),
    SW("Sync", kOnOff), SEL("Division", 18, kDivs), RNG("Speed", 0, 400, 1, "", 0),
    RNG("Radius", 0, 300, 1, "", 0), RNG("Spread", 0, 100, 1, "%", 0), RNG("Level", 0, 10, 0.1f, "", 1),
    // Delay
    SW("Position", kPrePost),
    SW("Power", kOnOff),
    SEL("Model", 2, kDelayModels),
    SW("Sync", kOnOff), SEL("Division", 18, kDivs), RNG("Time", 0, 1000, 5, "ms", 0),
    RNG("Feedback", 0, 100, 1, "%", 0), SW("Mode", kDelayMode), RNG("Mix", 0, 100, 1, "%", 0),
    SW("Sync", kOnOff), SEL("Division", 18, kDivs), RNG("Time", 0, 1000, 5, "ms", 0),
    RNG("Feedback", 0, 100, 1, "%", 0), SW("Mode", kDelayMode), RNG("Mix", 0, 100, 1, "%", 0),
};
static_assert(sizeof(kParams) / sizeof(kParams[0]) == P_COUNT, "kParams must have one entry per Param");

const ParamDef kGlobals[] = {
    RNG("Master volume", 0, 10, 0.1f, "", 1),
    RNG("Input trim", -15, 15, 0.5f, "dB", 1),
    SW("Bypass", kOnOff),
    SW("Cab sim bypass", kOnOff),
    SEL("Tempo source", 2, kTempoSource),
    RNG("Tempo", 40, 240, 1, "BPM", 0),
    RNG("Tuning ref", 415, 465, 1, "Hz", 0),
    SW("Direct monitor", kOnOff),
};
static_assert(sizeof(kGlobals) / sizeof(kGlobals[0]) == G_COUNT, "kGlobals must have one entry per Global");

#undef SW
#undef SEL
#undef RNG

const BlockDef kBlocks[] = {
    {"Noise Gate", "GATE", 0xB4C3D6, P_NG_ENABLE, -1},
    {"Compressor", "COMP", 0x2EE6D6, P_COMP_ENABLE, -1},
    {"EQ", "EQ", 0x6BEA7E, -1, -1},
    {"Amp", "AMP", 0xFF7A1A, P_AMP_ENABLE, -1},
    {"Cabinet", "CAB", 0xFFC233, -1, P_CAB_TYPE},
    {"Modulation", "MOD", 0xB57BFF, P_MOD_ENABLE, P_MOD_MODEL},
    {"Delay", "DLY", 0x29A8FF, P_DLY_ENABLE, P_DLY_MODEL},
    {"Reverb", "RVB", 0xFF5FA2, P_RVB_ENABLE, P_RVB_MODEL},
};

int modelIndex(const float* v, int param, int count) {
  int m = static_cast<int>(std::lround(v[param]));
  return (m < 0 || m >= count) ? 0 : m;
}

}  // namespace

const ParamDef& paramDef(int p) { return kParams[p]; }
const ParamDef& globalDef(int g) { return kGlobals[g]; }
const BlockDef& blockDef(int b) { return kBlocks[b]; }

float clampValue(const ParamDef& d, float v) {
  if (std::isnan(v)) return d.min;
  if (v < d.min) return d.min;
  if (v > d.max) return d.max;
  return v;
}

float stepValue(const ParamDef& d, float v, int detents) {
  switch (d.kind) {
    case Kind::Switch:
      return (detents == 0) ? v : (v >= 0.5f ? 0.0f : 1.0f);
    case Kind::Select: {
      const int n = d.optionCount ? d.optionCount : static_cast<int>(d.max - d.min + 1);
      int i = static_cast<int>(std::lround(v - d.min)) + detents;
      i %= n;
      if (i < 0) i += n;
      return d.min + i;
    }
    case Kind::Range:
    default: {
      float nv = v + detents * d.step;
      // Snap to the step grid so 0.1-steps don't drift into 4.9999.
      nv = std::round((nv - d.min) / d.step) * d.step + d.min;
      return clampValue(d, nv);
    }
  }
}

void formatValue(const ParamDef& d, float v, char* out, int outLen) {
  if ((d.kind == Kind::Switch || d.kind == Kind::Select) && d.options) {
    int i = static_cast<int>(std::lround(v - d.min));
    if (i < 0) i = 0;
    if (i >= d.optionCount) i = d.optionCount - 1;
    snprintf(out, outLen, "%s", d.options[i]);
    return;
  }
  if (d.unit && d.unit[0])
    snprintf(out, outLen, "%.*f %s", d.decimals, static_cast<double>(v), d.unit);
  else
    snprintf(out, outLen, "%.*f", d.decimals, static_cast<double>(v));
}

int blockParams(int b, const float* v, uint8_t* out) {
  int n = 0;
  auto add = [&](int p) { if (n < 16) out[n++] = static_cast<uint8_t>(p); };
  switch (b) {
    case B_GATE:
      for (int p : {P_NG_ENABLE, P_NG_THRESHOLD, P_NG_RELEASE, P_NG_DEPTH, P_NG_POST}) add(p);
      break;
    case B_COMP:
      for (int p : {P_COMP_ENABLE, P_COMP_THRESHOLD, P_COMP_MAKEUP, P_COMP_ATTACK, P_COMP_POST}) add(p);
      break;
    case B_EQ:
      for (int p : {P_EQ_BASS, P_EQ_MID, P_EQ_TREBLE, P_EQ_BASS_FREQ, P_EQ_MID_FREQ, P_EQ_MID_Q,
                    P_EQ_TREBLE_FREQ, P_EQ_POST})
        add(p);
      break;
    case B_AMP:
      for (int p : {P_AMP_ENABLE, P_AMP_GAIN, P_AMP_VOLUME, P_AMP_MIX, P_AMP_PRESENCE, P_AMP_DEPTH}) add(p);
      break;
    case B_CAB:
      add(P_CAB_TYPE);
      if (modelIndex(v, P_CAB_TYPE, 3) == 1)
        for (int p = P_VIR_MODEL; p <= P_VIR_BLEND; p++) add(p);
      break;
    case B_MOD: {
      add(P_MOD_ENABLE);
      add(P_MOD_MODEL);
      static const int first[] = {P_MOD_CH_SYNC, P_MOD_TR_SYNC, P_MOD_PH_SYNC, P_MOD_FL_SYNC, P_MOD_RO_SYNC};
      static const int last[] = {P_MOD_CH_LEVEL, P_MOD_TR_LEVEL, P_MOD_PH_LEVEL, P_MOD_FL_LEVEL, P_MOD_RO_LEVEL};
      const int m = modelIndex(v, P_MOD_MODEL, 5);
      const bool sync = v[first[m]] >= 0.5f;
      for (int p = first[m]; p <= last[m]; p++) {
        // With sync on, the division replaces the rate/speed; with it off
        // the division does nothing. Show only the one that applies.
        if (p == first[m] + 1 && !sync) continue;
        if (p == first[m] + 2 && sync) continue;
        add(p);
      }
      add(P_MOD_POST);
      break;
    }
    case B_DELAY: {
      add(P_DLY_ENABLE);
      add(P_DLY_MODEL);
      const int base = modelIndex(v, P_DLY_MODEL, 2) == 0 ? P_DLY_DG_SYNC : P_DLY_TP_SYNC;
      const bool sync = v[base] >= 0.5f;
      for (int p = base; p < base + 6; p++) {
        if (p == base + 1 && !sync) continue;
        if (p == base + 2 && sync) continue;
        add(p);
      }
      add(P_DLY_POST);
      break;
    }
    case B_REVERB: {
      add(P_RVB_ENABLE);
      add(P_RVB_MODEL);
      const int base = P_RVB_S1_TIME + 4 * modelIndex(v, P_RVB_MODEL, 6);
      for (int p = base; p < base + 4; p++) add(p);
      add(P_RVB_POSITION);
      break;
    }
  }
  return n;
}

bool blockEnabled(int b, const float* v) {
  const BlockDef& d = kBlocks[b];
  if (b == B_CAB) return modelIndex(v, P_CAB_TYPE, 3) != 2;
  if (d.enableParam < 0) return true;
  return v[d.enableParam] >= 0.5f;
}

void blockSummary(int b, const float* v, char* out, int outLen) {
  char a[24], c[24];
  switch (b) {
    case B_GATE:
      formatValue(kParams[P_NG_THRESHOLD], v[P_NG_THRESHOLD], a, sizeof a);
      snprintf(out, outLen, "%s", a);
      break;
    case B_COMP:
      formatValue(kParams[P_COMP_THRESHOLD], v[P_COMP_THRESHOLD], a, sizeof a);
      snprintf(out, outLen, "%s", a);
      break;
    case B_EQ:
      snprintf(out, outLen, "B %.1f  M %.1f  T %.1f", static_cast<double>(v[P_EQ_BASS]),
               static_cast<double>(v[P_EQ_MID]), static_cast<double>(v[P_EQ_TREBLE]));
      break;
    case B_AMP:
      snprintf(out, outLen, "Gain %.1f  Vol %.1f", static_cast<double>(v[P_AMP_GAIN]),
               static_cast<double>(v[P_AMP_VOLUME]));
      break;
    case B_CAB:
      formatValue(kParams[P_CAB_TYPE], v[P_CAB_TYPE], out, outLen);
      break;
    case B_MOD:
      formatValue(kParams[P_MOD_MODEL], v[P_MOD_MODEL], out, outLen);
      break;
    case B_DELAY: {
      formatValue(kParams[P_DLY_MODEL], v[P_DLY_MODEL], a, sizeof a);
      const int base = modelIndex(v, P_DLY_MODEL, 2) == 0 ? P_DLY_DG_SYNC : P_DLY_TP_SYNC;
      formatValue(kParams[base + 2], v[base + 2], c, sizeof c);
      snprintf(out, outLen, "%s  %s", a, c);
      break;
    }
    case B_REVERB: {
      formatValue(kParams[P_RVB_MODEL], v[P_RVB_MODEL], a, sizeof a);
      const int base = P_RVB_S1_TIME + 4 * modelIndex(v, P_RVB_MODEL, 6);
      formatValue(kParams[base + 3], v[base + 3], c, sizeof c);
      snprintf(out, outLen, "%s  Mix %s", a, c);
      break;
    }
    default:
      out[0] = 0;
  }
}

}  // namespace tonex
