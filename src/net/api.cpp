#include "net/api.h"

#include <Arduino.h>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "settings.h"
#include "tonex/client.h"
#include "tonex/params.h"
#include "ui/theme.h"
#include "version.h"

using namespace tonex;

namespace api {
namespace {

bool gSim = false;
std::string (*gPairJson)() = nullptr;
bool (*gPairCmd)(const char*, const char*, bool, std::string&) = nullptr;

// ------------------------------------------------------------ JSON output --

class Json {
 public:
  Json& raw(const char* s) {
    s_ += s;
    return *this;
  }
  Json& str(const char* s) {
    s_ += '"';
    for (; *s; s++) {
      const unsigned char ch = static_cast<unsigned char>(*s);
      if (ch == '"' || ch == '\\') {
        s_ += '\\';
        s_ += static_cast<char>(ch);
      } else if (ch < 0x20) {
        char b[8];
        snprintf(b, sizeof b, "\\u%04x", ch);
        s_ += b;
      } else {
        s_ += static_cast<char>(ch);
      }
    }
    s_ += '"';
    return *this;
  }
  Json& num(double v) {
    if (!std::isfinite(v)) v = 0;
    char b[24];
    snprintf(b, sizeof b, "%.6g", v);
    s_ += b;
    return *this;
  }
  Json& boolean(bool b) { return raw(b ? "true" : "false"); }
  Json& key(const char* k) {
    comma();
    str(k);
    s_ += ':';
    after_key_ = true;  // the value follows without a comma
    return *this;
  }
  Json& open(char c) {
    comma();
    s_ += c;
    first_ = true;
    return *this;
  }
  Json& close(char c) {
    s_ += c;
    first_ = false;
    return *this;
  }
  // Comma handling: call before every value/key except right after a key.
  Json& comma() {
    if (after_key_) {
      after_key_ = false;
      first_ = false;
      return *this;
    }
    if (!first_) s_ += ',';
    first_ = false;
    return *this;
  }
  Json& v(double x) { comma(); return num(x); }
  Json& v(const char* x) { comma(); return str(x); }
  Json& vb(bool x) { comma(); return boolean(x); }
  Json& color(uint32_t rgb) {
    char b[10];
    snprintf(b, sizeof b, "#%06lx", static_cast<unsigned long>(rgb & 0xFFFFFF));
    return v(b);
  }
  std::string take() { return std::move(s_); }

