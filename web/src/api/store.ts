// App state: the link to the knob, what the knob last sent, and the
// commands the UI sends. Components read it through useStore().
import { useEffect, useReducer } from "preact/hooks";
import { BleLink, type Link, type LinkKind, WsLink, wifiAvailable } from "./links";
import { G, type Incoming, type Meta, type Outgoing, type State } from "./types";

export type View = "connect" | "main";

export interface Toast {
  msg: string;
  color: string;
  id: number;
}

const PIN_KEY = "tonexknob.pin";
const LINK_KEY = "tonexknob.link"; // last link ("wifi" / "ble"), resumed on reload
const BLE_KEY = "tonexknob.ble"; // id of the knob picked over Bluetooth
const RESUME_MS = 10000; // give up reconnecting to a remembered knob
const ASK_AGAIN_MS = 2000; // ask again for a state or definitions that went missing
const HOLD_MS = 600; // ignore the knob's echo of a value the user is moving
const SEND_EVERY_MS = 40; // coalesce slider moves
const TOAST_MS = 1600;

export const colors = { accent: "#22d3ee", good: "#34e07a", bad: "#ff4053" };

class Store {
  view: View = "connect";
  /** Status or error on the connect view. */
  connectMsg = "";
  link: Link | null = null;
  fw = "";
  meta: Meta | null = null;
  st: State | null = null;
  toast: Toast | null = null;
  /** Chrome's install prompt, when the hosted app can be installed. */
  installPrompt: BeforeInstallPromptEvent | null = null;

  private want: LinkKind | null = null; // reconnect target
  private busy = new Map<string, number>(); // "p3" / "g0" -> hold until
  private pending = new Map<string, Outgoing>();
  private flushTimer = 0;
  private askTimer = 0;
  private attempt = 0; // the latest connect(); an older one that finishes late gives up
  private toastTimer = 0;
  private listeners = new Set<() => void>();

  subscribe(fn: () => void) {
    this.listeners.add(fn);
    return () => {
      this.listeners.delete(fn);
    };
  }

  private emit() {
    for (const fn of this.listeners) fn();
  }

  get ready(): boolean {
    return !!this.st?.ready && !!this.st.slots;
  }

  get savedPin(): string {
    return localStorage.getItem(PIN_KEY) || "";
  }

  // ------------------------------------------------------------ links --
  /** At start: reconnects the way the last visit was connected, so a
   * reload doesn't go back to the connect view. Over Bluetooth this needs
   * the browser to let the site reuse the knob without the picker. */
  async resume() {
    const kind = localStorage.getItem(LINK_KEY);
    if (kind === "wifi" && wifiAvailable && /^\d{6}$/.test(this.savedPin)) {
      await this.connect("wifi", this.savedPin);
    } else if (kind === "ble") {
      this.connectMsg = "Reconnecting over Bluetooth...";
      this.emit();
      const dev = await BleLink.remembered(localStorage.getItem(BLE_KEY) || "");
      if (dev) await this.connect("ble", "", dev);
      if (!this.link) {
        this.connectMsg = "Tap Connect over Bluetooth to reconnect.";
        this.emit();
      }
    }
  }

  async connect(kind: LinkKind, pin = "", device: BluetoothDevice | null = null) {
    if (kind === "wifi" && !/^\d{6}$/.test(pin)) {
      this.connectMsg = "Enter the 6-digit PIN";
      this.emit();
      return;
    }
    this.link?.close();
    const attempt = ++this.attempt;
    this.connectMsg = "Connecting...";
    this.emit();
    const onMessage = (m: Incoming) => this.onMessage(m);
    const onClose = () => this.onClosed(link, pin);
    const link: Link = kind === "wifi" ? new WsLink(onMessage, onClose) : new BleLink(onMessage, onClose, device);
    try {
      const opening = link.open();
      // A remembered knob that is off or out of range: don't wait forever.
      await (device
        ? Promise.race([
            opening,
            new Promise((_, no) => setTimeout(() => no(new Error("The knob didn't answer")), RESUME_MS)),
          ])
        : opening);
    } catch (e) {
      link.close();
      if (attempt !== this.attempt) return;
      this.connectMsg = e instanceof Error && e.message ? e.message : "Connection failed";
      this.emit();
      return;
    }
    if (attempt !== this.attempt) {
      link.close(); // cancelled (cancelConnect) or replaced while opening
      return;
    }
    this.link = link;
    this.want = kind;
    if (pin) localStorage.setItem(PIN_KEY, pin);
    localStorage.setItem(LINK_KEY, kind);
    if (link instanceof BleLink) localStorage.setItem(BLE_KEY, link.deviceId);
    // Over Bluetooth the pairing authenticates the link; the knob ignores the PIN.
    link.send({ cmd: "hello", pin });
    this.emit();
  }

  /** Stops a connect still opening, and clears the connect view's message. */
  cancelConnect() {
    this.attempt++;
    this.connectMsg = "";
    this.emit();
  }

  /** `forget`: the user disconnected (or the PIN was refused): a reload
   * stays on the connect view. */
  disconnect(msg = "", forget = false) {
    if (forget) localStorage.removeItem(LINK_KEY);
    this.want = null;
    this.link?.close();
    this.link = null;
    this.view = "connect";
    this.connectMsg = msg;
    this.emit();
  }

