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

#include <atomic>
#include <memory>
#include <string>
#include <vector>

#include "log.h"
#include "net/api.h"
#include "net/web_index.h"  // generated from web/index.html by tools/embed_web.py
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
// One service, two characteristics (Nordic-UART style): the phone writes
// JSON commands to RX and gets JSON messages as notifications on TX. Each
// message ends with '\n' and may span several writes/notifications. Both
// need an encrypted, authenticated (passkey) link: only a phone that paired
// with the code shown on the screen can use them.

const char* const kSvcUuid = "6e400001-b5a3-f393-e0a9-7a6b6e6f6e65";
const char* const kRxUuid = "6e400002-b5a3-f393-e0a9-7a6b6e6f6e65";
const char* const kTxUuid = "6e400003-b5a3-f393-e0a9-7a6b6e6f6e65";

bool gBleInit = false;
bool gBleUp = false;
BLEServer* gBleServer = nullptr;
BLECharacteristic* gTx = nullptr;
std::atomic<bool> gBleConn{false};
os_mempool gBlePoolMem;  // the larger pool for outgoing packets (enlargeBlePool)
os_mbuf_pool gBlePool;
bool gBlePoolOurs = false;

std::atomic<uint32_t> gPasskey{0};
std::atomic<uint16_t> gMtu{23};
std::atomic<bool> gBleSubscribed{false};  // the phone listens to TX notifications
std::string gBleRx;                     // under gLock
std::vector<std::string> gBleInbox;     // complete messages, under gLock

// "aa:bb:cc:dd:ee:ff (random)": the peer's identity address, as bonds store it.
std::string addrText(const ble_addr_t& a) {
  char s[40];
  snprintf(s, sizeof s, "%02x:%02x:%02x:%02x:%02x:%02x (%s)", a.val[5], a.val[4], a.val[3], a.val[2], a.val[1], a.val[0],
           a.type == BLE_ADDR_PUBLIC ? "public" : "random");
  return s;
}

int bondedPeers(ble_addr_t* out, int max) {
  int n = 0;
  return ble_store_util_bonded_peers(out, &n, max) == 0 ? n : 0;
}

class ServerCb : public BLEServerCallbacks {
  void onConnect(BLEServer*, ble_gap_conn_desc* d) override {
    gBleConn = true;
    gMtu = 23;
    ble_addr_t peers[CONFIG_BT_NIMBLE_MAX_BONDS];
    const int n = bondedPeers(peers, CONFIG_BT_NIMBLE_MAX_BONDS);
    bool known = false;
    for (int i = 0; i < n; i++) known |= ble_addr_cmp(&peers[i], &d->peer_id_addr) == 0;
    logf(TAG, "BLE connected: %s, %s (%d of %d paired)", addrText(d->peer_id_addr).c_str(),
         known ? "paired before" : "not paired here", n, CONFIG_BT_NIMBLE_MAX_BONDS);
    // A bonded phone encrypts the link itself: asking again then hangs the
    // security procedure until its 30 s timeout drops the link.
    if (!d->sec_state.encrypted) BLESecurity::startSecurity(d->conn_handle);
  }
  void onDisconnect(BLEServer*, ble_gap_conn_desc*) override {
    gBleConn = false;
    gBleSubscribed = false;
    gPasskey = 0;
    {
      Lock l;
      gBleRx.clear();
    }
    logf(TAG, "BLE disconnected");
    if (gBleUp) BLEDevice::startAdvertising();
  }
  void onMtuChanged(BLEServer*, ble_gap_conn_desc*, uint16_t mtu) override { gMtu = mtu; }
};

class SecurityCb : public BLESecurityCallbacks {
  uint32_t onPassKeyRequest() override { return 0; }
  void onPassKeyNotify(uint32_t key) override {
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
    logf(TAG, "BLE pairing %s: %s, encrypted %d, authenticated %d, bonded %d, key %d bytes",
         s.encrypted && s.authenticated ? "ok" : "failed", addrText(d->peer_id_addr).c_str(), s.encrypted,
         s.authenticated, s.bonded, s.key_size);
  }
};

class RxCb : public BLECharacteristicCallbacks {
  void onWrite(BLECharacteristic* c) override {
    String v = c->getValue();
    Lock l;
    gBleRx.append(v.c_str(), v.length());
    size_t nl;
    while ((nl = gBleRx.find('\n')) != std::string::npos) {
      if (nl) gBleInbox.push_back(gBleRx.substr(0, nl));
      gBleRx.erase(0, nl + 1);
    }
    if (gBleRx.size() > kMaxWsMessage) gBleRx.clear();
  }
};

