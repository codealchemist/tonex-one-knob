// Transports to the knob. Both carry the same JSON messages.
import type { Incoming, Outgoing } from "./types";

export type LinkKind = "wifi" | "ble";

export interface Link {
  readonly kind: LinkKind;
  readonly name: string;
  open(): Promise<void>;
  send(msg: Outgoing): void;
  close(): void;
}

type OnMessage = (msg: Incoming) => void;
type OnClose = () => void;

/** What arrived over the current and earlier links, for diagnostics. */
export const linkStats = { messages: 0, lost: 0, lastAt: 0 };

function parse(text: string, onMessage: OnMessage) {
  let msg: Incoming;
  try {
    msg = JSON.parse(text) as Incoming;
  } catch {
    // A message cut short (a lost Bluetooth notification): the app asks
    // again for what it misses.
    console.warn(`dropped a message that isn't JSON (${text.length} bytes): ${text.slice(0, 60)}`);
    linkStats.lost++;
    return;
  }
  linkStats.messages++;
  linkStats.lastAt = Date.now();
  onMessage(msg);
}

/** The knob serves this page over plain http (as do tools/web_bridge.py and
 * the Vite dev server). Hosted over https (Netlify) the knob's WebSocket is
 * out of reach, so that copy is Bluetooth only. */
export const wifiAvailable = location.protocol === "http:" && !!location.host;

/** WebSocket at /ws on the page's own host: the knob, or the dev bridge. */
export class WsLink implements Link {
  readonly kind = "wifi";
  readonly name = "Wi-Fi";
  private ws: WebSocket | null = null;

  constructor(
    private onMessage: OnMessage,
    private onClose: OnClose,
  ) {}

  open(): Promise<void> {
    return new Promise((resolve, reject) => {
      const proto = location.protocol === "https:" ? "wss:" : "ws:";
      const ws = new WebSocket(`${proto}//${location.host}/ws`);
      this.ws = ws;
      ws.onopen = () => resolve();
      ws.onerror = () => reject(new Error("Can't reach the knob over Wi-Fi"));
      ws.onmessage = (e) => parse(String(e.data), this.onMessage);
      ws.onclose = () => this.onClose();
    });
  }

  send(msg: Outgoing) {
    if (this.ws && this.ws.readyState === WebSocket.OPEN) this.ws.send(JSON.stringify(msg));
  }

  close() {
    if (!this.ws) return;
    this.ws.onclose = null;
    this.ws.close();
  }
}

// Nordic-UART-style service of src/net/net.cpp.
const SVC = "6e400001-b5a3-f393-e0a9-7a6b6e6f6e65";
const RX = "6e400002-b5a3-f393-e0a9-7a6b6e6f6e65"; // phone -> knob
const TX = "6e400003-b5a3-f393-e0a9-7a6b6e6f6e65"; // knob -> phone (notify)
const CHUNK = 180; // fits the default 247-byte MTU

/** Bluetooth LE: newline-terminated JSON lines over two characteristics. */
export class BleLink implements Link {
  readonly kind = "ble";
  readonly name = "Bluetooth";
  private dev: BluetoothDevice | null = null;
  private rx: BluetoothRemoteGATTCharacteristic | null = null;
  private buf = "";
  private queue: Promise<void> = Promise.resolve();
  private dec = new TextDecoder();
  private enc = new TextEncoder();

  constructor(
    private onMessage: OnMessage,
    private onClose: OnClose,
    /** a device chosen before (remembered()); otherwise open() shows the picker */
    private known: BluetoothDevice | null = null,
  ) {}

  /** The knob picked on an earlier visit, if the browser lets this site use
   * it again without the picker (Chrome's getDevices()). */
  static async remembered(id: string): Promise<BluetoothDevice | null> {
    if (!id || !navigator.bluetooth?.getDevices) return null;
    try {
      return (await navigator.bluetooth.getDevices()).find((d) => d.id === id) ?? null;
    } catch {
      return null;
    }
  }

  get deviceId(): string {
    return this.dev?.id ?? "";
  }

  async open() {
    if (!navigator.bluetooth) throw new Error("This browser has no Web Bluetooth");
    const dev = this.known ?? (await navigator.bluetooth.requestDevice({ filters: [{ services: [SVC] }] }));
    this.dev = dev;
    dev.addEventListener("gattserverdisconnected", () => this.onClose());
    if (!dev.gatt) throw new Error("Bluetooth device has no GATT server");
    const gatt = await dev.gatt.connect();
    const svc = await gatt.getPrimaryService(SVC);
    this.rx = await svc.getCharacteristic(RX);
    const tx = await svc.getCharacteristic(TX);
    tx.addEventListener("characteristicvaluechanged", () => {
      if (!tx.value) return;
      this.buf += this.dec.decode(tx.value, { stream: true });
      let i: number;
      while ((i = this.buf.indexOf("\n")) >= 0) {
        const line = this.buf.slice(0, i);
        this.buf = this.buf.slice(i + 1);
        parse(line, this.onMessage);
      }
    });
    await tx.startNotifications(); // the first time, this starts pairing (code on the knob)
  }

  send(msg: Outgoing) {
    const rx = this.rx;
    if (!rx) return;
    const data = this.enc.encode(JSON.stringify(msg) + "\n");
    // Writes must not overlap.
    this.queue = this.queue
      .then(async () => {
        for (let i = 0; i < data.length; i += CHUNK) await rx.writeValueWithResponse(data.slice(i, i + CHUNK));
      })
      .catch(() => {});
  }

  close() {
    if (this.dev?.gatt?.connected) this.dev.gatt.disconnect();
  }
}
