// Preset list as its own view (#/presets/<slot>): pick one to load into
// the slot, then back to the main view.
import { useEffect, useRef } from "preact/hooks";
import type { Store } from "../api/store";
import { SLOTS } from "../api/types";
import { tones } from "../lib/color";
import { presetNo } from "../lib/format";
import { back } from "../lib/route";
import { BackIcon } from "./icons";

export function PresetsView({ store, slot }: { store: Store; slot: number }) {
  const { st } = store;
  const title = useRef<HTMLHeadingElement>(null);
  const current = useRef<HTMLButtonElement>(null);
  const listed = store.ready && !!st?.slots;

  // Arriving: focus the title (screen readers announce the new view) and
  // show the slot's preset.
  useEffect(() => {
    title.current?.focus({ preventScroll: true });
    if (current.current) current.current.scrollIntoView({ block: "center" });
    else scrollTo(0, 0);
  }, [slot, listed]);

  useEffect(() => {
    const onKey = (e: KeyboardEvent) => e.key === "Escape" && back();
    addEventListener("keydown", onKey);
    return () => removeEventListener("keydown", onKey);
  }, []);

  return (
    <section>
      <header>
        <div class="wrap narrow">
          <button class="iconbtn" aria-label="Back" onClick={back}>
            <BackIcon />
          </button>
          <h1 class="vtitle" ref={title} tabIndex={-1}>
            Load into slot {SLOTS[slot]}
          </h1>
        </div>
      </header>
      <div class="wrap narrow">
        {!listed || !st?.slots ? (
          <div class="banner">
            {st?.phase === "disconnected" ? "The pedal isn't connected to the knob." : "Syncing with the pedal..."}
          </div>
        ) : (
          <div class="plist">
            {st.names.map((name, i) => {
              const cur = st.slots![slot] === i;
              return (
                <button
                  key={i}
                  ref={cur ? current : undefined}
                  class={cur ? "pitem cur" : "pitem"}
                  style={tones(st.colors[i])}
                  aria-current={cur ? "true" : undefined}
                  onClick={() => {
                    store.loadPreset(slot, i);
                    back();
                  }}
                >
                  <span class="pn">{presetNo(i)}</span>
                  <span class="pc" />
                  <span class="pname">{name || "..."}</span>
                  <span class="marks">{SLOTS.filter((_, k) => st.slots![k] === i).join(" ")}</span>
                </button>
              );
            })}
          </div>
        )}
      </div>
    </section>
  );
}
