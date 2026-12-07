#include "remote/link.h"

#include <Arduino.h>
#include <BLEDevice.h>
#include <BLESecurity.h>
#include <Preferences.h>
#include <esp_mac.h>
#include <esp_random.h>
#include <esp_timer.h>
#include <host/ble_gap.h>
#include <host/ble_store.h>

#include <algorithm>
#include <atomic>
#include <deque>

#include "log.h"

namespace hublink {
namespace {

constexpr const char* TAG = "Link";
// The hub's service (net.cpp): commands to RX, messages as notifications on TX.
const char* const kSvcUuid = "6e400001-b5a3-f393-e0a9-7a6b6e6f6e65";
const char* const kRxUuid = "6e400002-b5a3-f393-e0a9-7a6b6e6f6e65";
const char* const kTxUuid = "6e400003-b5a3-f393-e0a9-7a6b6e6f6e65";
constexpr size_t kMaxMessage = 32768;  // the control list is ~10 KB

SemaphoreHandle_t gLock;
SemaphoreHandle_t gSendLock;  // one message at a time to the hub
struct Lock {
  Lock() { xSemaphoreTake(gLock, portMAX_DELAY); }
  ~Lock() { xSemaphoreGive(gLock); }
};

// Under gLock:
Phase gPhase = Phase::NoHub;
std::string gStatus;
std::string gProblem;  // why the last reconnect try failed; kept while retrying
std::vector<Found> gFound;
std::string gHubAddr, gHubName;
uint8_t gHubType = 0;
std::string gRx;                // a message being received
std::deque<std::string> gInbox;  // complete messages
bool gScanReq = false;
bool gPairReq = false;
Found gPairWith;
uint32_t gPairCode = 0;
bool gForgetReq = false;
bool gSkipScan = false;            // the first try after a clean stop()
std::atomic<bool> gStopped{false};

std::atomic<uint32_t> gVersion{0};
std::atomic<bool> gDropped{false};  // the link went down
BLEClient* gClient = nullptr;
BLERemoteCharacteristic* gRxChr = nullptr;

void setPhase(Phase p, const std::string& status) {
  {
    Lock l;
    if (gPhase == p && gStatus == status) return;  // a retry: nothing new to show
    gPhase = p;
    gStatus = status;
    if (p != Phase::Connecting) gProblem.clear();
  }
  gVersion++;
  if (!status.empty()) logf(TAG, "%s", status.c_str());
}

void setProblem(const std::string& why) {
  {
    Lock l;
    if (gProblem == why) return;  // the same failure again: no redraw, no log
    gProblem = why;
  }
  gVersion++;
  logf(TAG, "%s", why.c_str());
}

Preferences gPrefs;

void loadHub() {
  gPrefs.begin("remote", true);
  gHubAddr = gPrefs.getString("hub", "").c_str();
  gHubName = gPrefs.getString("hubname", "").c_str();
  gHubType = gPrefs.getUChar("hubtype", 0);
  gPrefs.end();
}

void saveHub(const Found& h) {
  gPrefs.begin("remote", false);
  gPrefs.putString("hub", h.addr.c_str());
  gPrefs.putString("hubname", h.name.c_str());
  gPrefs.putUChar("hubtype", h.type);
  gPrefs.end();
  Lock l;
  gHubAddr = h.addr;
  gHubName = h.name;
  gHubType = h.type;
}

// Only a pairing the user asked for may use a code they typed: any other
// time the stack would answer a pairing request with this random one.
void randomPasskey() { BLESecurity::setPassKey(true, esp_random() % 1000000); }

class ClientCb : public BLEClientCallbacks {
  void onConnect(BLEClient*) override {}
  void onDisconnect(BLEClient*) override {
    gDropped = true;
    gVersion++;
  }
};

void onNotify(BLERemoteCharacteristic*, uint8_t* data, size_t n, bool) {
  Lock l;
  gRx.append(reinterpret_cast<const char*>(data), n);
  size_t nl;
  while ((nl = gRx.find('\n')) != std::string::npos) {
    if (nl) gInbox.push_back(gRx.substr(0, nl));
    gRx.erase(0, nl + 1);
  }
  if (gRx.size() > kMaxMessage) gRx.clear();
}

void dropLink() {
  gRxChr = nullptr;
  if (gClient && gClient->isConnected()) gClient->disconnect();
  Lock l;
  gRx.clear();
}

bool encrypted() {
  ble_gap_conn_desc d;
  return gClient && ble_gap_conn_find(gClient->getConnId(), &d) == 0 && d.sec_state.encrypted &&
         d.sec_state.authenticated;
}

// Whether the hub is advertising now (a 2 s scan). The library's connect
// waits 30 s whatever timeout it is given, and an attempt started while the
// hub still holds our previous link (the remote rebooted) hangs that long:
// connecting only to a hub just seen makes a reconnect take seconds.
constexpr uint32_t kConnectMs = 3000;

bool hubInSight(const std::string& addr) {
  BLEScan* s = BLEDevice::getScan();
  s->setActiveScan(false);
  s->setInterval(60);
  s->setWindow(59);
  BLEScanResults* r = s->start(2, false);
  bool seen = false;
  for (int i = 0; r && i < r->getCount() && !seen; i++)
    seen = std::string(r->getDevice(i).getAddress().toString().c_str()) == addr;
  s->clearResults();
  return seen;
}

// Connect, secure (a new pairing with `code` when `pairing`), find the
// service, subscribe. False with the reason in `why`.
bool open(const std::string& addr, uint8_t type, bool pairing, uint32_t code, std::string& why) {
  gDropped = false;
  const bool skip = gSkipScan;
  gSkipScan = false;
  if (!skip && !hubInSight(addr)) {
    why = "Hub not found: is it powered and close by?";
    return false;
  }
  // The library waits 30 s for a hub that isn't there, whatever timeout it
  // is given: cancel the attempt after kConnectMs instead.
  static esp_timer_handle_t cancel = nullptr;
  if (!cancel) {
    esp_timer_create_args_t t = {};
    t.callback = [](void*) { ble_gap_conn_cancel(); };  // no-op once connected
    t.name = "connect cancel";
    esp_timer_create(&t, &cancel);
  }
  esp_timer_start_once(cancel, kConnectMs * 1000ULL);
  const bool connected = gClient->connect(BLEAddress(String(addr.c_str())), type, kConnectMs);
  esp_timer_stop(cancel);
  if (!connected) {
    why = "Hub not found: is it powered and close by?";
    return false;
  }
  if (pairing) BLESecurity::setPassKey(true, code);
  const bool secure = gClient->secureConnection() && encrypted();
  randomPasskey();
  if (!secure) {
    why = pairing ? "Pairing failed: wrong code, or the hub's pairing is closed (open it in the app)"
               : "The hub refused this remote: it may have forgotten it. Pair again.";
    dropLink();
    return false;
  }
  BLERemoteService* svc = gClient->getService(kSvcUuid);
  BLERemoteCharacteristic* rx = svc ? svc->getCharacteristic(kRxUuid) : nullptr;
  BLERemoteCharacteristic* tx = svc ? svc->getCharacteristic(kTxUuid) : nullptr;
  if (!rx || !tx || !tx->subscribe(true, onNotify)) {
    why = "Not a ToneX hub, or its firmware is too old";
    dropLink();
    return false;
  }
  gRxChr = rx;
  return true;
}

void doScan() {
  setPhase(Phase::Scanning, "Looking for hubs...");
  BLEScan* s = BLEDevice::getScan();
  s->setActiveScan(true);  // the name is in the scan response
  s->setInterval(100);
  s->setWindow(99);
  BLEScanResults* r = s->start(5, false);
  std::vector<Found> found;
  const BLEUUID svc(kSvcUuid);
  for (int i = 0; r && i < r->getCount(); i++) {
    BLEAdvertisedDevice d = r->getDevice(i);
    if (!d.haveServiceUUID() || !d.isAdvertisingService(svc)) continue;
    found.push_back({d.getName().c_str(), d.getAddress().toString().c_str(), d.getAddressType(), d.getRSSI()});
  }
  s->clearResults();
  for (const Found& f : found) logf(TAG, "  hub \"%s\" %s, %d dBm", f.name.c_str(), f.addr.c_str(), f.rssi);
  std::sort(found.begin(), found.end(), [](const Found& a, const Found& b) { return a.rssi > b.rssi; });
  {
    Lock l;
    gFound = found;
  }
  const bool paired = !gHubAddr.empty();
  setPhase(paired ? Phase::Connecting : Phase::NoHub,
           found.empty() ? "No hub found: is it on? Its Bluetooth must be on."
                         : std::to_string(found.size()) + (found.size() == 1 ? " hub found" : " hubs found"));
}

void doPair(const Found& h, uint32_t code) {
  if (gClient->isConnected()) dropLink();
  setPhase(Phase::Pairing, "Pairing with " + h.name + "...");
  std::string why;
  if (!open(h.addr, h.type, true, code, why)) {
    setPhase(gHubAddr.empty() ? Phase::NoHub : Phase::Connecting, why);
    return;
  }
  saveHub(h);
  setPhase(Phase::Online, "Paired with " + h.name);
  send("{\"cmd\":\"hello\"}");
}

void doForget() {
  dropLink();
  std::string addr;
  uint8_t type;
  {
    Lock l;
    addr = gHubAddr;
    type = gHubType;
    gHubAddr.clear();
    gHubName.clear();
  }
  if (!addr.empty()) {
    ble_addr_t a{};
    BLEAddress ba(String(addr.c_str()));
    memcpy(a.val, ba.getNative(), 6);
    a.type = type;
    ble_gap_unpair(&a);
    ble_store_clear();  // the remote only ever pairs with its one hub
  }
  gPrefs.begin("remote", false);
  gPrefs.clear();
  gPrefs.end();
  setPhase(Phase::NoHub, "Hub forgotten");
}

void task(void*) {
  uint32_t retryAt = 0;
  while (true) {
    if (gStopped) {
      delay(50);
      continue;
    }
    bool scanReq, pairReq, forgetReq;
    Found pairWith;
    uint32_t code;
    {
      Lock l;
      scanReq = gScanReq;
      pairReq = gPairReq;
      forgetReq = gForgetReq;
      pairWith = gPairWith;
      code = gPairCode;
      gScanReq = gPairReq = gForgetReq = false;
      gPairCode = 0;
    }
    Phase ph;
    std::string hub;
    {
      Lock l;
      ph = gPhase;
      hub = gHubAddr;
    }
    if (forgetReq) {
      doForget();
    } else if (scanReq) {
      if (ph == Phase::Online) dropLink();
      doScan();
    } else if (pairReq) {
      doPair(pairWith, code);
    } else if (ph == Phase::Online && (gDropped || !gClient->isConnected())) {
      dropLink();
      setPhase(Phase::Connecting, "Hub disconnected: reconnecting...");
      retryAt = millis() + 1000;
    } else if (ph != Phase::Online && ph != Phase::Scanning && !hub.empty() &&
               static_cast<int32_t>(millis() - retryAt) >= 0) {
      setPhase(Phase::Connecting, "Connecting to " + hubName() + "...");
      std::string why;
      if (open(hub, gHubType, false, 0, why)) {
        setPhase(Phase::Online, "");
        send("{\"cmd\":\"hello\"}");
      } else {
        setProblem(why);
        retryAt = millis() + 1000;  // each try scans 2 s first
      }
    }
    delay(50);
  }
}

}  // namespace

void start(bool fresh) {
  gSkipScan = fresh;
  gLock = xSemaphoreCreateMutex();
  gSendLock = xSemaphoreCreateMutex();
  loadHub();
  uint8_t mac[6];
  esp_read_mac(mac, ESP_MAC_BT);
  char name[24];
  snprintf(name, sizeof name, "ToneX Remote %02X%02X", mac[4], mac[5]);
  BLEDevice::init(name);
  BLEDevice::setMTU(247);
  BLESecurity* sec = new BLESecurity();
  sec->setCapability(ESP_IO_CAP_IN);             // types the hub's code
  sec->setAuthenticationMode(true, true, true);  // bond, MITM, secure connections
  randomPasskey();
  // The remote only ever pairs with its hub: with none paired, nothing in
  // the store is ours (a board's earlier firmware may have filled it).
  if (gHubAddr.empty()) ble_store_clear();
  gClient = BLEDevice::createClient();
  gClient->setClientCallbacks(new ClientCb());
  gPhase = gHubAddr.empty() ? Phase::NoHub : Phase::Connecting;
  logf(TAG, "Bluetooth as \"%s\", %s", name, gHubAddr.empty() ? "no hub paired" : ("hub " + gHubName).c_str());
  xTaskCreatePinnedToCore(task, "link", 8192, nullptr, 2, nullptr, 1);
}

void stop() {
  gStopped = true;
  delay(100);  // the task sees it (an attempt in progress ends first)
  dropLink();
  for (int i = 0; i < 50 && gClient && gClient->isConnected(); i++) delay(10);
  logf(TAG, "link stopped");
}

Phase phase() {
  Lock l;
  return gPhase;
}

std::string status() {
  Lock l;
  return gStatus;
}

std::string problem() {
  Lock l;
  return gProblem;
}

std::string hubName() {
  Lock l;
  return gHubName;
}

void scan() {
  Lock l;
  gScanReq = true;
}

std::vector<Found> found() {
  Lock l;
  return gFound;
}

void pair(size_t i, uint32_t code) {
  Lock l;
  if (i >= gFound.size()) return;
  gPairWith = gFound[i];
  gPairCode = code % 1000000;
  gPairReq = true;
}

void forgetHub() {
  Lock l;
  gForgetReq = true;
}

bool send(const std::string& msg) {
  xSemaphoreTake(gSendLock, portMAX_DELAY);
  struct Unlock {
    ~Unlock() { xSemaphoreGive(gSendLock); }
  } unlock;
  BLERemoteCharacteristic* rx = gRxChr;
  if (!rx || !gClient || !gClient->isConnected()) return false;
  const std::string s = msg + "\n";
  const size_t chunk = std::max<int>(20, gClient->getMTU() - 3);
  for (size_t i = 0; i < s.size(); i += chunk) {
    const size_t n = std::min(chunk, s.size() - i);
    if (!rx->writeValue(reinterpret_cast<uint8_t*>(const_cast<char*>(&s[i])), n, true)) return false;
  }
  return true;
}

bool receive(std::string& msg) {
  Lock l;
  if (gInbox.empty()) return false;
  msg = std::move(gInbox.front());
  gInbox.pop_front();
  return true;
}

uint32_t version() { return gVersion.load(); }

}  // namespace hublink