  private onClosed(link: Link, pin: string) {
    if (link !== this.link) return;
    this.link = null;
    if (this.want === "wifi") {
      setTimeout(() => {
        if (!this.link && this.want === "wifi") this.connect("wifi", pin);
      }, 1500);
    } else if (this.want) {
      this.disconnect("Bluetooth disconnected");
      return;
    }
    this.emit();
  }

  private onMessage(m: Incoming) {
    switch (m.type) {
      case "error":
        if (/PIN|attempts|hello/.test(m.msg)) {
          this.disconnect(m.msg, true);
          return;
        }
        this.showToast(m.msg, colors.bad);
        return;
      case "hello":
        this.fw = m.fw;
        this.view = "main";
        this.watchMissing();
        break;
      case "meta":
        this.meta = m;
        break;
      case "state":
        this.applyState(m);
        break;
    }
    this.emit();
  }

  /** The definitions (volume, chain) come once after hello, and a state only
   * when something changes (with no pedal: never again). Over Bluetooth a
   * message spans dozens of notifications, and one lost notification loses
   * it: until both are here, ask again. */
  private watchMissing() {
    clearInterval(this.askTimer);
    this.askTimer = window.setInterval(() => {
      if (!this.link) return clearInterval(this.askTimer);
      if (!this.meta) this.send({ cmd: "meta" });
      if (!this.st) this.send({ cmd: "state" });
      if (this.meta && this.st) clearInterval(this.askTimer);
    }, ASK_AGAIN_MS);
  }

  /** Takes a new state, keeping the values the user is still moving. */
  private applyState(next: State) {
    const prev = this.st;
    const now = performance.now();
    for (const [key, until] of this.busy) {
      if (until < now) {
        this.busy.delete(key);
        continue;
      }
      const id = Number(key.slice(1));
      if (key[0] === "p" && next.params && prev?.params) next.params[id] = prev.params[id];
      if (key[0] === "g" && next.globals && prev?.globals) next.globals[id] = prev.globals[id];
    }
    this.st = next;
  }

  // --------------------------------------------------------- commands --
  send(msg: Outgoing) {
    this.link?.send(msg);
  }

  private sendSoon(key: string, msg: Outgoing) {
    this.pending.set(key, msg);
    if (this.flushTimer) return;
    this.flushTimer = window.setTimeout(() => {
      this.flushTimer = 0;
      for (const m of this.pending.values()) this.send(m);
      this.pending.clear();
    }, SEND_EVERY_MS);
  }

  private hold(key: string) {
    this.busy.set(key, performance.now() + HOLD_MS);
  }

  setParam(id: number, value: number) {
    this.hold("p" + id);
    if (this.st?.params) this.st.params[id] = value;
    this.sendSoon("p" + id, { cmd: "param", id, value });
    this.emit();
  }

  setGlobal(id: number, value: number) {
    this.hold("g" + id);
    if (this.st?.globals) this.st.globals[id] = value;
    this.sendSoon("g" + id, { cmd: "global", id, value });
    this.emit();
  }

  selectSlot(slot: number) {
    if (!this.st || !this.ready) return;
    this.send({ cmd: "slot", slot });
    this.st.current = slot;
    this.emit();
  }

  loadPreset(slot: number, preset: number) {
    this.send({ cmd: "load", slot, preset });
    this.showToast(`${"ABC"[slot]}: ${this.st?.names[preset] || "preset " + (preset + 1)}`, this.st?.colors[preset]);
  }

  toggleBypass() {
    if (!this.ready || !this.st?.globals) return;
    const v = this.st.globals[G.BYPASS] >= 0.5 ? 0 : 1;
    this.setGlobal(G.BYPASS, v);
    this.showToast(v ? "Bypassed" : "Active", v ? colors.bad : colors.good);
  }

  resync() {
    this.send({ cmd: "resync" });
    this.showToast("Resyncing...");
  }

  /** Opens Bluetooth pairing on the hub for one new device. */
  pairOpen() {
    this.send({ cmd: "pair", action: "open" });
  }

  pairStop() {
    this.send({ cmd: "pair", action: "stop" });
  }

  forgetDevice(addr: string, random: boolean) {
    this.send({ cmd: "pair", action: "forget", addr, random });
    this.showToast("Device forgotten");
  }

  setInstallPrompt(e: BeforeInstallPromptEvent | null) {
    this.installPrompt = e;
    this.emit();
  }

  async install() {
    const e = this.installPrompt;
    if (!e) return;
    await e.prompt();
    if ((await e.userChoice).outcome === "accepted") this.setInstallPrompt(null);
  }

  showToast(msg: string, color = colors.accent) {
    this.toast = { msg, color, id: (this.toast?.id ?? 0) + 1 };
    clearTimeout(this.toastTimer);
    this.toastTimer = window.setTimeout(() => {
      this.toast = null;
      this.emit();
    }, TOAST_MS);
    this.emit();
  }
}

export const store = new Store();
export type { Store };

/** Re-renders the calling component whenever the store changes. */
export function useStore(): Store {
  const [, tick] = useReducer((n: number) => n + 1, 0);
  useEffect(() => store.subscribe(() => tick(0)), []);
  return store;
}
