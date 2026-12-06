// Tonex One Knob — an ESP32-S3 controller for the IK Multimedia ToneX One.
//
// Boot decides what the USB-C port is for:
//  - a computer is attached (USB-Serial/JTAG sees frames) -> dev mode: the
//    pedal is simulated in firmware and the serial port takes console keys;
//  - otherwise -> USB host mode: the port powers nothing (5 V comes in on the
//    header VBUS pin) and talks to the ToneX One. Logs go to UART0 (TXD pin).

#include <Arduino.h>
#include <esp_heap_caps.h>

#include <string>
#include <vector>
#include "tonex/params.h"

#include "board/display.h"
#include "board/input.h"
#include "log.h"
#include "net/api.h"
#include "net/net.h"
#include "pins.h"
#include "settings.h"
#include "tonex/client.h"
#include "tonex/mock_transport.h"
#include "tonex/usb_transport.h"
#include "ui/ui.h"
#include "version.h"

namespace {

void heapMark(const char* what) {
  logf("heap", "%-10s internal free %6u  largest %6u", what,
       static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL)),
       static_cast<unsigned>(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL)));
}

Transport* gTransport = nullptr;
MockTransport* gMock = nullptr;

bool computerAttached() {
  // HWCDC::isPlugged() is true while the host sends USB SOF frames.
  const uint32_t t0 = millis();
  while (millis() - t0 < 1500) {
    if (Serial.isPlugged()) return true;
    delay(20);
  }
  return false;
}

void printHelp() {
  logRaw(
      "\nConsole keys:\n"
      "  [ ]   turn knob left / right      { }  turn fast\n"
      "  p     press                       P    long press\n"
      "  b     back (BOOT)                 B    long back = bypass\n"
      "  s     screenshot                  m    model dump\n"
      "  i     input pin levels            r    reboot\n"
      "  u     unplug/replug simulated pedal\n"
      "  k     turn a knob on the simulated pedal (amp gain)\n"
      "  l     list Bluetooth paired devices   X  forget them all\n"
      "  h     this help\n");
}

void dumpModel() {
  tonex::Model m;
  client::snapshot(m, ~0u);
  logf("model", "phase=%s names=%d state=%d params=%d (preset %d) vol=%.1f rx=%lu err=%lu unk=%lu",
       tonex::phaseName(m.phase), m.namesLoaded, m.haveState, m.haveParams, m.paramsPreset,
       m.masterVolume, (unsigned long)m.framesRx, (unsigned long)m.frameErrors,
       (unsigned long)m.unknownMsgs);
  logf("heap", "internal free %u (largest %u), psram free %u",
       static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL)),
       static_cast<unsigned>(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA)),
       static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_SPIRAM)));
  if (!m.haveState) return;
  const auto& s = m.state;
  logf("model", "slots A=%d B=%d C=%d current=%c bypass=%d stomp=%d trim=%.1f bpm=%.1f",
       s.slotPreset[0] + 1, s.slotPreset[1] + 1, s.slotPreset[2] + 1,
       "ABC"[static_cast<int>(s.currentSlot)], s.bypass, s.stompMode, s.inputTrim, s.bpm);
  for (int i = 0; i < tonex::kNumPresets; i++)
    if (m.nameKnown[i]) logf("model", "  %2d %s", i + 1, m.names[i]);
}

void handleKey(char ch) {
  InputEvent ev;
  switch (ch) {
    case '[': ev.type = InputType::Turn; ev.steps = -1; ev.accel = -1; break;
    case ']': ev.type = InputType::Turn; ev.steps = 1; ev.accel = 1; break;
    case '{': ev.type = InputType::Turn; ev.steps = -1; ev.accel = -4; break;
    case '}': ev.type = InputType::Turn; ev.steps = 1; ev.accel = 4; break;
    case 'p': ev.type = InputType::Press; break;
    case 'P': ev.type = InputType::LongPress; break;
    case 'b': ev.type = InputType::Back; break;
    case 'B': ev.type = InputType::BackLong; break;
    case 's': displayScreenshot(); return;
    case 'm': dumpModel(); return;
    case 'i': inputPrintPins(); return;
    case 'r': ESP.restart(); return;
    case 'l': net::bleListPaired(); return;
    case 'X': net::bleForgetPaired(); return;
    case 'h': case '?': printHelp(); return;
    case 'u':
      if (gMock) gMock->setConnected(!gMock->isConnected());
      else logRaw("(simulator only)\n");
      return;
    case 'k':
      if (gMock) {
        const auto& d = tonex::paramDef(tonex::P_AMP_GAIN);
        gMock->pedalKnob(tonex::P_AMP_GAIN, d.min + (d.max - d.min) * random(0, 101) / 100.0f);
      }
      else logRaw("(simulator only)\n");
      return;
    default: return;
  }
  inputInject(ev);
}

