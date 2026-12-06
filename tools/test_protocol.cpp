// Host tests for the protocol, the session state machine and the simulator.
// Build and run: tools/test_protocol.sh  (system C++ compiler only).

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <random>
#include <string>

#include "tonex/mock_device.h"
#include "tonex/params.h"
#include "tonex/protocol.h"
#include "tonex/session.h"

using namespace tonex;

static int gFails = 0, gChecks = 0;
#define CHECK(cond)                                                     \
  do {                                                                  \
    gChecks++;                                                          \
    if (!(cond)) {                                                      \
      gFails++;                                                         \
      std::printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);     \
    }                                                                   \
  } while (0)

static void testCrc() {
  std::puts("crc16 (X.25 check value)");
  const char* s = "123456789";
  CHECK(crc16(reinterpret_cast<const uint8_t*>(s), 9) == 0x906E);
}

static void testFraming() {
  std::puts("framing round trip with escapes");
  std::vector<uint8_t> p = {0x01, 0x7E, 0x02, 0x7D, 0x7E, 0x7D, 0xFF, 0x00};
  auto f = frame(p);
  CHECK(f.front() == 0x7E && f.back() == 0x7E);
  for (size_t i = 1; i + 1 < f.size(); i++) CHECK(f[i] != 0x7E);
  std::vector<uint8_t> out;
  CHECK(unframe(f.data(), f.size(), out) == FrameError::Ok);
  CHECK(out == p);
  f[3] ^= 0x01;  // corrupt
  CHECK(unframe(f.data(), f.size(), out) != FrameError::Ok);

  // The reference's hello request, framed, must unframe to itself.
  auto hello = buildHello();
  auto hf = frame(hello);
  CHECK(unframe(hf.data(), hf.size(), out) == FrameError::Ok && out == hello);
}

static void testValues() {
  std::puts("integer encoding");
  std::vector<uint8_t> b;
  writeValue(b, 0x05);
  writeValue(b, 0x90);
  writeValue(b, 0x0306);
  size_t i = 0;
  uint16_t v;
  CHECK(readValue(b.data(), b.size(), i, v) && v == 0x05);
  CHECK(readValue(b.data(), b.size(), i, v) && v == 0x90);
  CHECK(readValue(b.data(), b.size(), i, v) && v == 0x0306);
  CHECK(i == b.size());
  CHECK(!readValue(b.data(), b.size(), i, v));
}

static void testDeframer() {
  std::puts("deframer: split and merged frames");
  auto a = frame(buildHello());
  auto c = frame(buildRequestState());
  std::vector<uint8_t> stream = {0x00, 0x11};  // garbage before
  stream.insert(stream.end(), a.begin(), a.end());
  stream.insert(stream.end(), c.begin(), c.end());
  std::mt19937 rng(1);
  for (int round = 0; round < 50; round++) {
    Deframer d;
    std::vector<std::vector<uint8_t>> got;
    size_t pos = 0;
    while (pos < stream.size()) {
      size_t n = 1 + rng() % 9;
      if (pos + n > stream.size()) n = stream.size() - pos;
      d.feed(stream.data() + pos, n, [&](const uint8_t* f, size_t len) { got.emplace_back(f, f + len); });
      pos += n;
    }
    CHECK(got.size() == 2);
    if (got.size() == 2) {
      CHECK(got[0] == a);
      CHECK(got[1] == c);
    }
  }
}

static void testState() {
  std::puts("state blob parse / write");
  MockDevice dev;
  const auto& blob = dev.stateBlob();
  StateFields s;
  CHECK(parseState(blob.data(), blob.size(), s));
  CHECK(s.slotPreset[0] == 0 && s.slotPreset[1] == 1 && s.slotPreset[2] == 2);
  CHECK(s.currentSlot == Slot::A);
  CHECK(s.tuningRef == 440);
  CHECK(std::fabs(s.bpm - 120.0f) < 0.001f);
  CHECK(s.colorsValid);
  CHECK(s.colors[0][0] == 0xFF && s.colors[0][1] == 0 && s.colors[0][2] == 0);
  std::vector<uint8_t> b2 = blob;
  s.slotPreset[2] = 17;
  s.currentSlot = Slot::C;
  s.bpm = 133.5f;
  s.inputTrim = -3.5f;
  CHECK(writeState(b2, s));
  StateFields s2;
  CHECK(parseState(b2.data(), b2.size(), s2));
  CHECK(s2.slotPreset[2] == 17 && s2.currentSlot == Slot::C);
  CHECK(std::fabs(s2.bpm - 133.5f) < 0.001f && std::fabs(s2.inputTrim + 3.5f) < 0.001f);
  CHECK(b2.size() == blob.size());
}

static void testParams() {
  std::puts("parameter table and stepping");
  CHECK(std::string(paramDef(P_RVB_MODEL).label) == "Model");
  char buf[32];
  formatValue(paramDef(P_RVB_MODEL), 1, buf, sizeof buf);
  CHECK(std::string(buf) == "Spring 2");
  formatValue(paramDef(P_NG_THRESHOLD), -64, buf, sizeof buf);
  CHECK(std::string(buf) == "-64 dB");
  CHECK(stepValue(paramDef(P_RVB_MODEL), 5, 1) == 0);      // wraps
  CHECK(stepValue(paramDef(P_RVB_MODEL), 0, -1) == 5);
  CHECK(stepValue(paramDef(P_NG_ENABLE), 1, 1) == 0);      // toggles
  CHECK(stepValue(paramDef(P_AMP_GAIN), 9.95f, 3) == 10);  // clamps
  const float g = stepValue(paramDef(P_AMP_GAIN), 4.9f, 1);
  CHECK(std::fabs(g - 5.0f) < 1e-4f);
  float v[kNumParams] = {};
  v[P_RVB_MODEL] = 4;  // Room
  uint8_t list[16];
  const int n = blockParams(B_REVERB, v, list);
  CHECK(n == 7);
  CHECK(list[2] == P_RVB_ROOM_TIME && list[5] == P_RVB_ROOM_MIX);
  v[P_DLY_MODEL] = 1;
  v[P_DLY_TP_SYNC] = 1;
  const int nd = blockParams(B_DELAY, v, list);
  bool hasTime = false, hasDiv = false;
  for (int i = 0; i < nd; i++) {
    hasTime |= list[i] == P_DLY_TP_TIME;
    hasDiv |= list[i] == P_DLY_TP_TS;
  }
  CHECK(hasDiv && !hasTime);
}

