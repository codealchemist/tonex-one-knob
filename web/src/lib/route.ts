// Views with their own URL, kept in the hash (#/presets/a, #/chain/amp,
// #/settings, #/look)
// so the knob's web server and Netlify serve the same page for every route,
// and the phone's back button and gesture go back a view.
import { useEffect, useState } from "preact/hooks";
import { SLOTS } from "../api/types";

export type Route =
  | { name: "main" }
  | { name: "presets"; slot: number }
  /** one block of the signal chain, by its tag in lower case ("amp") */
  | { name: "block"; tag: string }
  | { name: "settings" }
  /** the amp look of the live preset */
  | { name: "look" };

const MAIN: Route = { name: "main" };

export function parse(hash: string): Route {
  const m = /^#\/presets\/([a-z])$/i.exec(hash);
  if (m) {
    const slot = SLOTS.indexOf(m[1].toUpperCase() as (typeof SLOTS)[number]);
    if (slot >= 0) return { name: "presets", slot };
  }
  const b = /^#\/chain\/([a-z]+)$/i.exec(hash);
  if (b) return { name: "block", tag: b[1].toLowerCase() };
  if (hash === "#/settings") return { name: "settings" };
  if (hash === "#/look") return { name: "look" };
  return MAIN;
}

export function href(route: Route): string {
  if (route.name === "presets") return `#/presets/${SLOTS[route.slot].toLowerCase()}`;
  if (route.name === "block") return `#/chain/${route.tag}`;
  if (route.name === "settings") return "#/settings";
  if (route.name === "look") return "#/look";
  return "#/";
}

const listeners = new Set<() => void>();
const changed = () => listeners.forEach((fn) => fn());
addEventListener("popstate", changed);
addEventListener("hashchange", changed);

/** Opens a view; back returns to the one before. */
export function go(route: Route) {
  if (href(route) === location.hash) return;
  history.pushState({ app: true }, "", href(route));
  changed();
}

/** Back to the view this one was opened from, or to the main view when the
 * page was opened at this route (a link, a reload). */
export function back() {
  if ((history.state as { app?: boolean } | null)?.app) history.back();
  else {
    history.replaceState(null, "", href(MAIN));
    changed();
  }
}

/** The current route; re-renders the caller when it changes. */
export function useRoute(): Route {
  const [route, setRoute] = useState(() => parse(location.hash));
  useEffect(() => {
    const update = () => setRoute(parse(location.hash));
    listeners.add(update);
    update();
    return () => {
      listeners.delete(update);
    };
  }, []);
  return route;
}
