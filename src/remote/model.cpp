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

void applyRange(const json::Value& d, Range& r) {
  r.min = d["min"].num(r.min);
  r.max = d["max"].num(r.max);
  r.step = d["step"].num(r.step);
  r.decimals = d["d"].integer(r.decimals);
}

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
    gM.volume = g[tonex::G_MASTER_VOLUME].num();
    gM.bypass = g[tonex::G_BYPASS].boolean();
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
    if (d.type == json::Value::Object) applyRange(d, gM.volumeRange);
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
  const Range r = gM.volumeRange;
  gM = Model();
  gM.volumeRange = r;
  gM.version++;
}

void activateSlot(int slot) { send("{\"cmd\":\"slot\",\"slot\":%d}", slot); }

void loadPreset(int slot, int preset) { send("{\"cmd\":\"load\",\"slot\":%d,\"preset\":%d}", slot, preset); }

void setVolume(float v) {
  const Range& r = gM.volumeRange;
  v = std::min(r.max, std::max(r.min, std::round(v / r.step) * r.step));
  gM.volume = v;  // shown at once; the hub's state confirms it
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
