// The signal chain: one row per block, opened to edit its parameters.
import { useState } from "preact/hooks";
import type { Store } from "../api/store";
import { tones } from "../lib/color";
import { Control, Toggle } from "./Control";
import { ChevronIcon } from "./icons";

export function Chain({ store }: { store: Store }) {
  const [open, setOpen] = useState(-1);
  const { meta, st } = store;
  if (!meta) return null;
  return (
    <div class="chain">
      {meta.blocks.map((bd, i) => {
        const bs = st?.blocks?.[i];
        const params = st?.params;
        // The enable switch answers at once; the knob's summary follows.
        const on = bd.en >= 0 && params ? params[bd.en] >= 0.5 : !!bs?.on;
        const isOpen = open === i && !!bs;
        const toggleOpen = () => setOpen(open === i ? -1 : i);
        const cls = ["block", bs && !on ? "off" : "", isOpen ? "open" : ""].filter(Boolean).join(" ");
        return (
          <div key={bd.name} class={cls} style={tones(bd.color)}>
            <div
              class="head"
              role="button"
              tabIndex={0}
              aria-expanded={isOpen}
              onClick={toggleOpen}
              onKeyDown={(e) => {
                if (e.key === "Enter" || e.key === " ") {
                  e.preventDefault();
                  toggleOpen();
                }
              }}
            >
              <div class="tag">{bd.tag}</div>
              <div class="hinfo">
                <div class="bname">{bd.name}</div>
                <div class="sum">{bs ? bs.sum : "..."}</div>
              </div>
              {bd.en >= 0 && (
                <Toggle on={!!bs && on} label={`${bd.name} on/off`} onToggle={() => store.setParam(bd.en, on ? 0 : 1)} />
              )}
              <ChevronIcon />
            </div>
            {isOpen && params && (
              <div class="body">
                {bs.p
                  .filter((p) => p !== bd.en)
                  .map((p) => (
                    <Control
                      key={p}
                      def={meta.params[p]}
                      value={params[p]}
                      onChange={(v) => store.setParam(p, v)}
                      accent={bd.color}
                    />
                  ))}
              </div>
            )}
          </div>
        );
      })}
    </div>
  );
}
