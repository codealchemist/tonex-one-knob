#include "remote/model.h"

#include <Arduino.h>

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstring>
#include <cstdio>
#include <cstdlib>

#include "log.h"
#include "remote/json.h"
#include "remote/link.h"
#include "tonex/params.h"

namespace remote {
namespace {

Model gM;

uint32_t parseColor(const char* s) {
  if (*s != '#') return 0;
  return static_cast<uint32_t>(strtoul(s + 1, nullptr, 16)) & 0xFFFFFF;
}

void applyDef(const json::Value& d, Def& r) {
  r.name = d["n"].str();
  r.unit = d["u"].str();
  r.min = d["min"].num(r.min);
  r.max = d["max"].num(r.max);
  r.step = d["step"].num(r.step);
  r.kind = static_cast<Kind>(std::min(2, std::max(0, d["k"].integer())));
  r.decimals = d["d"].integer(r.decimals);
  r.options.clear();
  for (size_t i = 0; i < d["o"].size(); i++) r.options.push_back(d["o"][i].str());
}

// Values the user is moving here: an incoming state doesn't overwrite them
// until they've been still for a moment (the hub's echo lags behind).
constexpr uint32_t kHoldMs = 1200;
uint32_t gHoldVolume = 0;
std::vector<uint32_t> gHold;  // per parameter id: millis() until which to keep ours

bool held(uint32_t until) { return until && static_cast<int32_t>(millis() - until) < 0; }

void applyState(const json::Value& v) {
  gM.haveState = true;
  gM.phase = v["phase"].str();
  gM.ready = v["ready"].boolean();
  gM.sim = v["sim"].boolean(gM.sim);
  gM.usb = v["link"]["usb"].str();
  for (int i = 0; i < kPresets; i++) {
    gM.names[i] = v["names"][i].str();
    gM.colors[i] = parseColor(v["colors"][i].str("#000000"));
  }
  gM.haveSlots = v.has("slots");
  if (gM.haveSlots) {
    for (int s = 0; s < 3; s++) gM.slots[s] = std::min(kPresets - 1, std::max(0, v["slots"][s].integer(s)));
    gM.current = std::min(2, std::max(0, v["current"].integer()));
  }
  const json::Value& g = v["globals"];
  if (g.size() > tonex::G_BYPASS) {
    if (!held(gHoldVolume)) gM.volume = g[tonex::G_MASTER_VOLUME].num();
    gM.bypass = g[tonex::G_BYPASS].boolean();
  }
  const json::Value& vals = v["params"];
  gM.haveParams = vals.size() > 0;
  if (gM.haveParams) {
    const bool samePreset = gM.paramsPreset == v["preset"].integer(-1);
    gM.paramsPreset = v["preset"].integer(-1);
    gM.values.resize(vals.size());
    gHold.resize(vals.size());
    for (size_t i = 0; i < vals.size(); i++)
      if (!samePreset || !held(gHold[i])) gM.values[i] = vals[i].num();
    const json::Value& bs = v["blocks"];
    gM.blockStates.resize(bs.size());
    for (size_t b = 0; b < bs.size(); b++) {
      BlockState& st = gM.blockStates[b];
      st.on = bs[b]["on"].boolean();
      st.sum = bs[b]["sum"].str();
      st.p.clear();
      for (size_t i = 0; i < bs[b]["p"].size(); i++) st.p.push_back(bs[b]["p"][i].integer());
    }
  } else {
    gM.paramsPreset = -1;
  }
  const json::Value& p = v["pair"];
  gM.pairKnown = p.type == json::Value::Object;
  if (gM.pairKnown) {
    gM.pairFixed = p["fixed"].boolean();
    gM.pairMode = p["mode"].str();
    gM.pairLast = p["last"].str();
    gM.pairLeft = p["left"].integer();
    gM.pairFails = p["fails"].integer();
    gM.pairMax = p["max"].integer(3);
    gM.pairAt = millis();
    gM.bonds.clear();
    for (size_t i = 0; i < p["bonds"].size(); i++) {
      const json::Value& b = p["bonds"][i];
      gM.bonds.push_back({b["addr"].str(), b["random"].boolean(), b["on"].boolean()});
    }
  }
}

void send(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
void send(const char* fmt, ...) {
  char buf[128];
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(buf, sizeof buf, fmt, ap);
  va_end(ap);
  hublink::send(buf);
}

}  // namespace

const Model& model() { return gM; }

void apply(const std::string& msg) {
  json::Value v;
  if (!json::parse(msg.data(), msg.size(), v)) {
    logf("Model", "unreadable message (%u bytes)", static_cast<unsigned>(msg.size()));
    return;
  }
  const char* type = v["type"].str();
  if (strcmp(type, "hello") == 0) {
    gM.haveHello = true;
    gM.fw = v["fw"].str();
    gM.sim = v["sim"].boolean();
  } else if (strcmp(type, "meta") == 0) {
    const json::Value& d = v["globals"][tonex::G_MASTER_VOLUME];
    if (d.type == json::Value::Object) applyDef(d, gM.volumeRange);
    const json::Value& ps = v["params"];
    gM.defs.resize(ps.size());
    for (size_t i = 0; i < ps.size(); i++) applyDef(ps[i], gM.defs[i]);
    const json::Value& bs = v["blocks"];
    gM.blocks.resize(bs.size());
    for (size_t b = 0; b < bs.size(); b++) {
      BlockDef& d2 = gM.blocks[b];
      d2.name = bs[b]["name"].str();
      d2.tag = bs[b]["tag"].str();
      d2.color = parseColor(bs[b]["color"].str("#000000"));
      d2.en = bs[b]["en"].integer(-1);
      d2.model = bs[b]["model"].integer(-1);
    }
  } else if (strcmp(type, "state") == 0) {
    applyState(v);
  } else if (strcmp(type, "error") == 0) {
    logf("Model", "hub: %s", v["msg"].str());
    gM.error = v["msg"].str();
    gM.errorSeq++;
  } else {
    return;
  }
  gM.version++;
}

void reset() {
  // The control list is the same on the next connection: keep it.
  Model fresh;
  fresh.volumeRange = gM.volumeRange;
  fresh.defs = std::move(gM.defs);
  fresh.blocks = std::move(gM.blocks);
  gM = std::move(fresh);
  gM.version++;
}

void activateSlot(int slot) { send("{\"cmd\":\"slot\",\"slot\":%d}", slot); }

void loadPreset(int slot, int preset) { send("{\"cmd\":\"load\",\"slot\":%d,\"preset\":%d}", slot, preset); }

float Def::snap(float v) const {
  if (step > 0) v = std::round((v - min) / step) * step + min;
  return std::min(max, std::max(min, v));
}

std::string Def::format(float v) const {
  if ((kind == Kind::Switch || kind == Kind::Select) && !options.empty()) {
    const int i = std::min(static_cast<int>(options.size()) - 1, std::max(0, static_cast<int>(std::lround(v - min))));
    return options[i];
  }
  char b[32];
  snprintf(b, sizeof b, "%.*f%s%s", decimals, v, unit.empty() ? "" : " ", unit.c_str());
  return b;
}

void setParam(int id, float v) {
  if (id < 0 || id >= static_cast<int>(gM.values.size()) || id >= static_cast<int>(gM.defs.size())) return;
  v = gM.defs[id].snap(v);
  gM.values[id] = v;  // shown at once; the hub's state confirms it
  gHold.resize(gM.values.size());
  gHold[id] = millis() + kHoldMs;
  if (!gHold[id]) gHold[id] = 1;
  gM.version++;
  send("{\"cmd\":\"param\",\"id\":%d,\"value\":%.4f}", id, v);
}

void setVolume(float v) {
  v = gM.volumeRange.snap(v);
  gM.volume = v;  // shown at once; the hub's state confirms it
  gHoldVolume = millis() + kHoldMs;
  if (!gHoldVolume) gHoldVolume = 1;
  gM.version++;
  send("{\"cmd\":\"global\",\"id\":%d,\"value\":%.3f}", tonex::G_MASTER_VOLUME, v);
}

void setBypass(bool on) {
  gM.bypass = on;
  gM.version++;
  send("{\"cmd\":\"global\",\"id\":%d,\"value\":%d}", tonex::G_BYPASS, on ? 1 : 0);
}

void pairOpen() { send("{\"cmd\":\"pair\",\"action\":\"open\"}"); }
void pairStop() { send("{\"cmd\":\"pair\",\"action\":\"stop\"}"); }
void askState() { send("{\"cmd\":\"state\"}"); }

}  // namespace remote
