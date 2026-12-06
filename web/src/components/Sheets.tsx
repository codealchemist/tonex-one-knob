// Bottom sheet (centred panel on wide screens) for the pedal settings.
import type { ComponentChildren } from "preact";
import type { Store } from "../api/store";
import { colors } from "../api/store";
import { G } from "../api/types";
import { Control } from "./Control";

interface SheetProps {
  id: string;
  title: string;
  open: boolean;
  onClose: () => void;
  children: ComponentChildren;
}

export function Sheet({ id, title, open, onClose, children }: SheetProps) {
  return (
    <div
      class={open ? "sheet show" : "sheet"}
      role="dialog"
      aria-modal="true"
      aria-labelledby={`${id}-title`}
      aria-hidden={!open}
      inert={!open}
    >
      <div class="grab" />
      <div class="shead">
        <h3 id={`${id}-title`}>{title}</h3>
        <button class="btn" onClick={onClose}>
          Done
        </button>
      </div>
      <div class="wrap">{children}</div>
    </div>
  );
}

const SETTINGS = [G.TRIM, G.TEMPO_SRC, G.BPM, G.TUNING, G.CAB_BYPASS, G.DIRECT];

export function PedalSettings({ store, onDone }: { store: Store; onDone: () => void }) {
  const { meta, st, link } = store;
  return (
    <>
      <div class="card">
        {meta &&
          st?.globals &&
          SETTINGS.map((g) => (
            <Control
              key={g}
              def={meta.globals[g]}
              value={st.globals![g]}
              onChange={(v) => store.setGlobal(g, v)}
              accent={colors.accent}
            />
          ))}
      </div>
      <h2>Connection</h2>
      <div class="card">
        <Info name="Link" value={link ? link.name : "Offline"} />
        <Info name="Pedal" value={st ? st.phase + (st.sim ? " (simulator)" : "") : "-"} />
        <Info name="Firmware" value={store.fw || "-"} />
      </div>
      <div class="stack gap-top">
        <button class="btn wide" onClick={() => store.resync()}>
          Resync with pedal
        </button>
        {store.installPrompt && (
          <button class="btn wide" onClick={() => store.install()}>
            Install app
          </button>
        )}
        <button
          class="btn wide"
          onClick={() => {
            onDone();
            store.disconnect("", true);
          }}
        >
          Disconnect
        </button>
      </div>
    </>
  );
}

function Info({ name, value }: { name: string; value: string }) {
  return (
    <div class="ctl">
      <div class="row">
        <span class="name">{name}</span>
        <span class="val">{value}</span>
      </div>
    </div>
  );
}
