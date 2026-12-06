// A rotary knob for one range parameter: drag up/down (or sideways) to turn,
// arrow keys, Page Up/Down, Home/End, and -/+ buttons for single steps.
// A slider to screen readers.
import { useRef } from "preact/hooks";
import type { ParamDef } from "../api/types";
import { fmt, snap } from "../lib/format";

interface Props {
  def: ParamDef;
  value: number;
  onChange: (v: number) => void;
  /** accessible name, e.g. "Master volume" */
  name: string;
  /** printed under the knob, e.g. "MASTER" */
  caption: string;
  disabled?: boolean;
}

const SWEEP = 270; // degrees, from 7:30 to 4:30 like most amp knobs
const DRAG_PX = 180; // pixels of drag for the full range
const R = 30; // value ring radius in the 72-unit viewBox

/** Point on the ring at fraction f (0..1) of the sweep. */
function at(f: number, r = R) {
  const a = ((-SWEEP / 2 + f * SWEEP - 90) * Math.PI) / 180;
  return [36 + r * Math.cos(a), 36 + r * Math.sin(a)];
}

function arc(f: number) {
  const [x0, y0] = at(0);
  const [x1, y1] = at(f);
  const large = f * SWEEP > 180 ? 1 : 0;
  return `M ${x0} ${y0} A ${R} ${R} 0 ${large} 1 ${x1} ${y1}`;
}

export function Knob({ def, value, onChange, name, caption, disabled }: Props) {
  const drag = useRef<{ x: number; y: number; v: number } | null>(null);
  const span = def.max - def.min;
  const f = Math.min(1, Math.max(0, (value - def.min) / span));
  const set = (v: number) => {
    const s = snap(def, v);
    if (s !== value) onChange(s);
  };

  const onKey = (e: KeyboardEvent) => {
    const big = Math.max(def.step, span / 10);
    const to: Record<string, number> = {
      ArrowUp: value + def.step,
      ArrowRight: value + def.step,
      ArrowDown: value - def.step,
      ArrowLeft: value - def.step,
      PageUp: value + big,
      PageDown: value - big,
      Home: def.min,
      End: def.max,
    };
    if (!(e.key in to)) return;
    e.preventDefault();
    set(to[e.key]);
  };

  const onDown = (e: PointerEvent) => {
    if (disabled) return;
    (e.currentTarget as Element).setPointerCapture(e.pointerId);
    drag.current = { x: e.clientX, y: e.clientY, v: value };
  };
  const onMove = (e: PointerEvent) => {
    const d = drag.current;
    if (!d) return;
    // Up or right turns it up; the larger movement wins.
    const dy = d.y - e.clientY;
    const dx = e.clientX - d.x;
    const px = Math.abs(dy) >= Math.abs(dx) ? dy : dx;
    set(d.v + (px / DRAG_PX) * span);
  };
  const onUp = () => {
    drag.current = null;
  };

  const [px, py] = at(f, 17);
  const [ix, iy] = at(f, 9);
  return (
    <div class={disabled ? "knob is-off" : "knob"}>
      <div
        class="dial"
        role="slider"
        tabIndex={disabled ? -1 : 0}
        aria-label={name}
        aria-valuemin={def.min}
        aria-valuemax={def.max}
        aria-valuenow={value}
        aria-valuetext={fmt(def, value)}
        aria-disabled={disabled}
        onKeyDown={onKey}
        onPointerDown={onDown}
        onPointerMove={onMove}
        onPointerUp={onUp}
        onPointerCancel={onUp}
      >
        <svg viewBox="0 0 72 72" aria-hidden="true">
          <path class="track" d={arc(1)} />
          {f > 0.004 && <path class="fill" d={arc(f)} />}
          <circle class="skirt" cx="36" cy="36" r="22" />
          <circle class="cap" cx="36" cy="36" r="18" />
          <line class="pointer" x1={ix} y1={iy} x2={px} y2={py} />
        </svg>
      </div>
      <div class="caption">{caption}</div>
      <div class="steps">
        <button class="step" aria-label={`${name} down`} disabled={disabled} onClick={() => set(value - def.step)}>
          −
        </button>
        <span class="val">{fmt(def, value)}</span>
        <button class="step" aria-label={`${name} up`} disabled={disabled} onClick={() => set(value + def.step)}>
          +
        </button>
      </div>
    </div>
  );
}