// Runs a Session against the MockDevice with replies delivered in random
// chunk sizes, as USB bulk transfers would.
struct Rig {
  MockDevice dev;
  std::deque<uint8_t> toHost;
  uint32_t now = 0;
  std::mt19937 rng{7};
  int sent = 0;
  bool verbose = false;
  Session session{[this](const std::vector<uint8_t>& f) {
                    sent++;
                    for (auto& r : dev.handle(f.data(), f.size())) toHost.insert(toHost.end(), r.begin(), r.end());
                    return true;
                  },
                  [this](const char* m) { if (verbose) std::printf("    [session] %s\n", m); }};

  void run(uint32_t ms) {
    for (uint32_t t = 0; t < ms; t += 5) {
      now += 5;
      while (!toHost.empty()) {
        size_t n = 1 + rng() % 300;
        if (n > toHost.size()) n = toHost.size();
        std::vector<uint8_t> chunk(toHost.begin(), toHost.begin() + n);
        toHost.erase(toHost.begin(), toHost.begin() + n);
        session.onBytes(chunk.data(), chunk.size(), now);
      }
      session.tick(now);
    }
  }
};

static void testSession() {
  std::puts("session against the simulator");
  Rig r;
  r.session.onConnected(r.now);
  r.run(500);
  const Model& m = r.session.model();
  CHECK(m.phase == Phase::Ready);
  CHECK(m.namesLoaded == kNumPresets);
  CHECK(std::string(m.names[0]) == "Plexi Crunch");
  CHECK(std::string(m.names[19]) == "Ambient Swell");
  CHECK(m.haveParams && m.paramsPreset == 0);
  CHECK(m.haveMasterVolume && std::fabs(m.masterVolume - 7.5f) < 1e-4f);
  CHECK(m.frameErrors == 0);

  std::puts("  edit a parameter (coalesced)");
  for (int i = 0; i < 10; i++) r.session.setParam(P_AMP_GAIN, 1.0f + i * 0.1f, r.now);
  r.run(100);
  CHECK(std::fabs(r.dev.param(0, P_AMP_GAIN) - 1.9f) < 1e-4f);

  std::puts("  load preset 12 into slot B");
  r.session.loadPreset(Slot::B, 12, r.now);
  r.run(400);
  CHECK(m.state.currentSlot == Slot::B && m.state.slotPreset[1] == 12);
  CHECK(m.activePreset() == 12);
  CHECK(m.haveParams && m.paramsPreset == 12);
  StateFields ds;
  parseState(r.dev.stateBlob().data(), r.dev.stateBlob().size(), ds);
  CHECK(ds.slotPreset[1] == 12 && ds.currentSlot == Slot::B && !ds.stompMode);

  std::puts("  activate slot C (stomp mode)");
  r.session.activateSlot(Slot::C, r.now);
  r.run(400);
  parseState(r.dev.stateBlob().data(), r.dev.stateBlob().size(), ds);
  CHECK(ds.currentSlot == Slot::C && ds.stompMode);
  CHECK(m.paramsPreset == 2);

  std::puts("  globals: bpm via state, master volume via its own message");
  r.session.setGlobal(G_BPM, 98, r.now);
  r.session.setGlobal(G_MASTER_VOLUME, 4.2f, r.now);
  r.run(200);
  parseState(r.dev.stateBlob().data(), r.dev.stateBlob().size(), ds);
  CHECK(std::fabs(ds.bpm - 98) < 1e-4f);
  CHECK(std::fabs(r.dev.masterVolume() - 4.2f) < 1e-4f);

  std::puts("  pedal-side parameter report");
  auto f = r.dev.buildParamChanged(0x02, P_EQ_MID, 7.5f);
  r.toHost.insert(r.toHost.end(), f.begin(), f.end());
  r.run(50);
  CHECK(std::fabs(m.params[P_EQ_MID] - 7.5f) < 1e-4f);

  std::puts("  reconnect resets and resyncs");
  r.session.onDisconnected();
  CHECK(m.phase == Phase::Disconnected);
  r.session.onConnected(r.now);
  r.run(500);
  CHECK(m.phase == Phase::Ready && m.activePreset() == 2);
}

static void testTimeoutRestart() {
  std::puts("session retries, then restarts the handshake when the pedal is silent");
  uint32_t now = 0;
  int sends = 0;
  Session s([&](const std::vector<uint8_t>&) { sends++; return true; });
  s.onConnected(now);
  for (int i = 0; i < 2000; i++) s.tick(now += 5);  // 10 s of silence
  CHECK(sends >= 5);
  CHECK(s.model().phase == Phase::Hello);
}

int main() {
  testCrc();
  testFraming();
  testValues();
  testDeframer();
  testState();
  testParams();
  testSession();
  testTimeoutRestart();
  std::printf("\n%d checks, %d failed\n", gChecks, gFails);
  return gFails ? 1 : 0;
}
