// ToneX One Knob phone app. Talks the JSON API of src/net/api.h over a
// WebSocket (served by the knob over Wi-Fi) or Bluetooth LE.
import { render } from "preact";
import { store } from "./api/store";
import { App } from "./components/App";
import "./styles.css";

render(<App />, document.getElementById("app")!);

// Reconnect the way the last visit was connected (not when the knob's QR
// code brought a PIN: the connect view uses that one).
if (!/pin=\d{6}/.test(location.hash)) store.resume();

// Hosted build only (vite build --mode site): installable, works offline.
if (import.meta.env.MODE === "site") {
  if ("serviceWorker" in navigator) {
    addEventListener("load", () => navigator.serviceWorker.register("./sw.js").catch(() => {}));
  }
  addEventListener("beforeinstallprompt", (e) => {
    e.preventDefault(); // our own Install button instead of Chrome's banner
    store.setInstallPrompt(e);
  });
  addEventListener("appinstalled", () => store.setInstallPrompt(null));
}
