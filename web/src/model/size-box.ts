// Where the small picture of a size has its screen or its box (protocol 1.45, D543), in its own 184 by 112, as the in-game
// menu's (src/grace-view/size_picture.cpp).
import type { SettingPreview } from "../protocol.ts";

export const GROUND = 106;
export const PERSON = 40;  // 1.75 m
export const WIDE = 176;   // the display, 16 by 9
export const HIGH = 99;

export interface Box { x: number; y: number; w: number; h: number }

/** Where the screen or the box lies at `share` of its default's size. */
export function sizeBox(what: SettingPreview, share: number): Box {
  if (what === "beside") {
    const side = 40 * share;  // as high as the person at the default, its middle at their head, never in the ground
    const middle = Math.max(PERSON * 0.83, side / 2 + 4);
    return { x: 52, y: GROUND - middle - side / 2, w: side, h: side };
  }
  const w = Math.min(WIDE - 8, 72 * share);
  const h = Math.min(HIGH - 8, 22 * share);
  return { x: 4 + (WIDE - w) / 2, y: 6 + HIGH - 5 - h, w, h };
}
