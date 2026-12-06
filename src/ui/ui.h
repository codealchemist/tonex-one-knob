#pragma once

#include <stdint.h>

namespace ui {

struct BootInfo {
  const char* mode;  // "USB host" / "Simulator"
  bool simulator;
};

void init(const BootInfo& info);
// Call continuously from the main loop: input, model refresh, LVGL.
void loop();

}  // namespace ui