class TxCb : public BLECharacteristicCallbacks {
  void onSubscribe(BLECharacteristic*, ble_gap_conn_desc*, uint16_t subValue) override {
    // Nothing is pushed here: macOS restores a bonded Mac's subscription the
    // moment it reconnects, before the app runs, and a burst of ~10 KB then
    // stalls the app's service discovery. The app asks with "hello".
    gBleSubscribed = subValue != 0;
  }
};

// One notification; retried while the stack has no room for it. The
// library's notify() logs a refused notification and drops it, which cut
// messages in two (the phone then can't parse either half).
// Notifications leave kReplyReserve blocks of the pool free: the stack's
// replies to the phone's requests come from the same pool, and a long
// message (the ~10 KB control list) would otherwise take it all.
constexpr int kReplyReserve = 12;

bool bleNotify(uint16_t conn, const uint8_t* data, size_t n) {
  for (int attempt = 0; attempt < 100; attempt++) {  // up to ~500 ms
    if (!gBleConn) return false;
    if (gBlePoolOurs && gBlePoolMem.mp_num_free < kReplyReserve) {
      delay(5);  // the controller is still sending earlier ones
      continue;
    }
    os_mbuf* om = ble_hs_mbuf_from_flat(data, n);
    if (om) {
      const int rc = ble_gatts_notify_custom(conn, gTx->getHandle(), om);  // takes om either way
      if (rc == 0) return true;
      if (rc == BLE_HS_ENOTCONN) return false;
    }
    delay(5);  // let the controller send what it holds
  }
  logf(TAG, "BLE notification dropped: the link is stuck");
  return false;
}

void bleSend(const std::string& msg) {
  if (!gTx || !gBleConn || !gBleSubscribed) return;
  const uint16_t conn = gBleServer->getConnId();
  ble_gap_conn_desc desc;
  // The characteristics need an encrypted link (paired); before that, nothing.
  if (ble_gap_conn_find(conn, &desc) != 0 || !desc.sec_state.encrypted) return;
  const size_t chunk = std::max<size_t>(20, gMtu.load() - 3);
  std::string s = msg + "\n";
  for (size_t i = 0; i < s.size(); i += chunk) {
    const size_t n = std::min(chunk, s.size() - i);
    if (!bleNotify(conn, reinterpret_cast<const uint8_t*>(&s[i]), n)) return;  // the rest is useless
  }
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
    sec->setPassKey(false);            // random passkey...
    sec->regenPassKeyOnConnect(true);  // ...new for every pairing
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
}

void bleForgetPaired() {
  if (!gBleInit) {
    logf(TAG, "Bluetooth is off");
    return;
  }
  const int rc = ble_store_clear();
  logf(TAG, rc == 0 ? "forgot every paired device: pair again from the phone" : "forgetting paired devices failed");
}

namespace {

void bleStop() {
  if (!gBleUp) return;
  gBleUp = false;
  BLEDevice::stopAdvertising();
  if (gBleServer && gBleConn) gBleServer->disconnect(gBleServer->getConnId());
  logf(TAG, "Bluetooth off");
}

// --------------------------------------------------------------- the task --

void task(void*) {
  tonex::Model m;
  uint32_t seen = ~0u;
  uint32_t lastPush = 0;
  bool pending = false;
  std::string lastLink;
  api::Client bleClient;
  bleClient.authed = true;  // the link itself is authenticated
  while (true) {
    if (gDns) gDns->processNextRequest();


    // Bluetooth commands (writes are queued by the BLE host task).
    std::vector<std::string> inbox;
    {
      Lock l;
      inbox.swap(gBleInbox);
    }
    for (auto& msg : inbox) {
      if (msg.find("\"hello\"") != std::string::npos) logf(TAG, "BLE: the app said hello");
      std::vector<std::string> out;
      api::handle(msg.data(), msg.size(), bleClient, out);
      for (auto& s : out) bleSend(s);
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
    if (pending && millis() - lastPush > 80 && (gAuthedWs > 0 || gBleConn)) {
      pending = false;
      lastPush = millis();
      auto msg = std::make_shared<const std::string>(api::state(m));
      wsBroadcast(msg);
      bleSend(*msg);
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
bool bleConnected() { return gBleConn; }
uint32_t blePasskey() { return gPasskey.load(); }

}  // namespace net
