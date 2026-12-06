import { useLayoutEffect, useRef } from "preact/hooks";
import { useStore } from "../api/store";
import { tones } from "../lib/color";
import { go, useRoute } from "../lib/route";
import { BlockView } from "./BlockView";
import { ConnectView } from "./ConnectView";
import { LookView } from "./LookView";
import { MainView } from "./MainView";
import { PresetsView } from "./PresetsView";
import { SettingsView } from "./SettingsView";

export function App() {
  const store = useStore();
  const route = useRoute();
  const onMain = store.view === "main" && route.name === "main";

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
              onSettings={() => go({ name: "settings" })}
              onLook={() => go({ name: "look" })}
            />
          </div>
          {route.name === "presets" && <PresetsView store={store} slot={route.slot} />}
          {route.name === "block" && <BlockView store={store} tag={route.tag} />}
          {route.name === "settings" && <SettingsView store={store} />}
          {route.name === "look" && <LookView store={store} />}
        </>
      )}
      <div class={toast ? "toast show" : "toast"} role="status" style={toast ? tones(toast.color) : undefined}>
        {toast?.msg}
      </div>
    </>
  );
}
