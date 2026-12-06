// Where the knob is with the pedal, in place of a bare "Syncing...": what it
// waits for, what its USB port sees, how far reading the pedal got.
import type { Store } from "../api/store";

const NAMES = 20;

interface Status {
  title: string;
  detail?: string;
  /** 0..1 while reading the pedal */
  progress?: number;
}

export function pedalStatus(store: Store): Status | null {
  const { st, meta } = store;
  if (!st) {
    return {
      title: "Waiting for the knob's data...",
      detail: "Connected, but the knob's state hasn't arrived yet. Asking again every 2 seconds.",
    };
  }
  const usb = st.link?.usb ?? "";
  switch (st.phase) {
    case "disconnected": {
      if (st.sim) return { title: "The simulated pedal is unplugged", detail: "Press u on the knob's console to plug it back." };
      if (/^Not a ToneX/.test(usb)) {
        return {
          title: "The knob found a different USB device",
          detail: `${usb}. Plug the ToneX One into the knob's USB-C port.`,
        };
      }
      return {
        title: "No pedal on the knob's USB port",
        detail:
          (usb ? `Knob: ${usb}. ` : "") +
          "Plug the ToneX One into the knob's USB-C port (OTG) with a data cable. The knob keeps watching the port.",
      };
    }
    case "hello":
      return { title: "Pedal found: saying hello...", detail: usb, progress: 0.05 };
    case "state":
      return { title: "Reading the pedal's slots and settings...", progress: 0.1 };
    case "names": {
      const n = st.link?.names ?? 0;
      return { title: `Reading preset names: ${n} of ${NAMES}`, progress: 0.1 + (0.8 * n) / NAMES };
    }
    case "details":
      return { title: "Reading the live preset...", progress: 0.95 };
  }
  if (!store.ready) return { title: "Reading the pedal...", detail: `Phase: ${st.phase}` };
  if (!meta) return { title: "Waiting for the knob's control list...", detail: "Asking again every 2 seconds." };
  return null;
}

/** The banner; nothing once the pedal is ready, or `fallback` (a view that
 * still waits for its own data). */
export function PedalStatus({ store, fallback }: { store: Store; fallback?: string }) {
  const s = pedalStatus(store) ?? (fallback ? { title: fallback } : null);
  if (!s) return null;
  return (
    <div class="banner" role="status">
      <div class="btitle">{s.title}</div>
      {s.detail && <div class="bdetail">{s.detail}</div>}
      {s.progress !== undefined && (
        <div class="bprogress" aria-hidden="true">
          <div style={{ width: `${Math.round(s.progress * 100)}%` }} />
        </div>
      )}
    </div>
  );
}
