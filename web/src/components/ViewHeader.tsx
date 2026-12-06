// Top bar of a view opened from the main view: Back on the left, the title,
// an optional action on the right. Arriving focuses the title (screen
// readers announce the view) and scrolls to the top; Escape goes back.
import type { ComponentChildren } from "preact";
import { useEffect, useRef } from "preact/hooks";
import { back } from "../lib/route";
import { BackIcon } from "./icons";

interface Props {
  title: string;
  /** before the title (a block's tag) */
  lead?: ComponentChildren;
  /** right end (Revert) */
  action?: ComponentChildren;
  /** focus and scroll again when this changes (another block, slot) */
  viewKey?: string | number;
  /** false: the view scrolls itself on arrival */
  scrollTop?: boolean;
}

export function ViewHeader({ title, lead, action, viewKey, scrollTop = true }: Props) {
  const h1 = useRef<HTMLHeadingElement>(null);

  useEffect(() => {
    h1.current?.focus({ preventScroll: true });
    if (scrollTop) scrollTo(0, 0);
  }, [viewKey]);

  useEffect(() => {
    const onKey = (e: KeyboardEvent) => e.key === "Escape" && back();
    addEventListener("keydown", onKey);
    return () => removeEventListener("keydown", onKey);
  }, []);

  return (
    <header>
      <div class="wrap narrow">
        <button class="iconbtn" aria-label="Back" onClick={back}>
          <BackIcon />
        </button>
        {lead}
        <h1 class="vtitle" ref={h1} tabIndex={-1}>
          {title}
        </h1>
        {action}
      </div>
    </header>
  );
}
