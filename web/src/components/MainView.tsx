// Main screen: header, slots A/B/C, the live preset as an amp (with the
// master volume knob), signal chain.
import type { Store } from "../api/store";
import { colors } from "../api/store";
import { G, SLOTS } from "../api/types";
import { tones } from "../lib/color";
import { presetNo } from "../lib/format";
import { Chain } from "./Chain";
import { lookFor, useLooks } from "../lib/looks";
import { Amp } from "./Amp";
import { AmpIcon, GearIcon } from "./icons";
import { Knob } from "./Knob";
import { PedalStatus } from "./PedalStatus";

const SLOT_COLOR = ["#ff7a1a", "#29a8ff", "#b57bff"];

interface Props {
  store: Store;
  onPresets: () => void;
  onSettings: () => void;
  onLook: () => void;
}

export function MainView({ store, onPresets, onSettings, onLook }: Props) {
  return (
    <section>
      <Header store={store} onSettings={onSettings} />
      <div class="wrap layout">
        <div class="col">
          <PedalStatus store={store} />
          <Slots store={store} onPresets={onPresets} />
          <AmpCard store={store} onPresets={onPresets} onLook={onLook} />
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

/** The live preset drawn as an amp (lib/looks.ts: our own archetypes, not
 * the pedal's skins, which it doesn't report), tinted with the preset's
 * colour: name on its panel, the pedal's master volume as its knob. */
function AmpCard({ store, onPresets, onLook }: { store: Store; onPresets: () => void; onLook: () => void }) {
  useLooks();
  const { st, meta } = store;
  const slot = st?.current ?? 0;
  const p = store.ready && st?.slots ? st.slots[slot] : -1;
  const name = p >= 0 ? st?.names[p] ?? "" : "";
  const volDef = meta?.globals[G.VOLUME];
  const vol = st?.globals?.[G.VOLUME];
  return (
    <Amp look={p >= 0 && name ? lookFor(name) : "brit"} color={p >= 0 ? st?.colors[p] : colors.accent}>
      <div class="plate">
        <div class="label">
          <span class={p >= 0 ? "jewel on" : "jewel"} aria-hidden="true" />
          {p >= 0 ? `Slot ${SLOTS[slot]}  ·  preset ${presetNo(p)}` : "Live preset"}
        </div>
        <div class="title">{p >= 0 ? name || "..." : "-"}</div>
        <div class="actions">
          <button class="btn" aria-label="Change preset" onClick={onPresets} disabled={!store.ready}>
            Change
          </button>
          <button class="btn icon" aria-label="Amp look" onClick={onLook} disabled={p < 0 || !name}>
            <AmpIcon />
          </button>
        </div>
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
    </Amp>
  );
}
