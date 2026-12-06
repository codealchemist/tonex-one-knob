import { useEffect, useLayoutEffect, useRef, useState } from "preact/hooks";
import { useStore } from "../api/store";
import { tones } from "../lib/color";
import { go, useRoute } from "../lib/route";
import { BlockView } from "./BlockView";
import { ConnectView } from "./ConnectView";
import { MainView } from "./MainView";
import { PresetsView } from "./PresetsView";
import { PedalSettings, Sheet } from "./Sheets";

export function App() {
  const store = useStore();
  const route = useRoute();
  const [settings, setSettings] = useState(false);
  const close = () => setSettings(false);
  const onMain = store.view === "main" && route.name === "main";

  // The settings sheet belongs to the main view: leaving it closes the sheet.
  useEffect(() => {
    if (!onMain) setSettings(false);
  }, [onMain]);

  useEffect(() => {
    if (!settings) return;
    const onKey = (e: KeyboardEvent) => e.key === "Escape" && close();
    addEventListener("keydown", onKey);
    return () => removeEventListener("keydown", onKey);
  }, [settings]);

  // The main view stays mounted while another view is open; coming back
  // restores its scroll and focus.
  const saved = useRef({ y: 0, focus: null as HTMLElement | null });
  const wasMain = useRef(onMain);
  useLayoutEffect(() => {
    if (wasMain.current && !onMain) {
      saved.current = { y: scrollY, focus: document.activeElement as HTMLElement | null };
    } else if (!wasMain.current && onMain) {
      scrollTo(0, saved.current.y);
      saved.current.focus?.focus({ preventScroll: true });
    }
    wasMain.current = onMain;
  }, [onMain]);

  const toast = store.toast;
  const openPresets = (slot: number) => store.ready && go({ name: "presets", slot });
  return (
    <>
      {store.view === "connect" ? (
        <ConnectView store={store} />
      ) : (
        <>
          <div hidden={route.name !== "main"}>
            <MainView
              store={store}
              onPresets={() => openPresets(store.st?.current ?? 0)}
              onSettings={() => setSettings(true)}
            />
          </div>
          {route.name === "presets" && <PresetsView store={store} slot={route.slot} />}
          {route.name === "block" && <BlockView store={store} tag={route.tag} />}
        </>
      )}
      <div class={settings ? "scrim show" : "scrim"} onClick={close} />
      <Sheet id="settings" title="Pedal settings" open={settings} onClose={close}>
        <PedalSettings store={store} onDone={close} />
      </Sheet>
      <div class={toast ? "toast show" : "toast"} role="status" style={toast ? tones(toast.color) : undefined}>
        {toast?.msg}
      </div>
    </>
  );
}
