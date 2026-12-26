// SPDX-License-Identifier: MIT
// window-scale.ts: how much larger the page is drawn in a large window (G53, D483), whatever the browser's own zoom is
// (D490). Pure.

export interface WindowSize {
  innerWidth: number;
  innerHeight: number;
  outerWidth: number;
  devicePixelRatio: number;
}

/** The steps of Chromium's zoom and of Firefox's. */
const ZOOM_STEPS = [0.25, 0.3, 1 / 3, 0.5, 2 / 3, 0.75, 0.8, 0.9, 1, 1.1, 1.2, 1.25, 4 / 3, 1.5, 1.7, 1.75, 2, 2.4, 2.5,
  3, 4, 5];
/** A window's frame, and what rounding loses, in px: a maximised one reaches 8 px past its display on each side. */
const FRAME = 24;

/** The browser's own zoom (Ctrl + and −): a window's inside, in CSS px, shrinks by it, and its outside does not. 1 where
 * the two meet at none of its steps, as beside an open side panel; and where the pixels then left to a CSS px would be
 * fewer than one, which no display has: that is a side panel's width, not a zoom. */
export function browserZoom(w: WindowSize): number {
  let zoom = 1;
  let nearest = FRAME + 1;
  for (const step of ZOOM_STEPS) {
    const off = Math.abs(w.outerWidth - w.innerWidth * step);
    if (off < nearest && w.devicePixelRatio / step > 0.99) {
      nearest = off;
      zoom = step;
    }
  }
  return zoom;
}

/** From 1 to 2, by the window as it is without the browser's zoom, so that Ctrl + makes everything larger there too. 900
 * px is what a browser leaves of a full-HD display's 1080. Zoomed far in, it gives way again before the page would be
 * narrower than its stylesheet takes it for. */
export function windowScale(w: WindowSize): number {
  const zoom = browserZoom(w);
  const room = Math.min(w.innerWidth * zoom / 1920, w.innerHeight * zoom / 900, w.innerWidth / 900);
  return Math.min(Math.max(room, 1), 2);
}
