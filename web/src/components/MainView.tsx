// Main screen: header, slots A/B/C, the live preset as an amp (with the
// master volume knob), signal chain.
import type { Store } from "../api/store";
import { colors } from "../api/store";
import { G, SLOTS } from "../api/types";
import { tones } from "../lib/color";
import { presetNo } from "../lib/format";
import { Chain } from "./Chain";
import { GearIcon } from "./icons";
import { Knob } from "./Knob";
import { PedalStatus } from "./PedalStatus";

const SLOT_COLOR = ["#ff7a1a", "#29a8ff", "#b57bff"];

interface Props {
  store: Store;
  onPresets: () => void;
  onSettings: () => void;
}

export function MainView({ store, onPresets, onSettings }: Props) {
  return (
    <section>
      <Header store={store} onSettings={onSettings} />
      <div class="wrap layout">
        <div class="col">
          <PedalStatus store={store} />
          <Slots store={store} onPresets={onPresets} />
          <AmpCard store={store} onPresets={onPresets} />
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

/** The live preset drawn as an amp head of our own design (not the pedal's
 * skins, which the pedal doesn't report), tinted with the preset's colour:
 * name on the panel, the pedal's master volume as its knob, grille below. */
function AmpCard({ store, onPresets }: { store: Store; onPresets: () => void }) {
  const { st, meta } = store;
  const slot = st?.current ?? 0;
  const p = store.ready && st?.slots ? st.slots[slot] : -1;
  const volDef = meta?.globals[G.VOLUME];
  const vol = st?.globals?.[G.VOLUME];
  return (
    <div class="amp" style={tones(p >= 0 ? st?.colors[p] : colors.accent)}>
      <div class="handle" aria-hidden="true" />
      <div class="head">
        <div class="panel">
          <div class="plate">
            <div class="label">
              <span class={p >= 0 ? "jewel on" : "jewel"} aria-hidden="true" />
              {p >= 0 ? `Slot ${SLOTS[slot]}  ·  preset ${presetNo(p)}` : "Live preset"}
            </div>
            <div class="title">{p >= 0 ? st?.names[p] || "..." : "-"}</div>
            <button class="btn" aria-label="Change preset" onClick={onPresets} disabled={!store.ready}>
              Change
            </button>
          </div>
          {volDef && vol !== undefined ? (
            <Knob
              def={volDef}
              value={vol}
              onChange={(v) => store.setGlobal(G.VOLUME, v)}
              name="Master volume"
              caption="MASTER"
              disabled={!store.ready}
            />
          ) : (
            <div class="knob is-off" aria-hidden="true" />
          )}
        </div>
        <div class="grille" aria-hidden="true" />
      </div>
    </div>
  );
}