// Lines starting with '@' are JSON API messages (net/api.h): the serial
// port is a phone link too (tools/web_bridge.py). Replies come back as
// '@'-prefixed lines; state follows every change once hello was sent.
struct ApiPort {
  Stream* s;
  std::string line;
  bool inLine = false;
  bool live = false;
  uint32_t seen = ~0u;
  std::string link;  // api::linkStatus() last sent
  api::Client client;
};
ApiPort gUsbApi{&Serial}, gUartApi{&Serial0};

void apiWrite(ApiPort& p, const std::string& msg) {
  if (p.s == &Serial) Serial.setTxTimeoutMs(200);  // never drop part of a message
  p.s->write('@');
  p.s->write(reinterpret_cast<const uint8_t*>(msg.data()), msg.size());
  p.s->write('\n');
}

void pollConsole(ApiPort& p) {
  while (p.s->available()) {
    const char ch = static_cast<char>(p.s->read());
    if (p.inLine) {
      if (ch == '\n' || ch == '\r') {
        p.inLine = false;
        std::vector<std::string> out;
        p.client.authed = true;  // physical access to the port
        api::handle(p.line.data(), p.line.size(), p.client, out);
        if (p.line.find("\"hello\"") != std::string::npos) p.live = true;
        for (auto& m : out) apiWrite(p, m);
        p.line.clear();
      } else if (p.line.size() < 2048) {
        p.line += ch;
      }
    } else if (ch == '@') {
      p.inLine = true;
      p.line.clear();
    } else {
      handleKey(ch);
    }
  }
  if (p.live) {
    static tonex::Model m;
    const bool linkChanged = p.link != api::linkStatus();
    if (client::snapshot(m, linkChanged ? ~0u : p.seen)) {
      p.seen = m.version;
      p.link = api::linkStatus();
      apiWrite(p, api::state(m));
    }
  }
}

}  // namespace

void setup() {
  // Only allocations up to 256 bytes must be internal RAM (default 4 KB):
  // the rest may use PSRAM, leaving internal RAM to Wi-Fi, BLE and USB DMA.
  heap_caps_malloc_extmem_enable(256);
  logInit();
  logf("main", "Tonex One Knob %s on %s", FW_VERSION, BOARD_NAME);
  settingsLoad();
  heapMark("start");
  displayInit(settings().flipScreen, settings().colorMode);
  displaySetBrightness(settings().brightness);
  inputInit(settings().reverseKnob);
  heapMark("display");

  const bool dev = computerAttached();
  if (dev) {
    gMock = new MockTransport();
    gTransport = gMock;
    logf("main", "computer attached: dev mode with simulated pedal (h for help)");
  } else {
    gTransport = new UsbTransport();
    logf("main", "no computer: USB host mode, waiting for the ToneX One");
  }
  if (!gTransport->begin()) logf("main", "transport %s failed to start", gTransport->name());
  client::start(gTransport);
  heapMark("transport");
  api::setSimulator(dev);
  api::setLinkStatus(dev ? []() { return "Simulator"; } : &UsbTransport::status);
  net::start();
  heapMark("net");
  ui::init({dev ? "Simulator" : "USB host", dev});
  heapMark("ui");
}

void loop() {
  ui::loop();
  if (gMock) {
    Serial.setTxTimeoutMs(gUsbApi.live ? 100 : 0);  // a bridge reads every byte
    pollConsole(gUsbApi);
  }
  pollConsole(gUartApi);
  delay(2);
}
