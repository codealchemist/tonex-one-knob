import { useEffect, useState } from "preact/hooks";
import { useStore } from "../api/store";
import { SLOTS } from "../api/types";
import { tones } from "../lib/color";
import { ConnectView } from "./ConnectView";
import { MainView } from "./MainView";
import { PedalSettings, PresetList, Sheet } from "./Sheets";

type SheetName = "presets" | "settings" | null;

export function App() {
  const store = useStore();
  const [sheet, setSheet] = useState<SheetName>(null);
  const close = () => setSheet(null);

  // Leaving the main view (disconnect) closes any sheet.
  useEffect(() => {
    if (store.view !== "main") setSheet(null);
  }, [store.view]);

  useEffect(() => {
    if (!sheet) return;
    const onKey = (e: KeyboardEvent) => e.key === "Escape" && close();
    addEventListener("keydown", onKey);
    return () => removeEventListener("keydown", onKey);
  }, [sheet]);

  const toast = store.toast;
  return (
    <>
      {store.view === "connect" ? (
        <ConnectView store={store} />
      ) : (
        <MainView
          store={store}
          onPresets={() => store.ready && setSheet("presets")}
          onSettings={() => setSheet("settings")}
        />
      )}
      <div class={sheet ? "scrim show" : "scrim"} onClick={close} />
      <Sheet
        id="presets"
        title={`Load into slot ${SLOTS[store.st?.current ?? 0]}`}
        open={sheet === "presets"}
        onClose={close}
      >
        {sheet === "presets" && <PresetList store={store} onDone={close} />}
      </Sheet>
      <Sheet id="settings" title="Pedal settings" open={sheet === "settings"} onClose={close}>
        <PedalSettings store={store} onDone={close} />
      </Sheet>
      <div class={toast ? "toast show" : "toast"} role="status" style={toast ? tones(toast.color) : undefined}>
        {toast?.msg}
      </div>
    </>
  );
}
