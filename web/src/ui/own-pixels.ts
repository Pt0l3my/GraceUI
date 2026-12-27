// SPDX-License-Identifier: MIT
// own-pixels.ts: an element's own pixels and the window's (D510). The page is drawn larger in a large window (D483) and
// by the Menu size, by the root's zoom: a pointer's place and getBoundingClientRect are the window's pixels, while an
// element's own measures, its canvas and its styles are what they were before the zoom. Whatever compares the two goes
// through here.

/** How many of the window's pixels one of the element's own is drawn as. */
export function drawnZoom(el: HTMLElement): number {
  return el.getBoundingClientRect().width / el.offsetWidth || 1;
}

/** Where a pointer is within an element, in the element's own pixels, from inside its border. */
export function pointIn(el: HTMLElement, e: { clientX: number; clientY: number }): { x: number; y: number } {
  const r = el.getBoundingClientRect();
  const zoom = drawnZoom(el);
  return { x: (e.clientX - r.left) / zoom - el.clientLeft, y: (e.clientY - r.top) / zoom - el.clientTop };
}
