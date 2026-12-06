// The signal chain: one row per block; a row opens the block's own view
// (#/chain/<tag>), its switch turns the block on and off.
import type { Store } from "../api/store";
import { tones } from "../lib/color";
import { go } from "../lib/route";
import { Toggle } from "./Control";
import { ChevronIcon } from "./icons";

export function Chain({ store }: { store: Store }) {
  const { meta, st } = store;
  if (!meta) return null;
  return (
    <div class="chain">
      {meta.blocks.map((bd, i) => {
        const bs = st?.blocks?.[i];
        const params = st?.params;
        // The enable switch answers at once; the knob's summary follows.
        const on = bd.en >= 0 && params ? params[bd.en] >= 0.5 : !!bs?.on;
        const open = () => bs && go({ name: "block", tag: bd.tag.toLowerCase() });
        return (
          <div key={bd.name} class={bs && !on ? "block off" : "block"} style={tones(bd.color)}>
            <div
              class="head"
              role="button"
              tabIndex={0}
              aria-label={`${bd.name}: ${bs ? bs.sum : "loading"}`}
              aria-disabled={!bs}
              onClick={open}
              onKeyDown={(e) => {
                if (e.key === "Enter" || e.key === " ") {
                  e.preventDefault();
                  open();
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
          </div>
        );
      })}
    </div>
  );
}
