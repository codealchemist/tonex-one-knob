#include "tonex/usb_transport.h"

#include <Arduino.h>
#include <esp_heap_caps.h>
#include <freertos/idf_additions.h>
#include <freertos/stream_buffer.h>
#include <usb/usb_helpers.h>
#include <usb/usb_host.h>

#include <cstring>

#include "log.h"
#include "tonex/protocol.h"

namespace {

constexpr const char* TAG = "USB";
constexpr size_t kInXferSize = 2048;   // multiple of the 64-byte MPS
constexpr size_t kOutXferSize = 512;
constexpr size_t kRxBufferSize = 16384;

usb_host_client_handle_t gClient = nullptr;
usb_device_handle_t gDev = nullptr;
usb_transfer_t* gIn = nullptr;
usb_transfer_t* gOut = nullptr;
usb_transfer_t* gCtrl = nullptr;
StreamBufferHandle_t gRx = nullptr;
SemaphoreHandle_t gOutDone = nullptr;
SemaphoreHandle_t gOutLock = nullptr;
SemaphoreHandle_t gCtrlDone = nullptr;

volatile uint8_t gNewAddr = 0;
volatile bool gGone = false;
volatile bool gConnected = false;
volatile bool gInFlight = false;
volatile bool gInRetry = false;
volatile uint32_t gConnId = 0;
uint8_t gDataIf = 0xFF, gCommIf = 0, gEpIn = 0, gEpOut = 0;
char gStatus[64] = "Starting USB host";

void setStatus(const char* s) {
  snprintf(gStatus, sizeof gStatus, "%s", s);
  logf(TAG, "%s", s);
}

void clientEventCb(const usb_host_client_event_msg_t* msg, void*) {
  if (msg->event == USB_HOST_CLIENT_EVENT_NEW_DEV) {
    gNewAddr = msg->new_dev.address;
  } else if (msg->event == USB_HOST_CLIENT_EVENT_DEV_GONE) {
    if (msg->dev_gone.dev_hdl == gDev) gGone = true;
  }
}

void inCb(usb_transfer_t* t) {
  if (t->status == USB_TRANSFER_STATUS_COMPLETED) {
    if (t->actual_num_bytes > 0) {
      const size_t sent = xStreamBufferSend(gRx, t->data_buffer, t->actual_num_bytes, 0);
      if (sent < static_cast<size_t>(t->actual_num_bytes)) logf(TAG, "rx buffer full, dropped %d bytes", t->actual_num_bytes - static_cast<int>(sent));
    }
    if (gConnected && !gGone && usb_host_transfer_submit(t) == ESP_OK) return;
  } else if (t->status != USB_TRANSFER_STATUS_NO_DEVICE && t->status != USB_TRANSFER_STATUS_CANCELED && !gGone) {
    // Transient error: resubmit from the client loop rather than spin here.
    gInRetry = true;
  }
  gInFlight = false;
}

void outCb(usb_transfer_t*) { xSemaphoreGive(gOutDone); }
void ctrlCb(usb_transfer_t*) { xSemaphoreGive(gCtrlDone); }

// Waits for a transfer callback that this same task delivers, by pumping
// the client's events meanwhile.
bool pumpUntil(SemaphoreHandle_t sem, uint32_t timeoutMs) {
  const uint32_t start = millis();
  while (millis() - start < timeoutMs) {
    if (xSemaphoreTake(sem, 0) == pdTRUE) return true;
    usb_host_client_handle_events(gClient, pdMS_TO_TICKS(5));
  }
  return xSemaphoreTake(sem, 0) == pdTRUE;
}

bool controlOut(uint8_t bRequest, uint16_t wValue, const uint8_t* data, uint16_t len) {
  auto* setup = reinterpret_cast<usb_setup_packet_t*>(gCtrl->data_buffer);
  setup->bmRequestType = USB_BM_REQUEST_TYPE_DIR_OUT | USB_BM_REQUEST_TYPE_TYPE_CLASS | USB_BM_REQUEST_TYPE_RECIP_INTERFACE;
  setup->bRequest = bRequest;
  setup->wValue = wValue;
  setup->wIndex = gCommIf;
  setup->wLength = len;
  if (len) memcpy(gCtrl->data_buffer + sizeof(usb_setup_packet_t), data, len);
  gCtrl->num_bytes = sizeof(usb_setup_packet_t) + len;
  gCtrl->device_handle = gDev;
  gCtrl->bEndpointAddress = 0;
  gCtrl->callback = ctrlCb;
  if (usb_host_transfer_submit_control(gClient, gCtrl) != ESP_OK) return false;
  if (!pumpUntil(gCtrlDone, 1000)) return false;
  return gCtrl->status == USB_TRANSFER_STATUS_COMPLETED;
}

// The pedal's full-speed descriptors declare 512-byte bulk endpoints, which
// is only legal at high speed, and the host stack refuses to open them.
// Same fix as the reference project (from esp32.com/viewtopic.php?t=30601):
// clamp them to 64 in the stored descriptor before claiming the interface.
void patchEndpointsAndFindCdc(const usb_config_desc_t* cfg) {
  gDataIf = 0xFF;
  gCommIf = 0;
  gEpIn = gEpOut = 0;
  int off = 0;
  uint8_t curIf = 0xFF, curAlt = 0, curClass = 0, inEp = 0, outEp = 0;
  auto finishInterface = [&]() {
    if (curIf != 0xFF && curAlt == 0 && inEp && outEp && gDataIf == 0xFF) {
      gDataIf = curIf;
      gEpIn = inEp;
      gEpOut = outEp;
    }
  };
  const usb_standard_desc_t* d = reinterpret_cast<const usb_standard_desc_t*>(cfg);
  while (d) {
    if (d->bDescriptorType == USB_B_DESCRIPTOR_TYPE_INTERFACE) {
      finishInterface();
      const auto* intf = reinterpret_cast<const usb_intf_desc_t*>(d);
      curIf = intf->bInterfaceNumber;
      curAlt = intf->bAlternateSetting;
      curClass = intf->bInterfaceClass;
      inEp = outEp = 0;
      logf(TAG, "  if %u alt %u class 0x%02X/0x%02X eps %u", curIf, curAlt, curClass, intf->bInterfaceSubClass,
           intf->bNumEndpoints);
      if (curClass == USB_CLASS_COMM && curAlt == 0) gCommIf = curIf;
    } else if (d->bDescriptorType == USB_B_DESCRIPTOR_TYPE_ENDPOINT) {
      auto* ep = const_cast<usb_ep_desc_t*>(reinterpret_cast<const usb_ep_desc_t*>(d));
      if (ep->wMaxPacketSize > 64 && (ep->bmAttributes & 0x03) != USB_BM_ATTRIBUTES_XFER_ISOC) {
        logf(TAG, "  ep 0x%02X wMaxPacketSize %u -> 64", ep->bEndpointAddress, ep->wMaxPacketSize);
        ep->wMaxPacketSize = 64;
      }
      if ((ep->bmAttributes & 0x03) == USB_BM_ATTRIBUTES_XFER_BULK) {
        if (ep->bEndpointAddress & 0x80) inEp = ep->bEndpointAddress;
        else outEp = ep->bEndpointAddress;
      }
    }
    d = usb_parse_next_descriptor(d, cfg->wTotalLength, &off);
  }
  finishInterface();
}

void closeDevice() {
  if (!gDev) return;
  gConnected = false;
  if (gInFlight) {
    usb_host_endpoint_halt(gDev, gEpIn);
    usb_host_endpoint_flush(gDev, gEpIn);
    const uint32_t start = millis();
    while (gInFlight && millis() - start < 500) usb_host_client_handle_events(gClient, pdMS_TO_TICKS(5));
    usb_host_endpoint_clear(gDev, gEpIn);
  }
  xSemaphoreTake(gOutLock, pdMS_TO_TICKS(1500));
  if (gDataIf != 0xFF) usb_host_interface_release(gClient, gDev, gDataIf);
  if (gIn) usb_host_transfer_free(gIn);
  if (gOut) usb_host_transfer_free(gOut);
  if (gCtrl) usb_host_transfer_free(gCtrl);
  gIn = gOut = gCtrl = nullptr;
  usb_host_device_close(gClient, gDev);
  gDev = nullptr;
  gGone = false;
  xStreamBufferReset(gRx);
  xSemaphoreGive(gOutLock);
  setStatus("ToneX disconnected");
}

void openDevice(uint8_t addr) {
  usb_device_handle_t dev;
  if (usb_host_device_open(gClient, addr, &dev) != ESP_OK) {
    setStatus("USB device open failed");
    return;
  }
  const usb_device_desc_t* dd = nullptr;
  usb_host_get_device_descriptor(dev, &dd);
  if (dd->idVendor != tonex::kUsbVid || dd->idProduct != tonex::kUsbPidToneXOne) {
    char s[64];
    snprintf(s, sizeof s, "Not a ToneX One (%04X:%04X)", dd->idVendor, dd->idProduct);
    setStatus(s);
    usb_host_device_close(gClient, dev);
    return;
  }
  gDev = dev;
  logf(TAG, "ToneX One found at address %u", addr);

  const usb_config_desc_t* cfg = nullptr;
  usb_host_get_active_config_descriptor(dev, &cfg);
  patchEndpointsAndFindCdc(cfg);
  if (gDataIf == 0xFF) {
    setStatus("ToneX: no CDC data interface");
    usb_host_device_close(gClient, dev);
    gDev = nullptr;
    return;
  }
  logf(TAG, "CDC comm if %u, data if %u (in 0x%02X, out 0x%02X)", gCommIf, gDataIf, gEpIn, gEpOut);

  esp_err_t err = usb_host_interface_claim(gClient, dev, gDataIf, 0);
  if (err != ESP_OK) {
    char s[64];
    snprintf(s, sizeof s, "ToneX: claim failed (%s)", esp_err_to_name(err));
    setStatus(s);
    usb_host_device_close(gClient, dev);
    gDev = nullptr;
    return;
  }
  usb_host_transfer_alloc(kInXferSize, 0, &gIn);
  usb_host_transfer_alloc(kOutXferSize, 0, &gOut);
  usb_host_transfer_alloc(sizeof(usb_setup_packet_t) + 16, 0, &gCtrl);

  // 115200 8N1, then DTR + RTS, as the pedal's CDC port expects.
  const uint8_t lineCoding[7] = {0x00, 0xC2, 0x01, 0x00, 0, 0, 8};
  if (!controlOut(0x20 /* SET_LINE_CODING */, 0, lineCoding, sizeof lineCoding))
    logf(TAG, "SET_LINE_CODING failed (continuing)");
  if (!controlOut(0x22 /* SET_CONTROL_LINE_STATE */, 0x0003, nullptr, 0))
    logf(TAG, "SET_CONTROL_LINE_STATE failed (continuing)");

  xStreamBufferReset(gRx);
  gIn->device_handle = dev;
  gIn->bEndpointAddress = gEpIn;
  gIn->callback = inCb;
  gIn->num_bytes = kInXferSize;
  gOut->device_handle = dev;
  gOut->bEndpointAddress = gEpOut;
  gOut->callback = outCb;

  gConnected = true;
  gInFlight = usb_host_transfer_submit(gIn) == ESP_OK;
  gConnId++;
  setStatus("ToneX One connected");
}

void hostDaemonTask(void*) {
  while (true) {
    uint32_t flags = 0;
    usb_host_lib_handle_events(portMAX_DELAY, &flags);
    if (flags & USB_HOST_LIB_EVENT_FLAGS_NO_CLIENTS) usb_host_device_free_all();
  }
}

void clientTask(void*) {
  usb_host_client_config_t cfg = {};
  cfg.is_synchronous = false;
  cfg.max_num_event_msg = 8;
  cfg.async.client_event_callback = clientEventCb;
  cfg.async.callback_arg = nullptr;
  ESP_ERROR_CHECK(usb_host_client_register(&cfg, &gClient));
  setStatus("Waiting for ToneX One");
  uint32_t lastPort = ~0u, lastCheck = 0;
  while (true) {
    usb_host_client_handle_events(gClient, pdMS_TO_TICKS(10));
    // The root port as the controller sees it (HPRT): port power, a device's
    // pull-up (connected) and the D+/D- line levels. Logged on change, to
    // tell a wiring problem from a device that doesn't answer.
    if (millis() - lastCheck > 200) {
      lastCheck = millis();
      const uint32_t hprt = *reinterpret_cast<volatile uint32_t*>(0x60080440);
      const uint32_t port = hprt & ((1u << 0) | (1u << 2) | (1u << 12));  // lines change with traffic
      if (port != lastPort) {
        lastPort = port;
        logf(TAG, "port: power %u, device %u, enabled %u, D+ %u, D- %u", (unsigned)((hprt >> 12) & 1),
             (unsigned)(hprt & 1), (unsigned)((hprt >> 2) & 1), (unsigned)((hprt >> 10) & 1),
             (unsigned)((hprt >> 11) & 1));
      }
    }
    if (gNewAddr) {
      const uint8_t a = gNewAddr;
      gNewAddr = 0;
      if (!gDev) openDevice(a);
    }
    if (gGone) closeDevice();
    if (gInRetry && gConnected && !gInFlight) {
      gInRetry = false;
      vTaskDelay(pdMS_TO_TICKS(10));
      usb_host_endpoint_clear(gDev, gEpIn);
      gInFlight = usb_host_transfer_submit(gIn) == ESP_OK;
    }
  }
}

}  // namespace

