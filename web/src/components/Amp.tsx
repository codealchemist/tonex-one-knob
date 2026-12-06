// The amp shell for one look (lib/looks.ts): cabinet, handle, hardware and
// grille are drawn in CSS (styles.css, ".look-*"); the control panel holds
// whatever the caller puts in it. Text only ever sits on the panel, which
// is the same dark plate in every look (contrast is checked against it).
import type { ComponentChildren } from "preact";
import { tones } from "../lib/color";
import type { LookId } from "../lib/looks";

interface Props {
  look: LookId;
  /** the preset's colour: piping, jewel, knob ring */
  color?: string;
  /** a small, non-interactive copy (the look picker) */
  mini?: boolean;
  children?: ComponentChildren;
}

export function Amp({ look, color, mini, children }: Props) {
  return (
    <div class={`amp look-${look}${mini ? " mini" : ""}`} style={tones(color)}>
      <div class="handle" aria-hidden="true" />
      <div class="head">
        <div class="panel">{children}</div>
        <div class="grille" aria-hidden="true" />
      </div>
    </div>
  );
}
