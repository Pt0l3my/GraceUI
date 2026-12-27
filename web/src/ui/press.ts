// SPDX-License-Identifier: MIT
// press.ts: a press lands on what it was aimed at (D428). A row's help is open while focus is in it, and a press on
// another control moves the focus as the button goes down: the help would close there and then, all below it would move
// up a line or two, and the button would come up over something else, so that the press did nothing. The help stays
// until the press is over.

/** Keeps the open row's help as it is from a press elsewhere to its end. Its own undoing. */
export function holdHelp(page: Document): () => void {
  let held: Element | null = null;
  const release = () => {
    const row = held;
    held = null;
    if (row !== null) {
      setTimeout(() => row !== held && row.removeAttribute("data-held"), 0);  // after the click the release brings
    }
  };
  const press = (e: Event) => {
    release();
    const row = page.activeElement?.closest(".row") ?? null;
    if (row !== null && !(e.target instanceof Node && row.contains(e.target))) {
      held = row;
      row.setAttribute("data-held", "");
    }
  };
  page.addEventListener("pointerdown", press, true);
  page.addEventListener("pointerup", release, true);
  page.addEventListener("pointercancel", release, true);
  return () => {
    page.removeEventListener("pointerdown", press, true);
    page.removeEventListener("pointerup", release, true);
    page.removeEventListener("pointercancel", release, true);
    held?.removeAttribute("data-held");
  };
}

/**
 * A picture moved by a drag with the wheel held (D509) keeps the browser from its own use of that press, which scrolls
 * the page towards the pointer.
 */
export function noAutoscroll(e: MouseEvent): void {
  if (e.button === 1) e.preventDefault();
}
