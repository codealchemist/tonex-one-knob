// First screen: connect over Wi-Fi (PIN) or Bluetooth (pairing code).
import { useEffect, useState } from "preact/hooks";
import type { Store } from "../api/store";

// The knob serves this page over plain http (as do tools/web_bridge.py and
// the Vite dev server). Hosted over https (Netlify) the knob's WebSocket is
// out of reach, so that copy is Bluetooth only: no PIN, pairing does the job.
const servedByKnob = location.protocol === "http:" && !!location.host;

// The QR code on the knob opens http://192.168.4.1/#pin=123456
const hashPin = location.hash.match(/pin=(\d{6})/)?.[1] ?? "";

export function ConnectView({ store }: { store: Store }) {
  const [pin, setPin] = useState(() => hashPin || store.savedPin);
  const ble = !!navigator.bluetooth;

  useEffect(() => {
    if (!hashPin) return;
    history.replaceState(null, "", location.pathname);
    if (servedByKnob) store.connect("wifi", hashPin);
  }, []);

  const bleNote = ble
    ? ""
    : window.isSecureContext
      ? "This browser has no Web Bluetooth. Use Chrome on Android."
      : "Bluetooth needs this page opened over https (or installed); over the knob's Wi-Fi, use Connect over Wi-Fi.";

  return (
    <section class="wrap narrow connect">
      <h1>ToneX One Knob</h1>
      <p>Control your ToneX One from this {matchMedia("(pointer: coarse)").matches ? "phone" : "browser"}.</p>
      {servedByKnob && (
        <div>
          <label for="pin" class="label">
            PIN from the knob's screen
          </label>
          <input
            id="pin"
            class="pin"
            inputMode="numeric"
            autoComplete="one-time-code"
            maxLength={6}
            placeholder="------"
            value={pin}
            onInput={(e) => setPin(e.currentTarget.value.trim())}
            onKeyDown={(e) => e.key === "Enter" && store.connect("wifi", pin)}
          />
        </div>
      )}
      <div class="err" role="alert">
        {store.connectMsg}
      </div>
      <div class="stack">
        {servedByKnob && (
          <button class="btn primary wide" onClick={() => store.connect("wifi", pin)}>
            Connect over Wi-Fi
          </button>
        )}
        <button
          class={servedByKnob ? "btn wide" : "btn primary wide"}
          disabled={!ble}
          onClick={() => store.connect("ble")}
        >
          Connect over Bluetooth
        </button>
      </div>
      {bleNote && <div class="note">{bleNote}</div>}
      {store.installPrompt && (
        <button class="btn wide gap-top" onClick={() => store.install()}>
          Install app
        </button>
      )}
      <p class="note">
        {servedByKnob
          ? "On the knob: Settings › Connect phone shows the Wi-Fi password, this page's address and the PIN."
          : "The first time, Android asks for a pairing code: the knob shows it. For Wi-Fi instead, join the knob's network and open the address in Settings › Connect phone."}
      </p>
    </section>
  );
}
