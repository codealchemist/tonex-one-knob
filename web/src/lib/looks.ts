// The amp drawn for a preset on the main view: six archetypes of our own
// design (generic kinds of amp, no real model's look). The pedal doesn't say
// which amp a preset uses, so the look comes from the user's choice for that
// preset, remembered on this device, or a guess from the preset's name.
import { useEffect, useState } from "preact/hooks";

export const LOOKS = [
  { id: "brit", name: "British head", blurb: "Black tolex, basketweave grille" },
  { id: "tweed", name: "Tweed combo", blurb: "Lacquered tweed, striped grille" },
  { id: "black", name: "Black combo", blurb: "Black tolex, silver-thread grille" },
  { id: "wood", name: "Boutique wood", blurb: "Walnut cabinet, cane grille" },
  { id: "metal", name: "High-gain head", blurb: "Chrome corners, metal grille" },
  { id: "rack", name: "Rack unit", blurb: "Brushed aluminium, 2U" },
] as const;

export type LookId = (typeof LOOKS)[number]["id"];

const KEY = "tonexknob.looks";

/** A first guess from words in the name; the user picks if it's wrong. */
const GUESSES: [RegExp, LookId][] = [
  [/metal|djent|5150|recto|hi-?\s?gain|high-?\s?gain|brutal|thrash|chug|modern|lead/, "metal"],
  [/brit|plexi|jcm|jtm|\b800\b|crunch|rock/, "brit"],
  [/tweed|bassman|deluxe|champ|blues|\b5[79]\b/, "tweed"],
  [/dumble|ods|boutique|chime|top\s?boost|class\s?a|\bac\s?\d/, "wood"],
  [/clean|twin|reverb|black|cali|surf|country|funk|jazz/, "black"],
  [/rack|studio|ambient|synth|\bpad\b|\bdi\b|direct/, "rack"],
];

const keyOf = (name: string) => name.trim().toLowerCase();

function load(): Record<string, LookId> {
  try {
    const v = JSON.parse(localStorage.getItem(KEY) || "{}");
    return v && typeof v === "object" ? v : {};
  } catch {
    return {};
  }
}

let chosen = load();
const listeners = new Set<() => void>();

const isLook = (id: unknown): id is LookId => LOOKS.some((l) => l.id === id);

/** The look for a preset, by its name: chosen, guessed, or one spread by
 * the name so presets don't all look alike. */
export function lookFor(name: string): LookId {
  const k = keyOf(name);
  if (isLook(chosen[k])) return chosen[k];
  for (const [re, id] of GUESSES) if (re.test(k)) return id;
  let h = 0;
  for (const c of k) h = (h * 31 + c.charCodeAt(0)) >>> 0;
  return LOOKS[h % LOOKS.length].id;
}

export function setLook(name: string, id: LookId) {
  chosen = { ...chosen, [keyOf(name)]: id };
  try {
    localStorage.setItem(KEY, JSON.stringify(chosen));
  } catch {
    // private mode or full: the choice lasts until the page closes
  }
  listeners.forEach((fn) => fn());
}

/** Re-renders the caller when a look is chosen. */
export function useLooks() {
  const [, bump] = useState(0);
  useEffect(() => {
    const fn = () => bump((n) => n + 1);
    listeners.add(fn);
    return () => {
      listeners.delete(fn);
    };
  }, []);
}
