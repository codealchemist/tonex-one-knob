// Pedal settings as their own view (#/settings): pedal-wide settings, the
// connection, resync, install and disconnect.
import { linkStats } from "../api/links";
import { useEffect } from "preact/hooks";
import type { Store } from "../api/store";
import { colors } from "../api/store";
import { G } from "../api/types";
import { back } from "../lib/route";
import { Control } from "./Control";
import { PairingCard } from "./PairingCard";
import { PedalStatus } from "./PedalStatus";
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
          <PedalStatus store={store} fallback="Loading..." />
        )}
        <h2>Connection</h2>
        <div class="card">
          <Info name="Link" value={link ? link.name : "Offline"} />
          <Info name="Firmware" value={store.fw || "-"} />
        </div>
        <PairingCard store={store} />
        <Diagnostics store={store} />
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

/** What the app and the knob know about the pedal link, to find out why a
 * pedal doesn't show up or data goes missing. */
function Diagnostics({ store }: { store: Store }) {
  const { st, meta, link } = store;
  // The knob sends its state on changes only: while this is shown, ask for
  // it, so uptime and counters are live (and a stuck link shows).
  useEffect(() => {
    const t = setInterval(() => store.send({ cmd: "state" }), 3000);
    return () => clearInterval(t);
  }, []);
  const l = st?.link;
  const data = {
    app: {
      link: link?.name ?? "offline",
      firmware: store.fw || null,
      messages: linkStats.messages,
      lost: linkStats.lost,
      lastMessage: linkStats.lastAt ? new Date(linkStats.lastAt).toISOString() : null,
      haveState: !!st,
      haveControls: !!meta,
    },
    knob: st ? { phase: st.phase, ready: st.ready, simulator: st.sim, ...l } : null,
  };
  const json = JSON.stringify(data, null, 2);
  const copy = () =>
    navigator.clipboard.writeText(json).then(
      () => store.showToast("Diagnostics copied"),
      () => store.showToast("Couldn't copy: select the raw data below", colors.bad),
    );
  return (
    <>
      <h2>Diagnostics</h2>
      <div class="card">
        <Info name="Pedal phase" value={st ? st.phase + (st.sim ? " (simulator)" : "") : "no state yet"} />
        <Info name="Pedal USB port" value={l?.usb || "-"} />
        <Info name="Preset names read" value={l ? `${l.names} of 20` : "-"} />
        <Info name="Frames from pedal" value={l ? `${l.rx} (errors ${l.err}, unknown ${l.unk})` : "-"} />
        <Info name="Knob uptime" value={l ? uptime(l.up) : "-"} />
        <Info name="Messages received" value={`${linkStats.messages} (lost ${linkStats.lost})`} />
        <Info name="Control list" value={meta ? "received" : "missing"} />
      </div>
      <div class="stack gap-top">
        {navigator.clipboard && window.isSecureContext && (
          <button class="btn wide" onClick={copy}>
            Copy diagnostics
          </button>
        )}
      </div>
      <details class="raw">
        <summary>Raw data</summary>
        <pre>{json}</pre>
      </details>
    </>
  );
}

function uptime(s: number): string {
  const h = Math.floor(s / 3600);
  const m = Math.floor((s % 3600) / 60);
  return h ? `${h} h ${m} min` : m ? `${m} min ${s % 60} s` : `${s} s`;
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
