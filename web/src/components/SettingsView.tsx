// Pedal settings as their own view (#/settings): pedal-wide settings, the
// connection, resync, install and disconnect.
import type { Store } from "../api/store";
import { colors } from "../api/store";
import { G } from "../api/types";
import { back } from "../lib/route";
import { Control } from "./Control";
import { ViewHeader } from "./ViewHeader";

const SETTINGS = [G.TRIM, G.TEMPO_SRC, G.BPM, G.TUNING, G.CAB_BYPASS, G.DIRECT];

export function SettingsView({ store }: { store: Store }) {
  const { meta, st, link } = store;
  return (
    <section>
      <ViewHeader title="Pedal settings" />
      <div class="wrap narrow">
        {meta && st?.globals ? (
          <div class="card">
            {SETTINGS.map((g) => (
              <Control
                key={g}
                def={meta.globals[g]}
                value={st.globals![g]}
                onChange={(v) => store.setGlobal(g, v)}
                accent={colors.accent}
              />
            ))}
          </div>
        ) : (
          <div class="banner">
            {st?.phase === "disconnected" ? "The pedal isn't connected to the knob." : "Syncing with the pedal..."}
          </div>
        )}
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
              back(); // a reconnect lands on the main view
              store.disconnect("", true);
            }}
          >
            Disconnect
          </button>
        </div>
      </div>
    </section>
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
