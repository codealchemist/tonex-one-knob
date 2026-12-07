// Bluetooth devices paired with the knob (Pedal settings): the list, Forget,
// and on the hub (fixed code, no screen) the pairing window: "Pair a new
// device" opens it for one device, 2 minutes; it also opens by itself while
// nothing is paired.
import { useEffect, useRef, useState } from "preact/hooks";
import type { Store } from "../api/store";
import type { Bond, Pairing } from "../api/types";

const LAST: Record<string, string> = {
  paired: "A new device paired.",
  done: "Pairing closed after the new devices paired.",
  "timed out": "Pairing closed: no device paired in time.",
  stopped: "Pairing stopped.",
  full: "Pairing closed: every place is taken.",
  "too many wrong codes": "Pairing closed after 3 wrong codes.",
};

/** Seconds left in the window, counted down here between the knob's
 * messages (it sends one only when something changes). */
function useCountdown(p: Pairing): number {
  const at = useRef({ left: p.left, t: Date.now() });
  const [, tick] = useState(0);
  if (at.current.left !== p.left) at.current = { left: p.left, t: Date.now() };
  const open = p.mode === "auto" || p.mode === "request";
  useEffect(() => {
    if (!open || !p.left) return;
    const t = setInterval(() => tick((n) => n + 1), 1000);
    return () => clearInterval(t);
  }, [open, p.left]);
  return Math.max(0, at.current.left - Math.floor((Date.now() - at.current.t) / 1000));
}

export function PairingCard({ store }: { store: Store }) {
  const p = store.st?.pair;
  if (!p) return null;
  return (
    <>
      <h2>Bluetooth devices</h2>
      <div class="card">
        {p.bonds.length ? (
          p.bonds.map((b) => <BondRow key={b.addr} store={store} bond={b} />)
        ) : (
          <div class="ctl">
            <div class="row">
              <span class="name">No paired devices</span>
            </div>
          </div>
        )}
        <div class="ctl">
          <div class="hint">
            {p.bonds.length} of {p.max} places used.
            {p.fixed ? "" : " New devices pair with the code this knob shows on its screen."}
          </div>
        </div>
      </div>
      {p.fixed && <Window store={store} p={p} />}
    </>
  );
}

function BondRow({ store, bond }: { store: Store; bond: Bond }) {
  const forget = () => {
    const msg = bond.on
      ? "Forget this connected device? If it's this phone or computer, the app disconnects, and it has to pair again (forget the knob in its Bluetooth settings too)."
      : "Forget this device? It has to pair again to connect (forget the knob in its Bluetooth settings too).";
    if (confirm(msg)) store.forgetDevice(bond.addr, bond.random);
  };
  return (
    <div class="ctl">
      <div class="row">
        <span class="name mono">{bond.addr}</span>
        {bond.on && <span class="tag">Connected</span>}
        <button class="btn small" onClick={forget} aria-label={`Forget ${bond.addr}`}>
          Forget
        </button>
      </div>
    </div>
  );
}

function Window({ store, p }: { store: Store; p: Pairing }) {
  const left = useCountdown(p);
  const open = p.mode === "auto" || p.mode === "request";
  const full = p.bonds.length >= p.max;
  return (
    <div class="card gap-top" role="status">
      {open ? (
        <>
          <div class="wtitle">Pairing open</div>
          <div class="hint">
            On the new device (the touch screen, or a phone in this app), connect to the knob and enter its pairing
            code, the one set in the hub's .env when it was built.
            {p.mode === "auto" && !p.left ? " Open until a device pairs: nothing is paired yet." : ""}
            {p.mode === "auto" && p.left ? " Room for another device, then it closes." : ""}
            {p.mode === "request" ? " Closes when one device has paired." : ""}
          </div>
          <div class="ctl">
            <div class="row">
              <span class="name">{p.left ? "Closes in" : "Closes"}</span>
              <span class="val">{p.left ? `${Math.floor(left / 60)}:${String(left % 60).padStart(2, "0")}` : "after pairing"}</span>
            </div>
            {p.fails > 0 && (
              <div class="row">
                <span class="name">Wrong codes</span>
                <span class="val">{p.fails} of 3</span>
              </div>
            )}
          </div>
          <button class="btn wide" onClick={() => store.pairStop()}>
            Stop pairing
          </button>
        </>
      ) : (
        <>
          <div class="hint">
            Pairing is closed: no new device can pair.
            {LAST[p.last] ? ` ${LAST[p.last]}` : ""}
          </div>
          <button class="btn wide primary gap-top" disabled={full} onClick={() => store.pairOpen()}>
            Pair a new device
          </button>
          {full && <div class="hint gap-top">Every place is taken: forget a device first.</div>}
        </>
      )}
    </div>
  );
}
