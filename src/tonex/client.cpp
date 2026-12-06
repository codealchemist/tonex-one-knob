#include "tonex/client.h"

#include <Arduino.h>
#include <esp_heap_caps.h>
#include <freertos/idf_additions.h>

#include <vector>

#include "log.h"

namespace client {
namespace {

Transport* gT = nullptr;
SemaphoreHandle_t gLock = nullptr;
std::vector<std::vector<uint8_t>> gOutbox;  // filled under gLock, sent outside it
tonex::Session* gSession = nullptr;

struct Lock {
  Lock() { xSemaphoreTake(gLock, portMAX_DELAY); }
  ~Lock() { xSemaphoreGive(gLock); }
};

void task(void*) {
  static uint8_t buf[2048];
  uint32_t seenConn = 0;
  bool wasConnected = false;
  while (true) {
    const bool conn = gT->isConnected();
    const uint32_t id = gT->connectionId();
    {
      Lock l;
      if (conn && (!wasConnected || id != seenConn)) {
        seenConn = id;
        gSession->onConnected(millis());
      } else if (!conn && wasConnected) {
        gSession->onDisconnected();
      }
    }
    wasConnected = conn;

    const size_t n = gT->read(buf, sizeof buf, conn ? 5 : 50);
    std::vector<std::vector<uint8_t>> out;
    {
      Lock l;
      if (n) gSession->onBytes(buf, n, millis());
      gSession->tick(millis());
      out.swap(gOutbox);
    }
    for (auto& f : out) gT->send(f.data(), f.size());
  }
}

}  // namespace

void start(Transport* t) {
  gT = t;
  gLock = xSemaphoreCreateMutex();
  gSession = new tonex::Session(
      [](const std::vector<uint8_t>& f) {
        gOutbox.push_back(f);  // called with gLock held
        return true;
      },
      [](const char* m) { logf("ToneX", "%s", m); });
  // Stack in PSRAM: this task never touches flash, and internal RAM is
  // needed by Wi-Fi, Bluetooth and USB DMA.
  xTaskCreatePinnedToCoreWithCaps(task, "tonex", 8192, nullptr, 4, nullptr, 0, MALLOC_CAP_SPIRAM);
}

Transport* transport() { return gT; }

bool snapshot(tonex::Model& out, uint32_t seen) {
  Lock l;
  const tonex::Model& m = gSession->model();
  if (m.version == seen) return false;
  out = m;
  return true;
}

void setParam(int p, float v) { Lock l; gSession->setParam(p, v, millis()); }
void setGlobal(int g, float v) { Lock l; gSession->setGlobal(g, v, millis()); }
void activateSlot(tonex::Slot s) { Lock l; gSession->activateSlot(s, millis()); }
void loadPreset(tonex::Slot s, int preset) { Lock l; gSession->loadPreset(s, preset, millis()); }
void resync() { Lock l; gSession->resync(millis()); }
float globalValue(int g) { Lock l; return gSession->globalValue(g); }

}  // namespace client
