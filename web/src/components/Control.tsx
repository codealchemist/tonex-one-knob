// One parameter: slider with -/+ steps, segmented buttons, select or switch.
import { Kind, type ParamDef } from "../api/types";
import { tones } from "../lib/color";
import { fmt, snap } from "../lib/format";

interface Props {
  def: ParamDef;
  value: number;
  onChange: (v: number) => void;
  accent: string;
  /** label override */
  label?: string;
}

export function Control({ def, value, onChange, accent, label }: Props) {
  const name = label ?? def.n;
  let body;
  if (def.k === Kind.Switch) {
    const on = value >= 0.5;
    return (
      <div class="ctl" style={tones(accent)}>
        <div class="row">
          <span class="name">{name}</span>
          <Toggle on={on} label={name} onToggle={() => onChange(on ? 0 : 1)} />
        </div>
      </div>
    );
  } else if (def.k === Kind.Select && def.o && def.o.length <= 4) {
    const cur = Math.round(value - def.min);
    body = (
      <div class="seg" role="radiogroup" aria-label={name}>
        {def.o.map((o, i) => (
          <button
            key={o}
            class={i === cur ? "on" : ""}
            role="radio"
            aria-checked={i === cur}
            onClick={() => onChange(def.min + i)}
          >
            {o}
          </button>
        ))}
      </div>
    );
  } else if (def.k === Kind.Select) {
    body = (
      <select
        aria-label={name}
        value={String(Math.round(value))}
        onChange={(e) => onChange(Number(e.currentTarget.value))}
      >
        {(def.o ?? []).map((o, i) => (
          <option key={o} value={String(def.min + i)}>
            {o}
          </option>
        ))}
      </select>
    );
  } else {
    const nudge = (d: number) => onChange(snap(def, value + d * def.step));
    const pct = ((value - def.min) / (def.max - def.min)) * 100;
    body = (
      <div class="slider">
        <button class="step" aria-label={`${name} down`} onClick={() => nudge(-1)}>
          −
        </button>
        <input
          type="range"
          min={def.min}
          max={def.max}
          step={def.step}
          value={value}
          aria-label={name}
          aria-valuetext={fmt(def, value)}
          style={{ "--p": `${pct}%` }}
          onInput={(e) => onChange(snap(def, Number(e.currentTarget.value)))}
        />
        <button class="step" aria-label={`${name} up`} onClick={() => nudge(1)}>
          +
        </button>
      </div>
    );
  }
  return (
    <div class="ctl" style={tones(accent)}>
      <div class="row">
        <span class="name">{name}</span>
        {def.k === Kind.Range && <span class="val">{fmt(def, value)}</span>}
      </div>
      {body}
    </div>
  );
}

export function Toggle({ on, label, onToggle }: { on: boolean; label: string; onToggle: () => void }) {
  return (
    <button
      class={on ? "toggle on" : "toggle"}
      role="switch"
      aria-checked={on}
      aria-label={label}
      onClick={(e) => {
        e.stopPropagation();
        onToggle();
      }}
    />
  );
}