 private:
  std::string s_;
  bool first_ = true;
  bool after_key_ = false;
};

void writeDef(Json& j, const ParamDef& d) {
  j.open('{');
  j.key("n").v(d.label);
  j.key("min").v(d.min);
  j.key("max").v(d.max);
  j.key("step").v(d.step);
  j.key("k").v(static_cast<double>(static_cast<int>(d.kind)));
  j.key("u").v(d.unit ? d.unit : "");
  j.key("d").v(d.decimals);
  if (d.options && d.optionCount) {
    j.key("o").open('[');
    for (int i = 0; i < d.optionCount; i++) j.v(d.options[i]);
    j.close(']');
  }
  j.close('}');
}

float globalOf(const Model& m, int g) {
  const StateFields& s = m.state;
  switch (g) {
    case G_MASTER_VOLUME: return m.masterVolume;
    case G_INPUT_TRIM: return s.inputTrim;
    case G_BYPASS: return s.bypass ? 1 : 0;
    case G_CAB_SIM_BYPASS: return s.cabSimBypass ? 1 : 0;
    case G_TEMPO_SOURCE: return s.tempoSource;
    case G_BPM: return s.tempoSource ? m.presetTempo : s.bpm;
    case G_TUNING_REF: return s.tuningRef;
    case G_DIRECT_MONITOR: return s.directMonitor ? 1 : 0;
  }
  return 0;
}

// ------------------------------------------------------------- JSON input --
// Commands are small flat objects; these find a key at the top level well
// enough for that, and never read past `end`.

const char* findKey(const char* p, const char* end, const char* key) {
  const size_t kl = strlen(key);
  for (; p + kl + 2 < end; p++) {
    if (*p == '"' && memcmp(p + 1, key, kl) == 0 && p[kl + 1] == '"') {
      const char* q = p + kl + 2;
      while (q < end && (*q == ' ' || *q == '\t')) q++;
      if (q < end && *q == ':') {
        q++;
        while (q < end && (*q == ' ' || *q == '\t')) q++;
        return q < end ? q : nullptr;
      }
    }
  }
  return nullptr;
}

bool getStr(const char* m, const char* end, const char* key, char* out, size_t outLen) {
  const char* p = findKey(m, end, key);
  if (!p || *p != '"') return false;
  p++;
  size_t n = 0;
  while (p < end && *p != '"' && n + 1 < outLen) out[n++] = *p++;
  out[n] = 0;
  return p < end && *p == '"';
}

bool getNum(const char* m, const char* end, const char* key, double& out) {
  const char* p = findKey(m, end, key);
  if (!p) return false;
  char b[32];
  size_t n = 0;
  while (p < end && n + 1 < sizeof b && (isdigit(static_cast<unsigned char>(*p)) || strchr("+-.eE", *p))) b[n++] = *p++;
  b[n] = 0;
  if (!n) return false;
  char* e = nullptr;
  out = strtod(b, &e);
  return e && *e == 0 && std::isfinite(out);
}

std::string error(const char* msg) {
  Json j;
  j.open('{').key("type").v("error").key("msg").v(msg).close('}');
  return j.take();
}

}  // namespace

void setSimulator(bool sim) { gSim = sim; }

const char* (*gLinkStatus)() = nullptr;
void setLinkStatus(const char* (*status)()) { gLinkStatus = status; }
const char* linkStatus() { return gLinkStatus ? gLinkStatus() : ""; }
void setPairing(std::string (*json)(), bool (*command)(const char*, const char*, bool, std::string&)) {
  gPairJson = json;
  gPairCmd = command;
}

std::string meta() {
  Json j;
  j.open('{');
  j.key("type").v("meta");
  j.key("fw").v(FW_VERSION);
  j.key("params").open('[');
  for (int p = 0; p < P_COUNT; p++) writeDef(j, paramDef(p));
  j.close(']');
  j.key("globals").open('[');
  for (int g = 0; g < G_COUNT; g++) writeDef(j, globalDef(g));
  j.close(']');
  j.key("blocks").open('[');
  for (int b = 0; b < B_COUNT; b++) {
    const BlockDef& d = blockDef(b);
    j.open('{');
    j.key("name").v(d.name);
    j.key("tag").v(d.tag);
    j.key("color").color(d.color);
    j.key("en").v(d.enableParam);
    j.key("model").v(d.modelParam);
    j.close('}');
  }
  j.close(']');
  j.close('}');
  return j.take();
}

std::string state(const Model& m) {
  Json j;
  j.open('{');
  j.key("type").v("state");
  j.key("v").v(m.version);
  j.key("phase").v(phaseName(m.phase));
  j.key("ready").vb(m.ready());
  j.key("sim").vb(gSim);
  // How far the pedal link got, for the app's status and diagnostics.
  j.key("link").open('{');
  j.key("usb").v(linkStatus());
  j.key("names").v(m.namesLoaded);
  j.key("rx").v(m.framesRx);
  j.key("err").v(m.frameErrors);
  j.key("unk").v(m.unknownMsgs);
  j.key("up").v(millis() / 1000);
  j.close('}');
  j.key("names").open('[');
  for (int i = 0; i < kNumPresets; i++) j.v(m.nameKnown[i] ? m.names[i] : "");
  j.close(']');
  j.key("colors").open('[');
  for (int i = 0; i < kNumPresets; i++) {
    uint32_t c = 0;
    if (m.state.colorsValid) c = theme::presetDisplayColor(m.state.colors[i]);
    j.color(c);
  }
  j.close(']');
  if (m.haveState) {
    j.key("slots").open('[');
    for (int s = 0; s < 3; s++) j.v(m.state.slotPreset[s]);
    j.close(']');
    j.key("current").v(static_cast<int>(m.state.currentSlot));
    j.key("stomp").vb(m.state.stompMode);
    j.key("globals").open('[');
    for (int g = 0; g < G_COUNT; g++) j.v(globalOf(m, g));
    j.close(']');
  }
  if (gPairJson) {
    j.key("pair");
    j.comma().raw(gPairJson().c_str());
  }
  const bool params = m.ready() && m.haveParams && m.paramsPreset == m.activePreset();
  if (params) {
    j.key("preset").v(m.paramsPreset);
    j.key("params").open('[');
    for (int p = 0; p < P_COUNT; p++) j.v(m.params[p]);
    j.close(']');
    // What the device shows per block for the current values: the phone
    // lists the same parameters (they depend on model and sync settings).
    j.key("blocks").open('[');
    for (int b = 0; b < B_COUNT; b++) {
      uint8_t ids[16];
      const int n = blockParams(b, m.params, ids);
      char sum[64];
      blockSummary(b, m.params, sum, sizeof sum);
      j.open('{');
      j.key("on").vb(blockEnabled(b, m.params));
      j.key("sum").v(sum);
      j.key("p").open('[');
      for (int i = 0; i < n; i++) j.v(ids[i]);
      j.close(']');
      j.close('}');
    }
    j.close(']');
  }
  j.close('}');
  return j.take();
}

void handle(const char* msg, size_t len, Client& c, std::vector<std::string>& out) {
  const char* end = msg + len;
  char cmd[16];
  if (!getStr(msg, end, "cmd", cmd, sizeof cmd)) {
    out.push_back(error("bad message"));
    return;
  }
  if (strcmp(cmd, "hello") == 0) {
    char pin[12] = "";
    getStr(msg, end, "pin", pin, sizeof pin);
    if (!c.authed) {
      // A few tries, then the connection is useless: a 6-digit PIN can't
      // be brute-forced one WebSocket at a time.
      if (c.badPins >= 5 || strcmp(pin, settings().pin) != 0) {
        c.badPins++;
        out.push_back(error(c.badPins > 5 ? "too many attempts" : "wrong PIN"));
        return;
      }
      c.authed = true;
    }
    Json j;
    j.open('{').key("type").v("hello").key("fw").v(FW_VERSION).key("sim").vb(gSim).close('}');
    out.push_back(j.take());
    out.push_back(meta());
    tonex::Model m;
    client::snapshot(m, ~0u);
    out.push_back(state(m));
    return;
  }
  if (!c.authed) {
    out.push_back(error("send hello with the PIN first"));
    return;
  }
  double id = 0, value = 0, slot = 0, preset = 0;
  if (strcmp(cmd, "meta") == 0) {
    out.push_back(meta());
  } else if (strcmp(cmd, "state") == 0) {
    tonex::Model m;
    client::snapshot(m, ~0u);
    out.push_back(state(m));
  } else if (strcmp(cmd, "param") == 0) {
    if (!getNum(msg, end, "id", id) || !getNum(msg, end, "value", value) || id < 0 || id >= P_COUNT) {
      out.push_back(error("param needs id 0..108 and value"));
      return;
    }
    const int p = static_cast<int>(id);
    client::setParam(p, clampValue(paramDef(p), static_cast<float>(value)));
  } else if (strcmp(cmd, "global") == 0) {
    if (!getNum(msg, end, "id", id) || !getNum(msg, end, "value", value) || id < 0 || id >= G_COUNT) {
      out.push_back(error("global needs id and value"));
      return;
    }
    const int g = static_cast<int>(id);
    client::setGlobal(g, clampValue(globalDef(g), static_cast<float>(value)));
  } else if (strcmp(cmd, "slot") == 0) {
    if (!getNum(msg, end, "slot", slot) || slot < 0 || slot > 2) {
      out.push_back(error("slot needs 0..2"));
      return;
    }
    client::activateSlot(static_cast<Slot>(static_cast<int>(slot)));
  } else if (strcmp(cmd, "load") == 0) {
    if (!getNum(msg, end, "slot", slot) || !getNum(msg, end, "preset", preset) || slot < 0 || slot > 2 ||
        preset < 0 || preset >= kNumPresets) {
      out.push_back(error("load needs slot 0..2 and preset 0..19"));
      return;
    }
    client::loadPreset(static_cast<Slot>(static_cast<int>(slot)), static_cast<int>(preset));
  } else if (strcmp(cmd, "resync") == 0) {
    client::resync();
  } else if (strcmp(cmd, "pair") == 0) {
    char action[12] = "", addr[24] = "";
    getStr(msg, end, "action", action, sizeof action);
    getStr(msg, end, "addr", addr, sizeof addr);
    const bool random = std::string(msg, len).find("\"random\":true") != std::string::npos;
    std::string err;
    if (!gPairCmd) {
      out.push_back(error("Bluetooth is off"));
    } else if (!gPairCmd(action, addr, random, err)) {
      out.push_back(error(err.c_str()));
    } else {
      tonex::Model m;  // the new window or list, to the one that asked at once
      client::snapshot(m, ~0u);
      out.push_back(state(m));
    }
  } else {
    out.push_back(error("unknown cmd"));
  }
}

}  // namespace api
