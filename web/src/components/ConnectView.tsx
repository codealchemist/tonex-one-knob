// First screen: pick how to reach the knob, then (Wi-Fi only) the PIN.
// Bluetooth needs no PIN: pairing (a code on the knob, once) does the job.
import { useEffect, useRef, useState } from "preact/hooks";
import { wifiAvailable } from "../api/links";
import type { Store } from "../api/store";

// The QR code on the knob opens http://192.168.4.1/#pin=123456
const hashPin = location.hash.match(/pin=(\d{6})/)?.[1] ?? "";

export function ConnectView({ store }: { store: Store }) {
  // "pin": the Wi-Fi step, also while connecting with a saved or QR PIN, and
  // after the knob refused one (a reload with an old saved PIN too), so the
  // message sits next to the field to correct it.
  const [step, setStep] = useState<"choose" | "pin">(() =>
    wifiAvailable && (hashPin || /PIN|attempts/.test(store.connectMsg)) ? "pin" : "choose",
  );
  const [pin, setPin] = useState(() => hashPin || store.savedPin);
  const ble = !!navigator.bluetooth;

  useEffect(() => {
    if (!hashPin) return;
    history.replaceState(null, "", location.pathname);
    if (wifiAvailable) store.connect("wifi", hashPin);
  }, []);

  const wifi = () => {
    setStep("pin");
    if (/^\d{6}$/.test(pin)) store.connect("wifi", pin);
    else store.cancelConnect(); // a message from before belongs to the other step
  };

  return (
    <section class="wrap narrow connect">
      <h1>ToneX One Knob</h1>
      {step === "choose" ? (
        <Choose store={store} ble={ble} onWifi={wifi} />
      ) : (
        <Pin
          store={store}
          pin={pin}
          setPin={setPin}
          onBack={() => {
            store.cancelConnect();
            setStep("choose");
          }}
        />
      )}
      {store.installPrompt && (
        <button class="btn wide gap-top" onClick={() => store.install()}>
          Install app
        </button>
      )}
    </section>
  );
}

function Choose({ store, ble, onWifi }: { store: Store; ble: boolean; onWifi: () => void }) {
  const bleNote = ble
    ? ""
    : window.isSecureContext
      ? "This browser has no Web Bluetooth. Use Chrome on Android."
      : "Bluetooth needs this page opened over https (or installed). Over the knob's Wi-Fi, use Wi-Fi.";
  return (
    <>
      <p>Control your ToneX One from this {matchMedia("(pointer: coarse)").matches ? "phone" : "browser"}.</p>
      <div class="err" role="alert">
        {store.connectMsg}
      </div>
      <div class="stack">
        {wifiAvailable && (
          <button class="btn primary wide" onClick={onWifi}>
            Connect over Wi-Fi
          </button>
        )}
        <button
          class={wifiAvailable ? "btn wide" : "btn primary wide"}
          disabled={!ble}
          onClick={() => store.connect("ble")}
        >
          Connect over Bluetooth
        </button>
      </div>
      {bleNote && <div class="note">{bleNote}</div>}
      <p class="note">
        {wifiAvailable
          ? "Bluetooth: the first time, Android asks for a pairing code; the knob shows it."
          : "The first time, Android asks for a pairing code: the knob shows it. For Wi-Fi instead, join the knob's network and open the address in Settings › Connect phone."}
      </p>
    </>
  );
}

interface PinProps {
  store: Store;
  pin: string;
  setPin: (pin: string) => void;
  onBack: () => void;
}

function Pin({ store, pin, setPin, onBack }: PinProps) {
  const input = useRef<HTMLInputElement>(null);
  const connecting = store.connectMsg === "Connecting...";
  useEffect(() => {
    if (!connecting) input.current?.focus();
  }, [connecting]);
  return (
    <>
      <p>Connect over Wi-Fi with the PIN from the knob's screen.</p>
      <label for="pin" class="label">
        PIN
      </label>
      <input
        id="pin"
        ref={input}
        class="pin"
        inputMode="numeric"
        autoComplete="one-time-code"
        maxLength={6}
        placeholder="------"
        value={pin}
        onInput={(e) => setPin(e.currentTarget.value.trim())}
        onKeyDown={(e) => e.key === "Enter" && store.connect("wifi", pin)}
      />
      <div class="err" role="alert">
        {store.connectMsg}
      </div>
      <div class="stack">
        <button class="btn primary wide" disabled={connecting} onClick={() => store.connect("wifi", pin)}>
          Connect
        </button>
        <button class="btn wide" onClick={onBack}>
          Back
        </button>
      </div>
      <p class="note">On the knob: Settings › Connect phone shows the Wi-Fi password, this page's address and the PIN.</p>
    </>
  );
}
