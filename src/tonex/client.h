#pragma once

// Runs a tonex::Session on its own FreeRTOS task over a Transport, and gives
// the UI thread-safe access: snapshots of the model and the edit commands.

#include "tonex/session.h"
#include "tonex/transport.h"

namespace client {

void start(Transport* t);
Transport* transport();

// Copies the model into `out` if it changed since `seenVersion`; returns
// true if it did.
bool snapshot(tonex::Model& out, uint32_t seenVersion);

void setParam(int p, float v);
void setGlobal(int g, float v);
void activateSlot(tonex::Slot s);
void loadPreset(tonex::Slot s, int preset);
void resync();
float globalValue(int g);

}  // namespace client
