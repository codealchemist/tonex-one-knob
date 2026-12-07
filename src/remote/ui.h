#pragma once

// The remote's screens (remote/ui.cpp).
namespace ui {

void init();
void loop();  // messages from the hub, buttons, screen updates
// Console: open a screen directly (screenshots and tests). 1 main, 2 preset
// details, 3 amp block, 4 its gain, 5 volume, 6 settings, 7 presets list,
// 8 a list of choices, 9 brightness.
void debugGo(int screen);
// Console: the open editor's -/+ (dir -1/1), and its value to the log.
void debugStep(int dir);
void debugValue();
// Console: as if BOOT press (0), BOOT hold (1), PLUS press (2), PLUS hold (3).
void debugAction(int i);
// Console: deep sleep now, waking after 10 s (or on PWR / PLUS).
void debugSleep();

}  // namespace ui
