// Main screen: header, slots A/B/C, live preset, volume, signal chain.
import type { Store } from "../api/store";
import { colors } from "../api/store";
import { G, SLOTS } from "../api/types";
import { tones } from "../lib/color";
import { presetNo } from "../lib/format";
import { Chain } from "./Chain";
import { Control } from "./Control";
import { GearIcon } from "./icons";

const SLOT_COLOR = ["#ff7a1a", "#29a8ff", "#b57bff"];

interface Props {
  store: Store;
  onPresets: () => void;
  onSettings: () => void;
}

export function MainView({ store, onPresets, onSettings }: Props) {
  const { st, meta } = store;
  const ready = store.ready;
  return (
    <section>
      <Header store={store} onSettings={onSettings} />
      <div class="wrap layout">
        <div class="col">
          {st && !ready && (
            <div class="banner">
              {st.phase === "disconnected" ? "The pedal isn't connected to the knob." : "Syncing with the pedal..."}
            </div>
          )}
          <Slots store={store} onPresets={onPresets} />
          <PresetCard store={store} onPresets={onPresets} />
          <h2>Volume</h2>
          <div class="card">
            {meta && st?.globals && (
              <Control
                def={meta.globals[G.VOLUME]}
                label="Master volume"
                value={st.globals[G.VOLUME]}
                onChange={(v) => store.setGlobal(G.VOLUME, v)}
                accent={colors.accent}
              />
            )}
          </div>
        </div>
        <div class="col">
          <h2>Signal chain</h2>
          <Chain store={store} />
        </div>
      </div>
    </section>
  );
}

function Header({ store, onSettings }: { store: Store; onSettings: () => void }) {
  const { link, st } = store;
  const bypassed = store.ready && !!st?.globals && st.globals[G.BYPASS] >= 0.5;
  const dot = !link ? "bad" : st?.ready ? "good" : "warn";
  return (
    <header>
      <div class="wrap">
        <div>
          <div class="brand">TONEX ONE</div>
          <div class="link">
            <span class={`dot ${dot}`} />
            <span>
              {link ? link.name : "Offline"}
              {st?.sim ? " - simulator" : ""}
            </span>
          </div>
        </div>
        <div class="spacer" />
        <button class={bypassed ? "bypass on" : "bypass"} aria-pressed={bypassed} onClick={() => store.toggleBypass()}>
          BYPASS
        </button>
        <button class="iconbtn" aria-label="Pedal settings" onClick={onSettings}>
          <GearIcon />
        </button>
      </div>
    </header>
  );
}

function Slots({ store, onPresets }: { store: Store; onPresets: () => void }) {
  const { st } = store;
  const ready = store.ready;
  return (
    <div class="slots">
      {SLOTS.map((letter, i) => {
        const p = ready && st?.slots ? st.slots[i] : -1;
        const live = ready && st?.current === i;
        return (
          <button
            key={letter}
            class={live ? "slot is-live" : "slot"}
            style={tones(p >= 0 ? st?.colors[p] : SLOT_COLOR[i])}
            aria-label={`Slot ${letter}${live ? ", live" : ""}`}
            onClick={() => (live ? onPresets() : store.selectSlot(i))}
          >
            <div class="top">
              <span class="letter">{letter}</span>
              <span class="num">{p >= 0 ? presetNo(p) : "--"}</span>
            </div>
            <div class="name">{p >= 0 ? st?.names[p] || "..." : ""}</div>
            <div class="live">{live ? "LIVE" : ""}</div>
          </button>
        );
      })}
    </div>
  );
}

function PresetCard({ store, onPresets }: { store: Store; onPresets: () => void }) {
  const { st } = store;
  const slot = st?.current ?? 0;
  const p = store.ready && st?.slots ? st.slots[slot] : -1;
  return (
    <div class="card preset" style={p >= 0 ? tones(st?.colors[p]) : undefined}>
      <div class="swatch" />
      <div class="info">
        <div class="label">{p >= 0 ? `Slot ${SLOTS[slot]}  ·  preset ${presetNo(p)}` : "Live preset"}</div>
        <div class="title">{p >= 0 ? st?.names[p] || "..." : "-"}</div>
      </div>
      <button class="btn" onClick={onPresets} disabled={!store.ready}>
        Change
      </button>
    </div>
  );
}
