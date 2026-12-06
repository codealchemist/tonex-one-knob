// One block of the signal chain as its own view (#/chain/<tag>). Changes go
// to the pedal at once; Revert puts back the values the block had when the
// view was opened.
import { useRef } from "preact/hooks";
import type { Store } from "../api/store";
import { tones } from "../lib/color";
import { Control } from "./Control";
import { ViewHeader } from "./ViewHeader";

export function BlockView({ store, tag }: { store: Store; tag: string }) {
  const { meta, st } = store;
  const index = meta ? meta.blocks.findIndex((b) => b.tag.toLowerCase() === tag) : -1;
  const bd = index >= 0 ? meta!.blocks[index] : null;
  const bs = st?.blocks?.[index];
  const params = st?.params;

  // The values to revert to, and the parameters moved here since: taken on
  // arrival, and again when another preset becomes live (its values replace
  // these). store.setParam() re-renders, so plain refs are enough.
  const snap = useRef<{ preset?: number; values: number[]; touched: Set<number> } | null>(null);
  if (params && (!snap.current || snap.current.preset !== st?.preset)) {
    snap.current = { preset: st?.preset, values: [...params], touched: new Set() };
  }
  const original = snap.current?.values;
  const changed =
    params && original && snap.current
      ? [...snap.current.touched].filter((p) => Math.abs(params[p] - original[p]) > 1e-6)
      : [];

  const set = (p: number, v: number) => {
    snap.current?.touched.add(p);
    store.setParam(p, v);
  };

  const revert = () => {
    if (!bd || !original) return;
    // The model first: the pedal may reset the other values when it changes.
    const order = [...changed].sort((a, b) => Number(b === bd.model) - Number(a === bd.model));
    snap.current?.touched.clear();
    for (const p of order) store.setParam(p, original[p]);
    store.showToast(`${bd.name} reverted`, bd.color);
  };

  const on = bd && bd.en >= 0 && params ? params[bd.en] >= 0.5 : !!bs?.on;
  return (
    <section style={bd ? tones(bd.color) : undefined}>
      <ViewHeader
        title={bd ? bd.name : "Signal chain"}
        viewKey={tag}
        lead={bd && <span class={on ? "vtag" : "vtag off"}>{bd.tag}</span>}
        action={
          <button class="btn danger" disabled={!changed.length} onClick={revert}>
            Revert
          </button>
        }
      />
      <div class="wrap narrow">
        {!meta || !params || !bs ? (
          <div class="banner">
            {st?.phase === "disconnected" ? "The pedal isn't connected to the knob." : "Syncing with the pedal..."}
          </div>
        ) : !bd ? (
          <div class="banner">No block "{tag}" in the signal chain.</div>
        ) : (
          <>
            <p class="vsum">{bs.sum}</p>
            <div class="card">
              {bd.en >= 0 && (
                <Control
                  def={meta.params[bd.en]}
                  label={`${bd.name} on`}
                  value={params[bd.en]}
                  onChange={(v) => set(bd.en, v)}
                  accent={bd.color}
                />
              )}
              {bs.p
                .filter((p) => p !== bd.en)
                .map((p) => (
                  <Control
                    key={p}
                    def={meta.params[p]}
                    value={params[p]}
                    onChange={(v) => set(p, v)}
                    accent={bd.color}
                  />
                ))}
            </div>
          </>
        )}
      </div>
    </section>
  );
}