const char* UsbTransport::status() { return gStatus; }

bool UsbTransport::begin() {
  gRx = xStreamBufferCreateWithCaps(kRxBufferSize, 1, MALLOC_CAP_SPIRAM);  // internal RAM is for radios/DMA
  gOutDone = xSemaphoreCreateBinary();
  gCtrlDone = xSemaphoreCreateBinary();
  gOutLock = xSemaphoreCreateMutex();

  logDetachUsb();
  usb_host_config_t host = {};
  host.skip_phy_setup = false;
#ifdef CONFIG_USB_HOST_ENABLE_ENUM_FILTER_CALLBACK
  // With the filter enabled in the core's build, a missing callback means
  // "reject": every device then stops after its device descriptor, silently
  // (the warning is below the core's log level). Take every device, first
  // configuration; openDevice() picks the ToneX.
  host.enum_filter_cb = [](const usb_device_desc_t*, uint8_t* config) {
    *config = 1;
    return true;
  };
#endif
  host.intr_flags = ESP_INTR_FLAG_LEVEL1;
  const esp_err_t err = usb_host_install(&host);
  if (err != ESP_OK) {
    setStatus("usb_host_install failed");
    return false;
  }
  xTaskCreatePinnedToCore(hostDaemonTask, "usb_host", 4096, nullptr, 6, nullptr, 0);
  xTaskCreatePinnedToCore(clientTask, "usb_client", 6144, nullptr, 5, nullptr, 0);
  return true;
}

uint32_t UsbTransport::connectionId() const { return gConnId; }
bool UsbTransport::isConnected() const { return gConnected; }

bool UsbTransport::send(const uint8_t* data, size_t len) {
  if (!gConnected) return false;
  if (xSemaphoreTake(gOutLock, pdMS_TO_TICKS(1000)) != pdTRUE) return false;
  bool ok = true;
  while (len > 0 && ok && gConnected) {
    const size_t n = len > kOutXferSize ? kOutXferSize : len;
    memcpy(gOut->data_buffer, data, n);
    gOut->num_bytes = n;
    xSemaphoreTake(gOutDone, 0);
    ok = usb_host_transfer_submit(gOut) == ESP_OK && xSemaphoreTake(gOutDone, pdMS_TO_TICKS(1000)) == pdTRUE &&
         gOut->status == USB_TRANSFER_STATUS_COMPLETED;
    data += n;
    len -= n;
  }
  xSemaphoreGive(gOutLock);
  if (!ok) logf(TAG, "send failed");
  return ok;
}

size_t UsbTransport::read(uint8_t* out, size_t max, uint32_t waitMs) {
  return xStreamBufferReceive(gRx, out, max, pdMS_TO_TICKS(waitMs));
}
