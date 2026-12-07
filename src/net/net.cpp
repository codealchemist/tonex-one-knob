#include "net/net.h"

#include <Arduino.h>
#include <esp_heap_caps.h>
#include <freertos/idf_additions.h>
#include <BLE2902.h>
#include <BLEDevice.h>
#include <BLESecurity.h>
#include <BLEServer.h>
#include <DNSServer.h>
#include <ESPmDNS.h>
#include <WiFi.h>
#include <esp_http_server.h>
#include <esp_mac.h>
#include <esp_wifi.h>
#include <host/ble_hs.h>
#include <host/ble_store.h>
#include <esp_random.h>

#include <atomic>
#include <memory>
#include <string>
#include <vector>

#include "log.h"
#include "net/api.h"
#include "net/web_index.h"  // generated from web/index.html by tools/embed_web.py
#include "pins.h"
#include "settings.h"
#include "tonex/client.h"

namespace net {
namespace {

constexpr const char* TAG = "Net";
constexpr size_t kMaxWsMessage = 2048;  // commands are tiny; anything bigger is refused

char gSsid[24] = "";
char gBleName[24] = "";
char gAddr[16] = "192.168.4.1";

SemaphoreHandle_t gLock = nullptr;
struct Lock {
  Lock() { xSemaphoreTake(gLock, portMAX_DELAY); }
  ~Lock() { xSemaphoreGive(gLock); }
};

// ------------------------------------------------------------------ Wi-Fi --

bool gWifiUp = false;
bool gWifiInit = false;  // the driver stays initialised once started: re-init needs memory BLE now holds
httpd_handle_t gHttpd = nullptr;
DNSServer* gDns = nullptr;

struct WsClient {
  int fd;
  api::Client c;
};
std::vector<WsClient> gWs;  // under gLock
std::atomic<int> gAuthedWs{0};

void recountWs() {
  int n = 0;
  for (auto& w : gWs) n += w.c.authed;
  gAuthedWs = n;
}

esp_err_t sendText(httpd_req_t* req, const std::string& s) {
  httpd_ws_frame_t f = {};
  f.type = HTTPD_WS_TYPE_TEXT;
  f.payload = reinterpret_cast<uint8_t*>(const_cast<char*>(s.data()));
  f.len = s.size();
  f.final = true;
  return httpd_ws_send_frame(req, &f);
}

esp_err_t onIndex(httpd_req_t* req) {
  httpd_resp_set_type(req, "text/html; charset=utf-8");
  httpd_resp_set_hdr(req, "Content-Encoding", "gzip");
  httpd_resp_set_hdr(req, "Cache-Control", "no-cache");
  httpd_resp_set_hdr(req, "X-Content-Type-Options", "nosniff");
  return httpd_resp_send(req, reinterpret_cast<const char*>(kWebIndexGz), sizeof kWebIndexGz);
}

// Connectivity checks: answering them as "online" keeps Android on this
// Wi-Fi (instead of routing everything over mobile data).
esp_err_t on204(httpd_req_t* req) {
  httpd_resp_set_status(req, "204 No Content");
  return httpd_resp_send(req, nullptr, 0);
}

esp_err_t onWs(httpd_req_t* req) {
  const int fd = httpd_req_to_sockfd(req);
  if (req->method == HTTP_GET) {  // handshake done
    Lock l;
    gWs.push_back({fd, {}});
    logf(TAG, "WebSocket %d open", fd);
    return ESP_OK;
  }
  httpd_ws_frame_t f = {};
  if (httpd_ws_recv_frame(req, &f, 0) != ESP_OK) return ESP_FAIL;
  if (f.len > kMaxWsMessage) return ESP_FAIL;  // closes the socket
  std::string buf(f.len, '\0');
  f.payload = reinterpret_cast<uint8_t*>(buf.data());
  if (f.len && httpd_ws_recv_frame(req, &f, f.len) != ESP_OK) return ESP_FAIL;
  if (f.type != HTTPD_WS_TYPE_TEXT) return ESP_OK;

  api::Client c;
  {
    Lock l;
    for (auto& w : gWs)
      if (w.fd == fd) c = w.c;
  }
  std::vector<std::string> out;
  api::handle(buf.data(), buf.size(), c, out);
  {
    Lock l;
    for (auto& w : gWs)
      if (w.fd == fd) w.c = c;
    recountWs();
  }
  for (auto& s : out)
    if (sendText(req, s) != ESP_OK) break;
  return ESP_OK;
}

void onClose(httpd_handle_t, int fd) {
  {
    Lock l;
    for (size_t i = 0; i < gWs.size(); i++)
      if (gWs[i].fd == fd) {
        gWs.erase(gWs.begin() + i);
        logf(TAG, "WebSocket %d closed", fd);
        break;
      }
    recountWs();
  }
  close(fd);
}

struct Push {
  int fd;
  std::shared_ptr<const std::string> msg;
};

void pushWork(void* arg) {
  std::unique_ptr<Push> p(static_cast<Push*>(arg));
  httpd_ws_frame_t f = {};
  f.type = HTTPD_WS_TYPE_TEXT;
  f.payload = reinterpret_cast<uint8_t*>(const_cast<char*>(p->msg->data()));
  f.len = p->msg->size();
  f.final = true;
  httpd_ws_send_frame_async(gHttpd, p->fd, &f);
}

void wsBroadcast(const std::shared_ptr<const std::string>& msg) {
  if (!gHttpd) return;
  std::vector<int> fds;
  {
    Lock l;
    for (auto& w : gWs)
      if (w.c.authed) fds.push_back(w.fd);
  }
  for (int fd : fds) {
    Push* p = new Push{fd, msg};
    if (httpd_queue_work(gHttpd, pushWork, p) != ESP_OK) delete p;
  }
}

void wifiStart() {
  if (gWifiUp) return;
  if (gWifiInit) esp_wifi_start();
  WiFi.mode(WIFI_AP);
  WiFi.softAPConfig(IPAddress(192, 168, 4, 1), IPAddress(192, 168, 4, 1), IPAddress(255, 255, 255, 0));
  if (!WiFi.softAP(gSsid, settings().wifiPass, 6, 0, 4)) {
    logf(TAG, "access point failed to start");
    return;
  }
  gDns = new DNSServer();
  gDns->setErrorReplyCode(DNSReplyCode::NoError);
  gDns->start(53, "*", IPAddress(192, 168, 4, 1));
  MDNS.begin("tonex");
  MDNS.addService("http", "tcp", 80);

  httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
  cfg.max_open_sockets = 7;
  cfg.lru_purge_enable = true;
  cfg.close_fn = onClose;
  cfg.max_uri_handlers = 8;
  cfg.stack_size = 8192;
  cfg.core_id = 0;
  if (httpd_start(&gHttpd, &cfg) != ESP_OK) {
    logf(TAG, "HTTP server failed to start");
    gHttpd = nullptr;
  } else {
    static const httpd_uri_t kUris[] = {
        {"/", HTTP_GET, onIndex, nullptr, false, false, nullptr},
        {"/ws", HTTP_GET, onWs, nullptr, true, false, nullptr},
        {"/generate_204", HTTP_GET, on204, nullptr, false, false, nullptr},
        {"/gen_204", HTTP_GET, on204, nullptr, false, false, nullptr},
    };
    for (const auto& u : kUris) httpd_register_uri_handler(gHttpd, &u);
  }
  gWifiUp = true;
  gWifiInit = true;
  logf(TAG, "Wi-Fi access point \"%s\" at %s", gSsid, gAddr);
}

void wifiStop() {
  if (!gWifiUp) return;
  if (gHttpd) httpd_stop(gHttpd);  // closes sockets through onClose
  gHttpd = nullptr;
  if (gDns) {
    gDns->stop();
    delete gDns;
    gDns = nullptr;
  }
  MDNS.end();
  esp_wifi_stop();  // radio off, driver kept
  gWifiUp = false;
  gAuthedWs = 0;
  logf(TAG, "Wi-Fi off");
}

// -------------------------------------------------------------- Bluetooth --
// One service, two characteristics (Nordic-UART style): a phone writes JSON
// commands to RX and gets JSON messages as notifications on TX. Each
// message ends with '\n' and may span several writes/notifications. Both
// need an encrypted, authenticated (passkey) link: only a device that paired
// with the code can use them. Several devices may be connected at once (a
// phone and the touch screen): replies go to the one that asked, state to all.
//
// The code: on a knob with a screen, a new random one shown for every
// pairing. On the hub (no screen, KNOB_HUB) a fixed one from .env, accepted
// only while pairing is open: automatically while nothing is paired, or for
// one device when a paired one asks (the app's "Pair a new device").

const char* const kSvcUuid = "6e400001-b5a3-f393-e0a9-7a6b6e6f6e65";
const char* const kRxUuid = "6e400002-b5a3-f393-e0a9-7a6b6e6f6e65";
const char* const kTxUuid = "6e400003-b5a3-f393-e0a9-7a6b6e6f6e65";

bool gBleInit = false;
bool gBleUp = false;
BLEServer* gBleServer = nullptr;
BLECharacteristic* gTx = nullptr;
os_mempool gBlePoolMem;  // the larger pool for outgoing packets (enlargeBlePool)
os_mbuf_pool gBlePool;
bool gBlePoolOurs = false;

struct BleConn {
  uint16_t handle;
  ble_addr_t id;           // the peer's identity address (as bonds store it)
  uint16_t mtu = 23;
  bool subscribed = false;  // listens to TX notifications
  std::string rx;           // a message being written
};
std::vector<BleConn> gConns;  // under gLock
std::atomic<int> gConnCount{0};
struct BleMsg {
  uint16_t handle;
  std::string text;
};
std::vector<BleMsg> gBleInbox;  // complete messages, under gLock

std::atomic<uint32_t> gPasskey{0};  // shown on screen while a phone pairs (knob only)

BleConn* findConn(uint16_t h) {  // under gLock
  for (auto& c : gConns)
    if (c.handle == h) return &c;
  return nullptr;
}

// "aa:bb:cc:dd:ee:ff": the peer's identity address, as bonds store it.
std::string addrText(const ble_addr_t& a) {
  char s[20];
  snprintf(s, sizeof s, "%02x:%02x:%02x:%02x:%02x:%02x", a.val[5], a.val[4], a.val[3], a.val[2], a.val[1], a.val[0]);
  return s;
}

bool parseAddr(const char* text, bool random, ble_addr_t& out) {
  unsigned v[6];
  if (sscanf(text, "%2x:%2x:%2x:%2x:%2x:%2x", &v[5], &v[4], &v[3], &v[2], &v[1], &v[0]) != 6) return false;
  for (int i = 0; i < 6; i++) out.val[i] = static_cast<uint8_t>(v[i]);
  out.type = random ? BLE_ADDR_RANDOM : BLE_ADDR_PUBLIC;
  return true;
}

int bondedPeers(ble_addr_t* out, int max) {
  int n = 0;
  return ble_store_util_bonded_peers(out, &n, max) == 0 ? n : 0;
}

int bondCount() {
  ble_addr_t peers[CONFIG_BT_NIMBLE_MAX_BONDS];
  return bondedPeers(peers, CONFIG_BT_NIMBLE_MAX_BONDS);
}

// ---- pairing window (hub) ----

#ifdef KNOB_PAIRING_CODE
constexpr bool kFixedCode = true;
constexpr uint32_t kCode = KNOB_PAIRING_CODE;
static_assert(kCode < 1000000, "the pairing code has 6 digits");
#else
constexpr bool kFixedCode = false;
constexpr uint32_t kCode = 0;
#endif
constexpr uint32_t kWindowMs = 120000;  // a requested window, and auto mode after its last pairing
constexpr int kMaxFails = 3;            // wrong codes before the window closes

enum class PairMode : uint8_t { Closed, Auto, Request };
const char* const kPairModeName[] = {"closed", "auto", "request"};

// Under gLock (the BLE host task and the net task both change it).
PairMode gPairMode = PairMode::Closed;
uint32_t gPairUntil = 0;  // millis() when it closes; 0 = not yet (auto mode before its first pairing)
int gPairFails = 0;
int gPairAdded = 0;
const char* gPairLast = "";  // how the last window or attempt ended, for the app
std::atomic<uint32_t> gPairVersion{0};  // state is pushed when it changes
std::atomic<bool> gPasskeyAsked{false};  // a passkey pairing is under way

// The stack asks for the code in every pairing: the fixed one while open,
// otherwise a random one nobody knows, so the pairing fails.
void applyPasskey() {  // under gLock
  if (!kFixedCode) return;
  uint32_t key = kCode;
  if (gPairMode == PairMode::Closed)
    do key = esp_random() % 1000000; while (key == kCode);
  BLESecurity::setPassKey(true, key);
}

void pairOpen(PairMode mode) {  // under gLock
  gPairMode = mode;
  gPairUntil = mode == PairMode::Request ? millis() + kWindowMs : 0;
  if (gPairUntil == 0 && mode == PairMode::Request) gPairUntil = 1;
  gPairFails = 0;
  gPairAdded = 0;
  gPairLast = "";
  applyPasskey();
  gPairVersion++;
  logf(TAG, mode == PairMode::Auto ? "BLE pairing open: nothing paired yet" : "BLE pairing open for one device, 2 minutes");
}

void pairClose(const char* why) {  // under gLock
  if (gPairMode == PairMode::Closed) return;
  gPairMode = PairMode::Closed;
  gPairUntil = 0;
  gPairLast = why;
  applyPasskey();
  gPairVersion++;
  logf(TAG, "BLE pairing closed: %s", why);
}

// Every ~second from the net task: the window's deadline, and auto mode
// whenever nothing is paired (first boot, or every device forgotten).
void pairTick() {
  if (!kFixedCode || !gBleInit) return;
  const int bonds = bondCount();
  Lock l;
  if (gPairMode == PairMode::Closed && bonds == 0) pairOpen(PairMode::Auto);
  if (gPairMode != PairMode::Closed && gPairUntil && static_cast<int32_t>(millis() - gPairUntil) >= 0)
    pairClose(gPairAdded ? "done" : "timed out");
}

// After a pairing attempt (from the security callback).
void pairResult(bool ok, const ble_addr_t& peer) {
  if (!kFixedCode) return;
  Lock l;
  if (gPairMode == PairMode::Closed) {
    if (!ok) logf(TAG, "BLE pairing refused: pairing is closed (open it from the app)");
    return;
  }
  if (ok) {
    gPairAdded++;
    gPairLast = "paired";
    logf(TAG, "BLE paired %s", addrText(peer).c_str());
    if (gPairMode == PairMode::Request) {
      pairClose("paired");
    } else if (bondCount() >= CONFIG_BT_NIMBLE_MAX_BONDS) {
      pairClose("full");
    } else {
      gPairUntil = millis() + kWindowMs;  // room for the next device, then closes
      if (!gPairUntil) gPairUntil = 1;
    }
  } else if (++gPairFails >= kMaxFails) {
    pairClose("too many wrong codes");
  } else {
    gPairLast = "wrong code";
  }
  gPairVersion++;
}

// The hub's BOOT button held 10 s: forget every paired device; pairing then
// opens by itself (auto mode). The way back in when no paired phone is left.
void bootRecovery() {
#ifdef KNOB_HUB
  static uint32_t downSince = 0;
  static bool done = false;
  if (digitalRead(PIN_BOOT) != LOW) {
    downSince = 0;
    done = false;
    return;
  }
  if (!downSince) downSince = millis() ? millis() : 1;
  if (done || millis() - downSince < 10000 || !gBleInit) return;
  done = true;
  logf(TAG, "BOOT held 10 s: forgetting every paired device");
  if (gBleServer) {
    std::vector<uint16_t> hs;
    {
      Lock l;
      for (auto& c : gConns) hs.push_back(c.handle);
    }
    for (uint16_t h : hs) gBleServer->disconnect(h);
  }
  ble_store_clear();
  pairTick();
#endif
}

class ServerCb : public BLEServerCallbacks {
  void onConnect(BLEServer*, ble_gap_conn_desc* d) override {
    int n;
    {
      Lock l;
      if (!findConn(d->conn_handle)) gConns.push_back({d->conn_handle, d->peer_id_addr});
      n = gConnCount = static_cast<int>(gConns.size());
    }
    ble_addr_t peers[CONFIG_BT_NIMBLE_MAX_BONDS];
    const int bonds = bondedPeers(peers, CONFIG_BT_NIMBLE_MAX_BONDS);
    bool known = false;
    for (int i = 0; i < bonds; i++) known |= ble_addr_cmp(&peers[i], &d->peer_id_addr) == 0;
    logf(TAG, "BLE connected: %s, %s (%d of %d paired, %d connected)", addrText(d->peer_id_addr).c_str(),
         known ? "paired before" : "not paired here", bonds, CONFIG_BT_NIMBLE_MAX_BONDS, n);
    // A bonded phone encrypts the link itself: asking again then hangs the
    // security procedure until its 30 s timeout drops the link.
    if (!d->sec_state.encrypted) BLESecurity::startSecurity(d->conn_handle);
    // Advertising stops with a connection: keep it on for the next device.
    if (gBleUp && n < CONFIG_BT_NIMBLE_MAX_CONNECTIONS) BLEDevice::startAdvertising();
    gPairVersion++;  // "connected" in the paired list
  }
  void onDisconnect(BLEServer*, ble_gap_conn_desc* d) override {
    int n;
    {
      Lock l;
      for (size_t i = 0; i < gConns.size(); i++)
        if (gConns[i].handle == d->conn_handle) {
          gConns.erase(gConns.begin() + i);
          break;
        }
      n = gConnCount = static_cast<int>(gConns.size());
    }
    gPasskey = 0;
    gPasskeyAsked = false;
    logf(TAG, "BLE disconnected: %s (%d connected)", addrText(d->peer_id_addr).c_str(), n);
    if (gBleUp) BLEDevice::startAdvertising();
    gPairVersion++;
  }
  void onMtuChanged(BLEServer*, ble_gap_conn_desc* d, uint16_t mtu) override {
    Lock l;
    if (BleConn* c = findConn(d->conn_handle)) c->mtu = mtu;
  }
};

class SecurityCb : public BLESecurityCallbacks {
  uint32_t onPassKeyRequest() override { return 0; }
  void onPassKeyNotify(uint32_t key) override {
    gPasskeyAsked = true;
    if (kFixedCode) return;  // the hub has no screen, and its code is never shown
    gPasskey = key ? key : 1000000;  // 0 means "none" to the UI
    logf(TAG, "BLE pairing: code shown on screen");
  }
  bool onSecurityRequest() override { return true; }
  bool onConfirmPIN(uint32_t) override { return false; }  // only passkey entry
  bool onAuthorizationRequest(uint16_t, uint16_t, bool) override { return true; }
  void onAuthenticationComplete(ble_gap_conn_desc* d) override {
    gPasskey = 0;
    if (!d) return;
    const auto& s = d->sec_state;
    const bool ok = s.encrypted && s.authenticated && s.bonded;
    logf(TAG, "BLE security %s: %s, encrypted %d, authenticated %d, bonded %d, key %d bytes", ok ? "ok" : "failed",
         addrText(d->peer_id_addr).c_str(), s.encrypted, s.authenticated, s.bonded, s.key_size);
    // Only a pairing with the code counts: a paired device that just
    // encrypts with its stored keys doesn't open or use a window.
    if (gPasskeyAsked.exchange(false)) pairResult(ok, d->peer_id_addr);
    gPairVersion++;
  }
};

class RxCb : public BLECharacteristicCallbacks {
  void onWrite(BLECharacteristic* ch, ble_gap_conn_desc* d) override {
    String v = ch->getValue();
    Lock l;
    BleConn* c = findConn(d->conn_handle);
    if (!c) return;
    c->rx.append(v.c_str(), v.length());
    size_t nl;
    while ((nl = c->rx.find('\n')) != std::string::npos) {
      if (nl) gBleInbox.push_back({c->handle, c->rx.substr(0, nl)});
      c->rx.erase(0, nl + 1);
    }
    if (c->rx.size() > kMaxWsMessage) c->rx.clear();
  }
};

class TxCb : public BLECharacteristicCallbacks {
  void onSubscribe(BLECharacteristic*, ble_gap_conn_desc* d, uint16_t subValue) override {
    // Nothing is pushed here: macOS restores a bonded Mac's subscription the
    // moment it reconnects, before the app runs, and a burst of ~10 KB then
    // stalls the app's service discovery. The app asks with "hello".
    Lock l;
    if (BleConn* c = findConn(d->conn_handle)) c->subscribed = subValue != 0;
  }
};

// One notification; retried while the stack has no room for it. The
// library's notify() logs a refused notification and drops it, which cut
// messages in two (the phone then can't parse either half).
// Notifications leave kReplyReserve blocks of the pool free: the stack's
// replies to the phone's requests come from the same pool, and a long
// message (the ~10 KB control list) would otherwise take it all.
constexpr int kReplyReserve = 12;

// Gives up only after kStuckMs with no block freed: with several devices
// connected each link sends only every ~50 ms, and the pool drains slowly
// (a fixed 500 ms dropped parts of the phone's first state, every time).
// A link that is really gone ends with its supervision timeout (ENOTCONN).
constexpr uint32_t kStuckMs = 3000;

bool bleNotify(uint16_t conn, const uint8_t* data, size_t n) {
  int rc = 0;
  uint32_t lastProgress = millis();
  int lastFree = gBlePoolOurs ? gBlePoolMem.mp_num_free : 0;
  while (millis() - lastProgress < kStuckMs) {
    if (gBlePoolOurs) {
      const int free = gBlePoolMem.mp_num_free;
      if (free > lastFree) lastProgress = millis();  // the controller sent some
      lastFree = free;
      if (free < kReplyReserve) {
        delay(5);  // the controller is still sending earlier ones
        continue;
      }
    }
    os_mbuf* om = ble_hs_mbuf_from_flat(data, n);
    if (om) {
      rc = ble_gatts_notify_custom(conn, gTx->getHandle(), om);  // takes om either way
      if (rc == 0) return true;
      if (rc == BLE_HS_ENOTCONN) return false;
    }
    delay(5);  // let the controller send what it holds
  }
  ble_gap_conn_desc d;
  const bool live = ble_gap_conn_find(conn, &d) == 0;
  logf(TAG, "BLE notification dropped: the link is stuck (conn %u %s, rc %d, %d of %d blocks free)", conn,
       live ? addrText(d.peer_id_addr).c_str() : "gone", rc, gBlePoolOurs ? gBlePoolMem.mp_num_free : -1,
       gBlePoolOurs ? gBlePoolMem.mp_num_blocks : -1);
  return false;
}

// To one connection, if it listens and the link is encrypted (paired).
void bleSendTo(uint16_t conn, const std::string& msg) {
  if (!gTx) return;
  uint16_t mtu;
  {
    Lock l;
    const BleConn* c = findConn(conn);
    if (!c || !c->subscribed) return;
    mtu = c->mtu;
  }
  ble_gap_conn_desc desc;
  if (ble_gap_conn_find(conn, &desc) != 0 || !desc.sec_state.encrypted) return;
  const size_t chunk = std::max<size_t>(20, mtu - 3);
  std::string s = msg + "\n";
  for (size_t i = 0; i < s.size(); i += chunk) {
    const size_t n = std::min(chunk, s.size() - i);
    if (!bleNotify(conn, reinterpret_cast<const uint8_t*>(&s[i]), n)) return;  // the rest is useless
  }
}

void bleBroadcast(const std::string& msg) {
  std::vector<uint16_t> hs;
  {
    Lock l;
    for (auto& c : gConns) hs.push_back(c.handle);
  }
  for (uint16_t h : hs) bleSendTo(h, msg);
}

// NimBLE takes every outgoing ATT packet (replies, notifications) from the
// first msys pool large enough, with no fallback: the core's build makes that
// one 12 blocks, and a Mac's connection burst (service discovery, encryption,
// subscriptions) can empty it. A reply then fails ("ble_att_svr_pkt rc=6"),
// the Mac's discovery stalls and the app hangs on "Connecting...". A larger
// pool registered ahead of the core's takes their place; theirs stay behind it.
void enlargeBlePool() {
  constexpr int kBlocks = 48;
  constexpr int kBlockSize = 320;  // as the core's larger pool: mbuf header + data
  os_mbuf* a = os_msys_get_pkthdr(0, 0);    // from the first (small) pool
  os_mbuf* b = os_msys_get_pkthdr(260, 0);  // from the larger one
  os_mbuf_pool* small = a ? a->om_omp : nullptr;
  os_mbuf_pool* large = b ? b->om_omp : nullptr;
  if (a) os_mbuf_free_chain(a);
  if (b) os_mbuf_free_chain(b);
  if (!small || !large || small == large) {
    logf(TAG, "BLE pool: core pools not found, keeping them");
    return;
  }
  void* mem = heap_caps_calloc(1, OS_MEMPOOL_BYTES(kBlocks, kBlockSize), MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
  if (!mem || os_mempool_init(&gBlePoolMem, kBlocks, kBlockSize, static_cast<os_membuf_t*>(mem), "knob_msys") != 0 ||
      os_mbuf_pool_init(&gBlePool, &gBlePoolMem, kBlockSize, kBlocks) != 0) {
    logf(TAG, "BLE pool: no memory for a larger one");
    free(mem);
    return;
  }
  // Order: ours (data 304 bytes) first, as nothing smaller precedes it; then
  // the core's, which os_msys_register() appends after it.
  os_msys_reset();
  os_msys_register(&gBlePool);
  os_msys_register(small);
  os_msys_register(large);
  gBlePoolOurs = true;
  logf(TAG, "BLE pool: %d blocks for outgoing packets (was %d)", kBlocks, small->omp_pool->mp_num_blocks);
}

void bleStart() {
  if (gBleUp) return;
  if (!gBleInit) {
    BLEDevice::init(gBleName);
    enlargeBlePool();
    BLEDevice::setMTU(247);
    BLEDevice::setSecurityCallbacks(new SecurityCb());
    BLESecurity* sec = new BLESecurity();
    if (kFixedCode) {
      Lock l;
      applyPasskey();  // closed until pairTick() opens it
    } else {
      sec->setPassKey(false);            // random passkey...
      sec->regenPassKeyOnConnect(true);  // ...new for every pairing
    }
    sec->setCapability(ESP_IO_CAP_OUT);
    sec->setAuthenticationMode(true, true, true);  // bond, MITM, secure connections

    gBleServer = BLEDevice::createServer();
    gBleServer->setCallbacks(new ServerCb());
    BLEService* svc = gBleServer->createService(kSvcUuid);
    BLECharacteristic* rx = svc->createCharacteristic(
        kRxUuid, BLECharacteristic::PROPERTY_WRITE | BLECharacteristic::PROPERTY_WRITE_NR |
                     BLECharacteristic::PROPERTY_WRITE_ENC | BLECharacteristic::PROPERTY_WRITE_AUTHEN);
    rx->setCallbacks(new RxCb());
    gTx = svc->createCharacteristic(kTxUuid, BLECharacteristic::PROPERTY_NOTIFY | BLECharacteristic::PROPERTY_READ |
                                                 BLECharacteristic::PROPERTY_READ_ENC |
                                                 BLECharacteristic::PROPERTY_READ_AUTHEN);
    gTx->setCallbacks(new TxCb());
    svc->start();
    BLEAdvertising* adv = BLEDevice::getAdvertising();
    adv->addServiceUUID(kSvcUuid);
    adv->setScanResponse(true);
    gBleInit = true;
  }
  BLEDevice::startAdvertising();
  gBleUp = true;
  logf(TAG, "Bluetooth LE advertising as \"%s\"", gBleName);
  pairTick();
}

// state.pair: the paired devices and the pairing window, for the app.
std::string pairingJson() {
  ble_addr_t peers[CONFIG_BT_NIMBLE_MAX_BONDS];
  const int n = gBleInit ? bondedPeers(peers, CONFIG_BT_NIMBLE_MAX_BONDS) : 0;
  std::string s = "{\"fixed\":";
  s += kFixedCode ? "true" : "false";
  char b[96];
  {
    Lock l;
    const uint32_t left = gPairMode != PairMode::Closed && gPairUntil
                              ? std::max<int32_t>(0, static_cast<int32_t>(gPairUntil - millis())) / 1000
                              : 0;
    // Without a fixed code (a knob with a screen) any device may pair, with
    // the code the screen shows.
    snprintf(b, sizeof b, ",\"mode\":\"%s\",\"left\":%lu,\"fails\":%d,\"last\":\"%s\",\"max\":%d",
             kFixedCode ? kPairModeName[static_cast<int>(gPairMode)] : "screen", static_cast<unsigned long>(left),
             gPairFails, gPairLast, CONFIG_BT_NIMBLE_MAX_BONDS);
    s += b;
    s += ",\"bonds\":[";
    for (int i = 0; i < n; i++) {
      bool on = false;
      for (auto& c : gConns) on |= ble_addr_cmp(&c.id, &peers[i]) == 0;
      snprintf(b, sizeof b, "%s{\"addr\":\"%s\",\"random\":%s,\"on\":%s}", i ? "," : "", addrText(peers[i]).c_str(),
               peers[i].type == BLE_ADDR_PUBLIC ? "false" : "true", on ? "true" : "false");
      s += b;
    }
  }
  s += "]}";
  return s;
}

// {"cmd":"pair","action":"open"|"stop"|"forget", "addr", "random"}: from a
// client that is already trusted (paired link, Wi-Fi PIN or serial port).
bool pairingCommand(const char* action, const char* addr, bool random, std::string& err) {
  if (!gBleInit) {
    err = "Bluetooth is off";
    return false;
  }
  if (strcmp(action, "forget") == 0) {
    ble_addr_t a;
    if (!parseAddr(addr, random, a)) {
      err = "forget needs addr";
      return false;
    }
    const int rc = ble_gap_unpair(&a);  // drops its link too
    logf(TAG, "BLE forget %s: %s", addrText(a).c_str(), rc == 0 ? "done" : "not paired");
    gPairVersion++;
    if (rc != 0) {
      err = "not paired";
      return false;
    }
    return true;
  }
  if (!kFixedCode) {
    err = "this knob shows a code on its screen: pair any time";
    return false;
  }
  Lock l;
  if (strcmp(action, "open") == 0) {
    if (bondCount() >= CONFIG_BT_NIMBLE_MAX_BONDS) {
      err = "all " + std::to_string(CONFIG_BT_NIMBLE_MAX_BONDS) + " places are taken: forget a device first";
      return false;
    }
    pairOpen(PairMode::Request);
    return true;
  }
  if (strcmp(action, "stop") == 0) {
    pairClose("stopped");
    return true;
  }
  err = "pair action: open, stop or forget";
  return false;
}

}  // namespace

void bleListPaired() {
  if (!gBleInit) {
    logf(TAG, "Bluetooth is off");
    return;
  }
  ble_addr_t peers[CONFIG_BT_NIMBLE_MAX_BONDS];
  const int n = bondedPeers(peers, CONFIG_BT_NIMBLE_MAX_BONDS);
  logf(TAG, "%d of %d paired devices:", n, CONFIG_BT_NIMBLE_MAX_BONDS);
  for (int i = 0; i < n; i++) logf(TAG, "  %s", addrText(peers[i]).c_str());
  std::vector<BleConn> conns;
  {
    Lock l;
    conns = gConns;
  }
  logf(TAG, "%d connected:", static_cast<int>(conns.size()));
  for (auto& c : conns) {
    ble_gap_conn_desc d;
    if (ble_gap_conn_find(c.handle, &d) != 0) {
      logf(TAG, "  conn %u: gone", c.handle);
      continue;
    }
    logf(TAG, "  conn %u %s: encrypted %d, subscribed %d, mtu %u, interval %.2f ms, latency %u, timeout %u ms",
         c.handle, addrText(d.peer_id_addr).c_str(), d.sec_state.encrypted, c.subscribed, c.mtu,
         d.conn_itvl * 1.25, d.conn_latency, d.supervision_timeout * 10);
  }
  if (gBlePoolOurs) logf(TAG, "pool: %d of %d blocks free", gBlePoolMem.mp_num_free, gBlePoolMem.mp_num_blocks);
}

void bleForgetPaired() {
  if (!gBleInit) {
    logf(TAG, "Bluetooth is off");
    return;
  }
  const int rc = ble_store_clear();
  logf(TAG, rc == 0 ? "forgot every paired device: pair again from the phone" : "forgetting paired devices failed");
  gPairVersion++;
}

namespace {

void bleStop() {
  if (!gBleUp) return;
  gBleUp = false;
  BLEDevice::stopAdvertising();
  std::vector<uint16_t> hs;
  {
    Lock l;
    for (auto& c : gConns) hs.push_back(c.handle);
  }
  for (uint16_t h : hs) gBleServer->disconnect(h);
  logf(TAG, "Bluetooth off");
}

// --------------------------------------------------------------- the task --

void task(void*) {
  tonex::Model m;
  uint32_t seen = ~0u;
  uint32_t lastPush = 0;
  bool pending = false;
  std::string lastLink;
  uint32_t lastPairTick = 0;
  uint32_t pairSeen = ~0u;
  api::Client bleClient;
  bleClient.authed = true;  // the link itself is authenticated
  while (true) {
    if (gDns) gDns->processNextRequest();


    // Bluetooth commands (writes are queued by the BLE host task).
    std::vector<BleMsg> inbox;
    {
      Lock l;
      inbox.swap(gBleInbox);
    }
    for (auto& msg : inbox) {
      if (msg.text.find("\"hello\"") != std::string::npos) logf(TAG, "BLE: the app said hello");
      std::vector<std::string> out;
      api::handle(msg.text.data(), msg.text.size(), bleClient, out);
      for (auto& s : out) bleSendTo(msg.handle, s);
    }

    // Pairing: the window's deadline once a second, BOOT held (hub), and
    // state to every client when the window or the paired list changes.
    if (millis() - lastPairTick > 1000) {
      lastPairTick = millis();
      pairTick();
    }
    bootRecovery();
    if (gPairVersion != pairSeen) {
      pairSeen = gPairVersion;
      pending = true;
    }

    // State to every client when the model changes, at most ~12 per second.
    // ...or when only the pedal port's status changed (no pedal: the model
    // doesn't change, but "Not a ToneX One" does).
    const bool linkChanged = lastLink != api::linkStatus();
    if (client::snapshot(m, linkChanged ? ~0u : seen)) {
      seen = m.version;
      lastLink = api::linkStatus();
      pending = true;
    }
    if (pending && millis() - lastPush > 80 && (gAuthedWs > 0 || gConnCount > 0)) {
      pending = false;
      lastPush = millis();
      auto msg = std::make_shared<const std::string>(api::state(m));
      wsBroadcast(msg);
      bleBroadcast(*msg);
    }
    delay(10);
  }
}

}  // namespace

void start() {
  gLock = xSemaphoreCreateMutex();
  uint8_t mac[6];
  esp_read_mac(mac, ESP_MAC_WIFI_SOFTAP);
  snprintf(gSsid, sizeof gSsid, "ToneX-Knob-%02X%02X", mac[4], mac[5]);
  snprintf(gBleName, sizeof gBleName, "ToneX Knob %02X%02X", mac[4], mac[5]);
  if (settings().wifiOn) wifiStart();
  if (settings().bleOn) bleStart();
  api::setPairing(pairingJson, pairingCommand);

  // Stack in PSRAM (no flash access here): internal RAM is for the radios.
  xTaskCreatePinnedToCoreWithCaps(task, "net", 8192, nullptr, 2, nullptr, 1, MALLOC_CAP_SPIRAM);
}

void setWifi(bool on) {
  settings().wifiOn = on;
  on ? wifiStart() : wifiStop();
}

void setBle(bool on) {
  settings().bleOn = on;
  on ? bleStart() : bleStop();
}

bool wifiOn() { return gWifiUp; }
bool bleOn() { return gBleUp; }
const char* ssid() { return gSsid; }
const char* bleName() { return gBleName; }
const char* address() { return gAddr; }
int wifiClients() { return gAuthedWs; }
bool bleConnected() { return gConnCount > 0; }
uint32_t blePasskey() { return gPasskey.load(); }

}  // namespace net
