#pragma once

// KY-040 rotary encoder (turn + push) and the board's BOOT button.
// Full-step quadrature decoder (input.cpp).

#include <stdint.h>

enum class InputType : uint8_t { None, Turn, Press, LongPress, Back, BackLong };

struct InputEvent {
  InputType type = InputType::None;
  int8_t steps = 0;  // Turn: detents, + = clockwise
  int8_t accel = 0;  // Turn: detents scaled by turning speed (for values)
};

void inputInit(bool reversed);
void inputSetReversed(bool reversed);
InputEvent inputPoll();
// Injects an event as if from the hardware (serial console, tests).
void inputInject(const InputEvent& ev);
void inputPrintPins();
