#pragma once

// Preset parameters of the ToneX One, in the order the pedal sends them in a
// preset's parameter block (index = position = the index used to set it).
// Order and ranges per Builty/TonexOneController's tonex_params (Apache-2.0).

#include <cstdint>

#include "tonex/protocol.h"

namespace tonex {

enum Param : uint8_t {
  // Noise gate
  P_NG_POST, P_NG_ENABLE, P_NG_THRESHOLD, P_NG_RELEASE, P_NG_DEPTH,
  // Compressor
  P_COMP_POST, P_COMP_ENABLE, P_COMP_THRESHOLD, P_COMP_MAKEUP, P_COMP_ATTACK,
  // EQ
  P_EQ_POST, P_EQ_BASS, P_EQ_BASS_FREQ, P_EQ_MID, P_EQ_MID_Q, P_EQ_MID_FREQ, P_EQ_TREBLE, P_EQ_TREBLE_FREQ,
  // Amp model + cabinet
  P_AMP_ENABLE, P_AMP_SW1, P_AMP_GAIN, P_AMP_VOLUME, P_AMP_MIX, P_CAB_UNKNOWN, P_CAB_TYPE,
  P_VIR_MODEL, P_VIR_RESO, P_VIR_MIC1, P_VIR_MIC1_X, P_VIR_MIC1_Z, P_VIR_MIC2, P_VIR_MIC2_X, P_VIR_MIC2_Z,
  P_VIR_BLEND, P_AMP_PRESENCE, P_AMP_DEPTH,
  // Reverb
  P_RVB_POSITION, P_RVB_ENABLE, P_RVB_MODEL,
  P_RVB_S1_TIME, P_RVB_S1_PREDELAY, P_RVB_S1_COLOR, P_RVB_S1_MIX,
  P_RVB_S2_TIME, P_RVB_S2_PREDELAY, P_RVB_S2_COLOR, P_RVB_S2_MIX,
  P_RVB_S3_TIME, P_RVB_S3_PREDELAY, P_RVB_S3_COLOR, P_RVB_S3_MIX,
  P_RVB_S4_TIME, P_RVB_S4_PREDELAY, P_RVB_S4_COLOR, P_RVB_S4_MIX,
  P_RVB_ROOM_TIME, P_RVB_ROOM_PREDELAY, P_RVB_ROOM_COLOR, P_RVB_ROOM_MIX,
  P_RVB_PLATE_TIME, P_RVB_PLATE_PREDELAY, P_RVB_PLATE_COLOR, P_RVB_PLATE_MIX,
  // Modulation
  P_MOD_POST, P_MOD_ENABLE, P_MOD_MODEL,
  P_MOD_CH_SYNC, P_MOD_CH_TS, P_MOD_CH_RATE, P_MOD_CH_DEPTH, P_MOD_CH_LEVEL,
  P_MOD_TR_SYNC, P_MOD_TR_TS, P_MOD_TR_RATE, P_MOD_TR_SHAPE, P_MOD_TR_SPREAD, P_MOD_TR_LEVEL,
  P_MOD_PH_SYNC, P_MOD_PH_TS, P_MOD_PH_RATE, P_MOD_PH_DEPTH, P_MOD_PH_LEVEL,
  P_MOD_FL_SYNC, P_MOD_FL_TS, P_MOD_FL_RATE, P_MOD_FL_DEPTH, P_MOD_FL_FEEDBACK, P_MOD_FL_LEVEL,
  P_MOD_RO_SYNC, P_MOD_RO_TS, P_MOD_RO_SPEED, P_MOD_RO_RADIUS, P_MOD_RO_SPREAD, P_MOD_RO_LEVEL,
  // Delay
  P_DLY_POST, P_DLY_ENABLE, P_DLY_MODEL,
  P_DLY_DG_SYNC, P_DLY_DG_TS, P_DLY_DG_TIME, P_DLY_DG_FEEDBACK, P_DLY_DG_MODE, P_DLY_DG_MIX,
  P_DLY_TP_SYNC, P_DLY_TP_TS, P_DLY_TP_TIME, P_DLY_TP_FEEDBACK, P_DLY_TP_MODE, P_DLY_TP_MIX,
  P_COUNT
};
static_assert(P_COUNT == kNumParams, "parameter table out of step with the protocol");

// Values that live in the pedal's global state (or, for master volume and
// preset tempo, are set with their own messages), not in a preset.
enum Global : uint8_t {
  G_MASTER_VOLUME, G_INPUT_TRIM, G_BYPASS, G_CAB_SIM_BYPASS, G_TEMPO_SOURCE, G_BPM,
  G_TUNING_REF, G_DIRECT_MONITOR, G_COUNT
};

enum class Kind : uint8_t { Range, Switch, Select };

struct ParamDef {
  const char* label;  // shown in lists ("Threshold")
  float min, max, step;
  Kind kind;
  const char* unit;  // "dB", "ms", "%", "Hz", "" ...
  uint8_t decimals;
  const char* const* options;  // Switch: {off, on}; Select: one per value
  uint8_t optionCount;
};

const ParamDef& paramDef(int p);
const ParamDef& globalDef(int g);

// Formats a value as the UI shows it ("-64 dB", "Spring 2", "On").
void formatValue(const ParamDef& d, float v, char* out, int outLen);
float clampValue(const ParamDef& d, float v);
// Steps `v` by `detents` knob clicks (negative = down). Selects wrap,
// switches toggle, ranges clamp.
float stepValue(const ParamDef& d, float v, int detents);

// ------------------------------------------------------------- blocks ---

enum Block : uint8_t { B_GATE, B_COMP, B_EQ, B_AMP, B_CAB, B_MOD, B_DELAY, B_REVERB, B_COUNT };

struct BlockDef {
  const char* name;   // "Reverb"
  const char* tag;    // "RVB" (3-4 chars, for chips)
  uint32_t color;     // 0xRRGGBB accent
  int8_t enableParam; // -1 if the block can't be switched off
  int8_t modelParam;  // -1 if the block has no model choice
};

const BlockDef& blockDef(int b);

// Parameters shown for a block, given the current preset values (which
// model is selected decides which model's parameters are listed). Returns
// the count written to `out` (max 16).
int blockParams(int b, const float* values, uint8_t* out);

// One-line summary for the block row ("Spring 2  ·  Mix 25%").
void blockSummary(int b, const float* values, char* out, int outLen);
bool blockEnabled(int b, const float* values);

}  // namespace tonex
