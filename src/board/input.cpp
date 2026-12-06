#include "board/input.h"

#include <Arduino.h>

#include "log.h"
#include "pins.h"

namespace {

// Full-step quadrature state table (Ben Buxton style), for the KY-040.
constexpr uint8_t R_START = 0x0, R_CW_FINAL = 0x1, R_CW_BEGIN = 0x2, R_CW_NEXT = 0x3;
constexpr uint8_t R_CCW_BEGIN = 0x4, R_CCW_FINAL = 0x5, R_CCW_NEXT = 0x6;
constexpr uint8_t DIR_CW = 0x10, DIR_CCW = 0x20;
const uint8_t kTable[7][4] = {
    {R_START, R_CW_BEGIN, R_CCW_BEGIN, R_START},
    {R_CW_NEXT, R_START, R_CW_FINAL, uint8_t(R_START | DIR_CW)},
    {R_CW_NEXT, R_CW_BEGIN, R_START, R_START},
    {R_CW_NEXT, R_CW_BEGIN, R_CW_FINAL, R_START},
    {R_CCW_NEXT, R_START, R_CCW_BEGIN, R_START},
    {R_CCW_NEXT, R_CCW_FINAL, R_START, uint8_t(R_START | DIR_CCW)},
    {R_CCW_NEXT, R_CCW_FINAL, R_CCW_BEGIN, R_START},
};

volatile uint8_t gState = R_START;
volatile int32_t gTicks = 0;
volatile uint32_t gLastTickUs = 0;
volatile uint32_t gTickGapUs = 1000000;
bool gReversed = false;

void IRAM_ATTR onEdge() {
  const uint8_t pins = (digitalRead(PIN_ENC_CLK) << 1) | digitalRead(PIN_ENC_DT);
  gState = kTable[gState & 0x0F][pins];
  const uint8_t dir = gState & 0x30;
  if (dir) {
    const uint32_t now = micros();
    gTickGapUs = now - gLastTickUs;
    gLastTickUs = now;
    gTicks += (dir == DIR_CW) ? 1 : -1;
  }
}

struct Button {
  uint8_t pin;
  bool stable = true, raw = true;
  uint32_t changedMs = 0, pressedMs = 0;
  bool down = false, longFired = false;
};

Button gEncBtn{PIN_ENC_SW};
Button gBootBtn{PIN_BOOT};
constexpr uint32_t kDebounceMs = 25;
constexpr uint32_t kLongMs = 550;

// Returns +1 short press (on release), +2 long press (at the threshold).
int pollButton(Button& b) {
  const bool r = digitalRead(b.pin) == HIGH;
  const uint32_t now = millis();
  if (r != b.raw) {
    b.raw = r;
    b.changedMs = now;
  }
  if (now - b.changedMs >= kDebounceMs && b.stable != b.raw) {
    b.stable = b.raw;
    if (!b.stable) {
      b.down = true;
      b.longFired = false;
      b.pressedMs = now;
    } else {
      const bool shortPress = b.down && !b.longFired;
      b.down = false;
      if (shortPress) return 1;
    }
  }
  if (b.down && !b.longFired && now - b.pressedMs >= kLongMs) {
    b.longFired = true;
    return 2;
  }
  return 0;
}

constexpr int kQueue = 8;
InputEvent gInjected[kQueue];
volatile int gHead = 0, gTail = 0;

}  // namespace

void inputInit(bool reversed) {
  gReversed = reversed;
  pinMode(PIN_ENC_CLK, INPUT_PULLUP);
  pinMode(PIN_ENC_DT, INPUT_PULLUP);
  pinMode(PIN_ENC_SW, INPUT_PULLUP);
  pinMode(PIN_BOOT, INPUT_PULLUP);
  attachInterrupt(digitalPinToInterrupt(PIN_ENC_CLK), onEdge, CHANGE);
  attachInterrupt(digitalPinToInterrupt(PIN_ENC_DT), onEdge, CHANGE);
}

void inputSetReversed(bool reversed) { gReversed = reversed; }

void inputInject(const InputEvent& ev) {
  const int next = (gTail + 1) % kQueue;
  if (next == gHead) return;
  gInjected[gTail] = ev;
  gTail = next;
}

InputEvent inputPoll() {
  if (gHead != gTail) {
    InputEvent ev = gInjected[gHead];
    gHead = (gHead + 1) % kQueue;
    return ev;
  }

  noInterrupts();
  int32_t ticks = gTicks;
  gTicks = 0;
  const uint32_t gap = gTickGapUs;
  interrupts();

  if (ticks != 0) {
    if (gReversed) ticks = -ticks;
    if (ticks > 100) ticks = 100;
    if (ticks < -100) ticks = -100;
    // Spin fast to move far: x4 under 25 ms per detent, x2 under 60 ms.
    const int mult = gap < 25000 ? 4 : (gap < 60000 ? 2 : 1);
    InputEvent ev;
    ev.type = InputType::Turn;
    ev.steps = static_cast<int8_t>(ticks);
    ev.accel = static_cast<int8_t>(constrain(ticks * mult, -127, 127));
    return ev;
  }

  InputEvent ev;
  switch (pollButton(gEncBtn)) {
    case 1: ev.type = InputType::Press; return ev;
    case 2: ev.type = InputType::LongPress; return ev;
  }
  switch (pollButton(gBootBtn)) {
    case 1: ev.type = InputType::Back; return ev;
    case 2: ev.type = InputType::BackLong; return ev;
  }
  return ev;
}

void inputPrintPins() {
  logf("Input", "CLK(%d)=%d DT(%d)=%d SW(%d)=%d BOOT(%d)=%d  (1 = idle, 0 = active)", PIN_ENC_CLK,
       digitalRead(PIN_ENC_CLK), PIN_ENC_DT, digitalRead(PIN_ENC_DT), PIN_ENC_SW, digitalRead(PIN_ENC_SW),
       PIN_BOOT, digitalRead(PIN_BOOT));
}
