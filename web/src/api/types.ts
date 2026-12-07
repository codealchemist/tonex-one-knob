// The knob's JSON API (src/net/api.h, src/net/api.cpp): one JSON object per
// WebSocket message or per newline-terminated Bluetooth line.

/** How a parameter is shown and edited. */
export const Kind = { Range: 0, Switch: 1, Select: 2 } as const;
export type Kind = (typeof Kind)[keyof typeof Kind];

/** Global parameter ids, in the order of `Meta.globals` / `State.globals`. */
export const G = { VOLUME: 0, TRIM: 1, BYPASS: 2, CAB_BYPASS: 3, TEMPO_SRC: 4, BPM: 5, TUNING: 6, DIRECT: 7 } as const;

export const SLOTS = ["A", "B", "C"] as const;

export interface ParamDef {
  /** label */
  n: string;
  min: number;
  max: number;
  step: number;
  k: Kind;
  /** unit, "" for none */
  u: string;
  /** decimals shown */
  d: number;
  /** option labels for switches and selects, indexed from `min` */
  o?: string[];
}

export interface BlockDef {
  name: string;
  tag: string;
  color: string;
  /** parameter that switches the block on and off, -1 if always on */
  en: number;
  model: number;
}

export interface Meta {
  type: "meta";
  fw: string;
  params: ParamDef[];
  globals: ParamDef[];
  blocks: BlockDef[];
}

export interface BlockState {
  on: boolean;
  /** one-line summary, as the knob shows it */
  sum: string;
  /** parameters to show for the current model and settings */
  p: number[];
}

/** How far the knob got with the pedal (its USB port), for status and
 * diagnostics. */
export interface LinkInfo {
  /** the pedal port: "Waiting for ToneX One", "Not a ToneX One (1234:5678)",
   * "ToneX One connected", "Simulator"... */
  usb: string;
  /** preset names read so far (0..20) */
  names: number;
  /** frames from the pedal, broken frames, messages not understood */
  rx: number;
  err: number;
  unk: number;
  /** knob uptime, seconds */
  up: number;
}

/** A device bonded with the knob over Bluetooth. */
export interface Bond {
  addr: string;
  /** random (private) address type; send it back with forget */
  random: boolean;
  /** connected now */
  on: boolean;
}

/** Bluetooth pairing (firmware 0.2.0+, state.pair). */
export interface Pairing {
  /** the hub: a fixed code, accepted only while pairing is open */
  fixed: boolean;
  /** "screen": a knob that shows a code, pairs any time */
  mode: "closed" | "auto" | "request" | "screen";
  /** seconds until the window closes; 0 = no deadline yet */
  left: number;
  /** wrong codes in this window */
  fails: number;
  /** how the last window or attempt ended */
  last: "" | "paired" | "wrong code" | "timed out" | "done" | "stopped" | "full" | "too many wrong codes";
  /** places for paired devices */
  max: number;
  bonds: Bond[];
}

export interface State {
  type: "state";
  v: number;
  phase: string;
  ready: boolean;
  sim: boolean;
  /** firmware from 0.2.0 on */
  link?: LinkInfo;
  names: string[];
  colors: string[];
  // Present once the pedal's state is known:
  slots?: number[];
  current?: number;
  stomp?: boolean;
  globals?: number[];
  // Present once the live preset's parameters are known:
  preset?: number;
  params?: number[];
  blocks?: BlockState[];
  pair?: Pairing;
}

export interface Hello {
  type: "hello";
  fw: string;
  sim: boolean;
}

export interface ErrorMsg {
  type: "error";
  msg: string;
}

export type Incoming = Hello | Meta | State | ErrorMsg;

export type Outgoing =
  | { cmd: "hello"; pin: string }
  | { cmd: "param"; id: number; value: number }
  | { cmd: "global"; id: number; value: number }
  | { cmd: "slot"; slot: number }
  | { cmd: "load"; slot: number; preset: number }
  | { cmd: "meta" }
  | { cmd: "state" }
  | { cmd: "resync" }
  | { cmd: "pair"; action: "open" | "stop" }
  | { cmd: "pair"; action: "forget"; addr: string; random: boolean };
