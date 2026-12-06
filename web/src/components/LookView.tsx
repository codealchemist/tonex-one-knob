// Pick the amp drawn for the live preset (#/look): the six looks as small
// amps in the preset's colour; choosing one goes back to the main view.
import type { Store } from "../api/store";
import { LOOKS, lookFor, setLook, useLooks } from "../lib/looks";
import { back } from "../lib/route";
import { Amp } from "./Amp";
import { PedalStatus } from "./PedalStatus";
import { ViewHeader } from "./ViewHeader";

export function LookView({ store }: { store: Store }) {
  useLooks();
  const { st } = store;
  const slot = st?.current ?? 0;
  const p = store.ready && st?.slots ? st.slots[slot] : -1;
  const name = p >= 0 ? st?.names[p] ?? "" : "";
  const color = p >= 0 ? st?.colors[p] : undefined;
  const cur = name ? lookFor(name) : null;
  return (
    <section>
      <ViewHeader title="Amp look" />
      <div class="wrap narrow">
        {!name ? (
          <PedalStatus store={store} fallback="Loading..." />
        ) : (
          <>
            <p class="vsum">
              How the main view draws <strong>{name}</strong>. Remembered on this device for this preset.
            </p>
            <div class="looks" role="radiogroup" aria-label={`Amp look for ${name}`}>
              {LOOKS.map((l) => (
                <button
                  key={l.id}
                  class={l.id === cur ? "lookitem cur" : "lookitem"}
                  role="radio"
                  aria-checked={l.id === cur}
                  aria-label={`${l.name}: ${l.blurb}`}
                  onClick={() => {
                    setLook(name, l.id);
                    back();
                  }}
                >
                  <Amp look={l.id} color={color} mini>
                    <span class="mini-name">{name}</span>
                  </Amp>
                  <span class="lname">{l.name}</span>
                  <span class="lblurb">{l.blurb}</span>
                </button>
              ))}
            </div>
          </>
        )}
      </div>
    </section>
  );
}
