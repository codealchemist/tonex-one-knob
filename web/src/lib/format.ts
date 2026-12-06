import { Kind, type ParamDef } from "../api/types";

/** Value as the knob shows it: option label, or number with unit. */
export function fmt(def: ParamDef, v: number): string {
  if ((def.k === Kind.Switch || def.k === Kind.Select) && def.o?.length) {
    const i = Math.min(def.o.length - 1, Math.max(0, Math.round(v - def.min)));
    return def.o[i];
  }
  const s = Number(v).toFixed(def.d);
  return def.u ? `${s} ${def.u}` : s;
}

/** Rounds to the parameter's step and clamps to its range. */
export function snap(def: ParamDef, v: number): number {
  v = Math.round((v - def.min) / def.step) * def.step + def.min;
  v = Math.min(def.max, Math.max(def.min, v));
  return Number(v.toFixed(Math.max(def.d, 4)));
}

/** 0-based preset index as the 2-digit number shown on the pedal. */
export const presetNo = (i: number) => String(i + 1).padStart(2, "0");
