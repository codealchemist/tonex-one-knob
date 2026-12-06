#include "tonex/session.h"

#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>

namespace tonex {

namespace {
constexpr uint32_t kReplyTimeoutMs = 1500;
constexpr int kMaxRetries = 3;
constexpr uint32_t kDetailsGraceMs = 150;
}  // namespace

const char* phaseName(Phase p) {
  switch (p) {
    case Phase::Disconnected: return "disconnected";
    case Phase::Hello: return "hello";
    case Phase::State: return "state";
    case Phase::Names: return "names";
    case Phase::Details: return "details";
    case Phase::Ready: return "ready";
  }
  return "?";
}

void Session::log(const char* fmt, ...) {
  if (!log_) return;
  char buf[160];
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(buf, sizeof buf, fmt, ap);
  va_end(ap);
  log_(buf);
}

void Session::request(const std::vector<uint8_t>& payload, uint32_t now, bool expectReply) {
  const std::vector<uint8_t> f = frame(payload);
  if (!send_(f)) log("send failed (%u bytes)", static_cast<unsigned>(f.size()));
  if (expectReply) {
    lastRequest_ = payload;
    awaiting_ = true;
    sentAtMs_ = now;
  }
}

void Session::onConnected(uint32_t now) {
  m_ = Model{};
  deframer_.reset();
  blob_.clear();
  std::memset(paramDirty_, 0, sizeof paramDirty_);
  anyParamDirty_ = stateDirty_ = volumeDirty_ = tempoDirty_ = false;
  editedSinceBoot_ = false;
  detailsWantedFor_ = -1;
  retries_ = 0;
  m_.phase = Phase::Hello;
  log("connected: hello");
  request(buildHello(), now);
  changed();
}

void Session::onDisconnected() {
  m_.phase = Phase::Disconnected;
  awaiting_ = false;
  log("disconnected");
  changed();
}

void Session::resync(uint32_t now) {
  if (m_.phase == Phase::Disconnected) return;
  onConnected(now);
}

void Session::onBytes(const uint8_t* data, size_t len, uint32_t now) {
  deframer_.feed(data, len, [&](const uint8_t* f, size_t n) { handleFrame(f, n, now); });
}

void Session::handleFrame(const uint8_t* f, size_t len, uint32_t now) {
  std::vector<uint8_t> msg;
  const FrameError e = unframe(f, len, msg);
  if (e != FrameError::Ok) {
    m_.frameErrors++;
    log("bad frame (%d), %u bytes", static_cast<int>(e), static_cast<unsigned>(len));
    return;
  }
  m_.framesRx++;
  handleMessage(msg, now);
}

void Session::handleMessage(const std::vector<uint8_t>& msg, uint32_t now) {
  Header h;
  if (!parseHeader(msg, h)) {
    m_.unknownMsgs++;
    log("unparsed message, %u bytes", static_cast<unsigned>(msg.size()));
    return;
  }
  const uint8_t* payload = msg.data() + h.payloadOffset;
  const size_t plen = msg.size() - h.payloadOffset;

  switch (h.type) {
    case MsgType::Hello:
      if (m_.phase == Phase::Hello) {
        awaiting_ = false;
        m_.phase = Phase::State;
        log("hello ok: requesting state");
        request(buildRequestState(), now);
        changed();
      }
      break;

    case MsgType::State: {
      StateFields s = m_.state;
      if (!parseState(payload, plen, s)) {
        log("state too short (%u)", static_cast<unsigned>(plen));
        break;
      }
      const int prevActive = m_.haveState ? m_.activePreset() : -1;
      blob_.assign(payload, payload + plen);
      // An echo of our own write can arrive after newer local edits; keep
      // what the user has dialled in, and write it back over the blob.
      if (stateDirty_ || (editedSinceBoot_ && now - lastLocalStateEditMs_ < kEchoGuardMs)) {
        const bool cv = s.colorsValid;
        uint8_t colors[kNumPresets][3];
        std::memcpy(colors, s.colors, sizeof colors);
        s = m_.state;
        s.colorsValid = cv;
        std::memcpy(s.colors, colors, sizeof colors);
        writeState(blob_, s);
      }
      m_.state = s;
      m_.haveState = true;
      if (m_.state.tempoSource == 0) m_.presetTempo = m_.state.bpm;
      if (m_.phase == Phase::State) {
        awaiting_ = false;
        m_.phase = Phase::Names;
        m_.namesLoaded = 0;
        log("state ok (%u bytes): loading preset names", static_cast<unsigned>(plen));
        request(buildRequestPresetDetails(0), now);
      } else if (m_.phase == Phase::Ready && m_.activePreset() != prevActive) {
        // The pedal usually sends the new preset's details by itself; ask
        // only if they haven't come shortly after.
        detailsWantedFor_ = m_.activePreset();
        detailsDueMs_ = now + kDetailsGraceMs;
        m_.haveParams = false;
      }
      changed();
      break;
    }

    case MsgType::PresetDetails: {
      PresetDetails d;
      parsePresetDetails(payload, plen, d);
      if (m_.phase == Phase::Names) {
        awaiting_ = false;
        const int i = m_.namesLoaded;
        if (d.hasName && i < kNumPresets) {
          std::snprintf(m_.names[i], sizeof m_.names[i], "%s", d.name);
          m_.nameKnown[i] = true;
        }
        m_.namesLoaded++;
        if (m_.namesLoaded < kNumPresets) {
          request(buildRequestPresetDetails(static_cast<uint8_t>(m_.namesLoaded)), now);
        } else {
          m_.phase = Phase::Details;
          log("names ok: loading active preset %d", m_.activePreset());
          request(buildRequestPresetDetails(static_cast<uint8_t>(m_.activePreset())), now);
        }
        changed();
        break;
      }
      // Details of the active preset (that's the only one we ask for after
      // the names, and the pedal pushes the active one on a change).
      const int active = m_.activePreset();
      if (d.hasName) {
        std::snprintf(m_.names[active], sizeof m_.names[active], "%s", d.name);
        m_.nameKnown[active] = true;
      }
      if (d.hasParams) {
        const bool guard = anyParamDirty_ || (m_.paramsPreset == active && editedSinceBoot_ &&
                                              now - lastLocalParamEditMs_ < kEchoGuardMs);
        if (!guard) std::memcpy(m_.params, d.params, sizeof m_.params);
        m_.haveParams = true;
        m_.paramsPreset = active;
      }
      if (d.hasTempo && m_.state.tempoSource != 0) m_.presetTempo = d.presetTempo;
      detailsWantedFor_ = -1;
      if (m_.phase == Phase::Details) {
        awaiting_ = false;
        m_.phase = Phase::Ready;
        log("ready");
        request(buildRequestMasterVolume(), now, false);
      }
      changed();
      break;
    }

    case MsgType::ParamChanged: {
      ParamChange c;
      if (!parseParamChanged(payload, plen, c)) break;
      if (c.hasMasterVolume && !volumeDirty_) {
        m_.masterVolume = c.masterVolume;
        m_.haveMasterVolume = true;
      }
      if (c.hasPresetTempo && !tempoDirty_) m_.presetTempo = c.presetTempo;
      if (c.hasParam && !paramDirty_[c.paramIndex]) m_.params[c.paramIndex] = c.paramValue;
      changed();
      break;
    }

    case MsgType::PresetFull:
      break;
    case MsgType::Unknown:
    default:
      m_.unknownMsgs++;
      log("unknown message type 0x%04X", h.rawType);
      break;
  }
}

void Session::sendState(uint32_t now) {
  if (blob_.empty()) return;
  writeState(blob_, m_.state);
  request(buildSetState(blob_), now, false);
}

void Session::tick(uint32_t now) {
  if (m_.phase == Phase::Disconnected) return;

  if (awaiting_ && now - sentAtMs_ > kReplyTimeoutMs) {
    if (++retries_ > kMaxRetries) {
      log("no reply in %s phase: restarting handshake", phaseName(m_.phase));
      onConnected(now);
      return;
    }
    log("timeout in %s phase, retry %d", phaseName(m_.phase), retries_);
    request(lastRequest_, now);
  }

  if (m_.phase != Phase::Ready) return;

  if (detailsWantedFor_ >= 0 && static_cast<int32_t>(now - detailsDueMs_) >= 0) {
    request(buildRequestPresetDetails(static_cast<uint8_t>(detailsWantedFor_)), now, false);
    detailsDueMs_ = now + kReplyTimeoutMs;  // ask again later if still nothing
  }

  if (now - lastSendMs_ < kSendIntervalMs) return;
  bool sent = false;
  if (stateDirty_) {
    stateDirty_ = false;
    sendState(now);
    sent = true;
  }
  if (volumeDirty_) {
    volumeDirty_ = false;
    request(buildSetMasterVolume(m_.masterVolume), now, false);
    sent = true;
  }
  if (tempoDirty_) {
    tempoDirty_ = false;
    request(buildSetPresetTempo(m_.presetTempo), now, false);
    sent = true;
  }
  if (anyParamDirty_) {
    anyParamDirty_ = false;
    for (int p = 0; p < kNumParams; p++) {
      if (!paramDirty_[p]) continue;
      paramDirty_[p] = false;
      request(buildSetParam(static_cast<uint8_t>(p), m_.params[p]), now, false);
      sent = true;
    }
  }
  if (sent) lastSendMs_ = now;
}

void Session::setParam(int p, float value, uint32_t now) {
  if (p < 0 || p >= kNumParams || !m_.ready()) return;
  m_.params[p] = clampValue(paramDef(p), value);
  paramDirty_[p] = true;
  anyParamDirty_ = true;
  lastLocalParamEditMs_ = now;
  editedSinceBoot_ = true;
  changed();
}

float Session::globalValue(int g) const {
  const StateFields& s = m_.state;
  switch (g) {
    case G_MASTER_VOLUME: return m_.masterVolume;
    case G_INPUT_TRIM: return s.inputTrim;
    case G_BYPASS: return s.bypass ? 1 : 0;
    case G_CAB_SIM_BYPASS: return s.cabSimBypass ? 1 : 0;
    case G_TEMPO_SOURCE: return s.tempoSource;
    case G_BPM: return s.tempoSource ? m_.presetTempo : s.bpm;
    case G_TUNING_REF: return s.tuningRef;
    case G_DIRECT_MONITOR: return s.directMonitor ? 1 : 0;
    default: return 0;
  }
}

void Session::setGlobal(int g, float value, uint32_t now) {
  if (!m_.ready()) return;
  value = clampValue(globalDef(g), value);
  StateFields& s = m_.state;
  bool state = true;
  switch (g) {
    case G_MASTER_VOLUME: m_.masterVolume = value; volumeDirty_ = true; state = false; break;
    case G_INPUT_TRIM: s.inputTrim = value; break;
    case G_BYPASS: s.bypass = value >= 0.5f; break;
    case G_CAB_SIM_BYPASS: s.cabSimBypass = value >= 0.5f; break;
    case G_TEMPO_SOURCE: s.tempoSource = static_cast<uint8_t>(std::lround(value)); break;
    case G_BPM:
      if (s.tempoSource) {
        m_.presetTempo = value;
        tempoDirty_ = true;
        state = false;
      } else {
        s.bpm = value;
      }
      break;
    case G_TUNING_REF: s.tuningRef = static_cast<uint16_t>(std::lround(value)); break;
    case G_DIRECT_MONITOR: s.directMonitor = value >= 0.5f; break;
    default: return;
  }
  if (state) {
    stateDirty_ = true;
    lastLocalStateEditMs_ = now;
    editedSinceBoot_ = true;
  }
  changed();
}

void Session::activateSlot(Slot slot, uint32_t now) {
  if (!m_.ready()) return;
  StateFields& s = m_.state;
  s.currentSlot = slot;
  // A/B mode plays slots A and B; stomp mode plays slot C.
  s.stompMode = (slot == Slot::C);
  stateDirty_ = true;
  lastLocalStateEditMs_ = now;
  editedSinceBoot_ = true;
  if (m_.paramsPreset != m_.activePreset()) {
    m_.haveParams = false;
    detailsWantedFor_ = m_.activePreset();
    detailsDueMs_ = now + kDetailsGraceMs + kSendIntervalMs;
  }
  changed();
}

void Session::loadPreset(Slot slot, int preset, uint32_t now) {
  if (!m_.ready() || preset < 0 || preset >= kNumPresets) return;
  m_.state.slotPreset[static_cast<int>(slot)] = static_cast<uint8_t>(preset);
  m_.state.bypass = false;
  activateSlot(slot, now);
}

}  // namespace tonex
