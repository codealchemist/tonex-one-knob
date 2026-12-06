// Contrast rules, the same as src/ui/theme.h (checked by tools/contrast_audit.py):
// text >= 7:1, large text >= 4.5:1, marks >= 3:1 on our dark backgrounds.
// Accent colours come from the pedal, so they are adjusted here.

const hexNum = (h: string) => {
  const s = h.slice(1);
  return parseInt(s.length === 3 ? s.replace(/./g, "$&$&") : s, 16);
};
const numHex = (n: number) => "#" + n.toString(16).padStart(6, "0");

function lum(n: number) {
  const ch = (v: number) => {
    v /= 255;
    return v <= 0.03928 ? v / 12.92 : Math.pow((v + 0.055) / 1.055, 2.4);
  };
  return 0.2126 * ch(n >> 16) + 0.7152 * ch((n >> 8) & 255) + 0.0722 * ch(n & 255);
}

export function contrast(a: number, b: number) {
  const x = lum(a);
  const y = lum(b);
  return (Math.max(x, y) + 0.05) / (Math.min(x, y) + 0.05);
}

/** k/256 of the way from c to t. */
function mix(c: number, t: number, k: number) {
  let o = 0;
  for (const s of [16, 8, 0]) {
    const a = (c >> s) & 255;
    const b = (t >> s) & 255;
    o |= (a + Math.trunc(((b - a) * k) / 256)) << s;
  }
  return o;
}

/** Black or white, whichever reads better on bg. */
const onNum = (bg: number) => (contrast(0, bg) >= contrast(0xffffff, bg) ? 0 : 0xffffff);

/** c lightened (on dark bg) until it reaches target against bg. */
function readable(c: number, bg: number, target: number) {
  const to = lum(bg) < 0.18 ? 0xffffff : 0;
  let o = c;
  for (let k = 8; contrast(o, bg) < target && k <= 256; k += 8) o = mix(c, to, k);
  return o;
}

/** A fill that black or white text reaches 7:1 on, and that stands out 3:1 from black. */
function fillFor(c: number) {
  let o = c;
  for (let k = 8; (contrast(onNum(o), o) < 7 || contrast(o, 0) < 3) && k <= 256; k += 8) o = mix(c, 0xffffff, k);
  return o;
}

const SURFACE2 = 0x222731; // lightest dark background: passing here passes everywhere

export type Tones = Record<"--ac" | "--on" | "--ink" | "--big" | "--mark", string>;

const cache = new Map<string, Tones>();

/**
 * CSS variables for an accent colour: --ac fill with --on text on it,
 * --ink text, --big large text, --mark dots, outlines and bars.
 */
export function tones(hex: string | undefined): Tones {
  const key = hex || "";
  let t = cache.get(key);
  if (!t) {
    const c = hex && hex !== "#000000" ? hexNum(hex) : 0x595959;
    const f = fillFor(c);
    t = {
      "--ac": numHex(f),
      "--on": numHex(onNum(f)),
      "--ink": numHex(readable(c, SURFACE2, 7)),
      "--big": numHex(readable(c, SURFACE2, 4.5)),
      "--mark": numHex(readable(c, SURFACE2, 3)),
    };
    cache.set(key, t);
  }
  return t;
}
