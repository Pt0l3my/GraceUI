// SPDX-License-Identifier: MIT
// overlay.ts: a map's layers over its relief in the browser (§4.13, D311): each item projected through the relief's
// camera onto the canvas, its points sitting on the land at the height under them (a point over land not shown sits at
// the datum, flat, never at a height guessed from around it: EldenNet's answer (f)), a line draped over the land
// between its points, painted over the land as map pins are, never hidden by a hill. Pure but for the drawing at the
// end, which takes a 2D context; the placing, the label rule and the hit test are the unit tests'.
import { EXAGGERATION, project, type Mat4 } from "./camera.ts";
import { itemAt, type ItemSize, type MapItem, type MapPoint } from "./layers.ts";
import type { Icon, MapLayerKind, MapTone } from "../protocol.ts";
import { ICON_SIZE, ICONS } from "../icons.ts";
import { parseColour } from "./relief.ts";

/** A layer as the view draws it: its items already read (layers.ts), its tone resolved, and whether it is shown. */
export interface ShownLayer {
  id: string;
  name: string;
  kind: MapLayerKind;
  tone: MapTone;
  icon?: Icon;
  items: MapItem[];
}

/** The tone a layer of a kind takes when its page data names none. */
export function defaultTone(kind: MapLayerKind): MapTone {
  return kind === "marks" ? "mark" : kind === "lines" ? "thread" : kind === "areas" ? "area" : "label";
}

/** Where an item lands on the canvas, in CSS pixels. */
export interface Placed {
  layer: number;          // its layer's index among those shown
  item: MapItem;
  points: { x: number; y: number }[];  // a mark's or label's one; a line's draped; an area's outline, draped
  anchor: { x: number; y: number };    // where its tooltip and focus ring sit
  box?: { x: number; y: number; w: number; h: number };  // a label's text, for the rule that labels never meet
  labelled?: boolean;                  // a mark's own label is drawn beside it (it met nothing placed before it)
}

/** The ground under the map: metres per level-0 pixel, and the height under a point in metres (NaN where not shown). */
export interface Ground {
  perPixel: [number, number];
  heightAt: (xMetres: number, zMetres: number) => number;
  step: number;  // metres between the samples a line is draped over
}

export const MARK_RADIUS: Record<ItemSize, number> = { small: 8, normal: 11, large: 14 };
export const LABEL_PX: Record<ItemSize, number> = { small: 13, normal: 15, large: 19 };
const MARGIN = 24;          // what lies this far off the canvas is still placed (a mark's halo, a label's start)
const DRAPE_MAX = 32;       // a segment's steps over the land, at most

function onLand(ground: Ground, m: Mat4, p: MapPoint, width: number, height: number):
    { x: number; y: number } | null {
  const x = p.x * ground.perPixel[0];
  const z = p.y * ground.perPixel[1];
  const h = ground.heightAt(x, z);
  const c = project(m, [x, Number.isNaN(h) ? 0 : h * EXAGGERATION, z]);  // not shown: at the datum, flat
  if (c.w <= 0) return null;
  return { x: ((c.x + 1) / 2) * width, y: ((1 - c.y) / 2) * height };
}

function draped(ground: Ground, m: Mat4, points: MapPoint[], closed: boolean, width: number, height: number):
    { x: number; y: number }[] | null {
  const out: { x: number; y: number }[] = [];
  const n = points.length;
  const segments = closed ? n : n - 1;
  for (let i = 0; i < segments; ++i) {
    const a = points[i] as MapPoint;
    const b = points[(i + 1) % n] as MapPoint;
    const metres = Math.hypot((b.x - a.x) * ground.perPixel[0], (b.y - a.y) * ground.perPixel[1]);
    const steps = Math.max(1, Math.min(DRAPE_MAX, Math.ceil(metres / Math.max(1, ground.step))));
    for (let s = 0; s < steps; ++s) {
      const f = s / steps;
      const q = onLand(ground, m, { x: a.x + (b.x - a.x) * f, y: a.y + (b.y - a.y) * f }, width, height);
      if (q === null) return null;  // behind the eye: left out whole rather than drawn torn
      out.push(q);
    }
  }
  if (!closed) {
    const q = onLand(ground, m, points[n - 1] as MapPoint, width, height);
    if (q === null) return null;
    out.push(q);
  }
  return out;
}

const FADE_BANDS = 8;  // a fading line's strokes
const THIN_UNDER = 1.5;  // a line's points closer than this, in CSS pixels, to the last kept are left out (D319)

/** A line's points thinned on the canvas: each closer than THIN_UNDER to the last kept is left out, the last kept. */
function thinned(points: { x: number; y: number }[]): { x: number; y: number }[] {
  const out: { x: number; y: number }[] = [];
  points.forEach((p, k) => {
    const last = out[out.length - 1];
    if (last === undefined || k === points.length - 1 || Math.hypot(p.x - last.x, p.y - last.y) >= THIN_UNDER) {
      out.push(p);
    }
  });
  return out;
}

/** Whether any segment of a line or an area's edge comes onto the canvas, though all its points lie off it (D319). */
function onCanvas(points: { x: number; y: number }[], closed: boolean, width: number, height: number): boolean {
  const n = points.length;
  for (let i = 0; i < (closed ? n : n - 1); ++i) {
    const a = points[i] as { x: number; y: number };
    const b = points[(i + 1) % n] as { x: number; y: number };
    if (Math.max(a.x, b.x) >= 0 && Math.min(a.x, b.x) <= width && Math.max(a.y, b.y) >= 0 &&
        Math.min(a.y, b.y) <= height) {
      return true;
    }
  }
  return n === 1 && inside(points[0] as { x: number; y: number }, width, height, 0);
}

function inside(p: { x: number; y: number }, width: number, height: number, margin = MARGIN): boolean {
  return p.x >= -margin && p.y >= -margin && p.x <= width + margin && p.y <= height + margin;
}

function meets(a: { x: number; y: number; w: number; h: number }, b: { x: number; y: number; w: number; h: number }):
    boolean {
  return a.x < b.x + b.w && b.x < a.x + a.w && a.y < b.y + b.h && b.y < a.y + a.h;
}

/**
 * Every shown item placed at the timeline's `time`, bottom layer first and in each layer's order. A mark claims its
 * disc; a label, or a mark's own label, that would meet a mark or a label placed before it is left out (the mark
 * stays); an item wholly off the canvas is left out. `measure` gives a text's width at a size in CSS pixels.
 */
export function place(layers: ShownLayer[], m: Mat4, ground: Ground, width: number, height: number, time: number,
                      measure: (text: string, px: number) => number): Placed[] {
  const out: Placed[] = [];
  const boxes: { x: number; y: number; w: number; h: number }[] = [];
  layers.forEach((layer, li) => {
    for (const item of layer.items) {
      const at = itemAt(item, layer.kind, time);
      if (at === null) continue;
      if (layer.kind === "marks" || layer.kind === "labels") {
        const p = onLand(ground, m, at[0] as MapPoint, width, height);
        if (p === null || !inside(p, width, height)) continue;
        if (layer.kind === "labels") {
          const px = LABEL_PX[item.size];
          const w = measure(item.text, px);
          const box = { x: p.x - w / 2 - 3, y: p.y - px / 2 - 3, w: w + 6, h: px + 6 };
          if (boxes.some((b) => meets(b, box))) continue;  // the later one is left out where they would meet
          boxes.push(box);
          out.push({ layer: li, item, points: [p], anchor: p, box });
        } else {
          const r = MARK_RADIUS[item.size];
          boxes.push({ x: p.x - r, y: p.y - r, w: 2 * r, h: 2 * r });
          let labelled = false;
          if (item.text !== "") {
            const px = LABEL_PX.small;
            const w = measure(item.text, px);
            const box = { x: p.x + r + 3, y: p.y - px / 2 - 3, w: w + 6, h: px + 6 };
            labelled = !boxes.some((b) => meets(b, box));
            if (labelled) boxes.push(box);
          }
          out.push({ layer: li, item, points: [p], anchor: p, labelled });
        }
        continue;
      }
      const drapedPoints = draped(ground, m, at, layer.kind === "areas", width, height);
      if (drapedPoints === null || !onCanvas(drapedPoints, layer.kind === "areas", width, height)) continue;
      const points = layer.kind === "lines" ? thinned(drapedPoints) : drapedPoints;
      let anchor: { x: number; y: number };
      if (layer.kind === "areas") {
        const sx = points.reduce((s, p) => s + p.x, 0) / points.length;
        const sy = points.reduce((s, p) => s + p.y, 0) / points.length;
        anchor = { x: sx, y: sy };
      } else {
        anchor = points[Math.floor((points.length - 1) / 2)] as { x: number; y: number };
      }
      out.push({ layer: li, item, points, anchor });
    }
  });
  return out;
}

function toSegment(p: { x: number; y: number }, a: { x: number; y: number }, b: { x: number; y: number }): number {
  const dx = b.x - a.x;
  const dy = b.y - a.y;
  const length2 = dx * dx + dy * dy;
  const t = length2 === 0 ? 0 : Math.max(0, Math.min(1, ((p.x - a.x) * dx + (p.y - a.y) * dy) / length2));
  return Math.hypot(p.x - (a.x + t * dx), p.y - (a.y + t * dy));
}

function within(p: { x: number; y: number }, poly: { x: number; y: number }[]): boolean {
  let odd = false;
  for (let i = 0, j = poly.length - 1; i < poly.length; j = i++) {
    const a = poly[i] as { x: number; y: number };
    const b = poly[j] as { x: number; y: number };
    if ((a.y > p.y) !== (b.y > p.y) && p.x < ((b.x - a.x) * (p.y - a.y)) / (b.y - a.y) + a.x) odd = !odd;
  }
  return odd;
}

/** The item under a point of the canvas, the topmost drawn first: a mark within its halo, a label within its words, a
 * line within 6 pixels, an area containing it; -1 for none. */
export function hit(placed: Placed[], layers: ShownLayer[], x: number, y: number): number {
  const p = { x, y };
  for (let i = placed.length - 1; i >= 0; --i) {
    const it = placed[i] as Placed;
    const kind = layers[it.layer]?.kind;
    if (kind === "marks" && Math.hypot(x - it.anchor.x, y - it.anchor.y) <= MARK_RADIUS[it.item.size] + 3) return i;
    if (kind === "labels" && it.box && x >= it.box.x && y >= it.box.y && x <= it.box.x + it.box.w &&
        y <= it.box.y + it.box.h) return i;
    if (kind === "lines") {
      for (let k = 1; k < it.points.length; ++k) {
        if (toSegment(p, it.points[k - 1] as { x: number; y: number }, it.points[k] as { x: number; y: number }) <= 6) {
          return i;
        }
      }
    }
  }
  for (let i = placed.length - 1; i >= 0; --i) {
    const it = placed[i] as Placed;
    if (layers[it.layer]?.kind === "areas" && within(p, it.points)) return i;
  }
  return -1;
}

/** The item nearest a point (the view's centre), for the focus walk's start; -1 for none. */
export function nearest(placed: Placed[], x: number, y: number): number {
  let best = -1;
  let bestDistance = Infinity;
  placed.forEach((it, i) => {
    const d = Math.hypot(it.anchor.x - x, it.anchor.y - y);
    if (d < bestDistance) {
      best = i;
      bestDistance = d;
    }
  });
  return best;
}

/**
 * The focus walk's step (§4's focus in game, the same in the browser): from one item to the nearest in a direction
 * (dx, dy on the canvas), an item more across than along costing more; -1 where there is none that way. Items at one
 * place (a mark at an area's middle) are walked in turn first, in the order they are drawn, whichever arrow it is.
 */
export function stepFrom(placed: Placed[], from: number, dx: number, dy: number): number {
  const a = placed[from]?.anchor;
  if (a === undefined) return -1;
  for (let i = from + 1; i < placed.length; ++i) {
    const b = (placed[i] as Placed).anchor;
    if (Math.hypot(b.x - a.x, b.y - a.y) < 2) return i;
  }
  let best = -1;
  let bestScore = Infinity;
  placed.forEach((it, i) => {
    if (i === from) return;
    const vx = it.anchor.x - a.x;
    const vy = it.anchor.y - a.y;
    const along = vx * dx + vy * dy;
    const distance = Math.hypot(vx, vy);
    if (along <= 0 || distance < 2) return;  // at its own place: walked in turn above, never stepped back to
    const score = distance * (1 + 2 * (1 - along / distance));
    if (score < bestScore) {
      best = i;
      bestScore = score;
    }
  });
  return best;
}

/** The colours the overlay draws in, from the map tokens (invariant 13). */
export interface OverlayColours {
  halo: string;
  tone: Record<MapTone, string>;
  areaFill: Record<MapTone, string>;
  glow: string;
  focus: string;
}

export function overlayColours(read: (name: string) => string): OverlayColours {
  const v = (name: string): string => read(name).trim();
  const fill = (name: string): string => {  // a tone's fill, as map.area.fill is map.area's: a fifth of it
    const [r, g, b] = parseColour(v(name));
    return `rgb(${Math.round(r * 255)} ${Math.round(g * 255)} ${Math.round(b * 255)} / 20%)`;
  };
  return {
    halo: v("--map-halo"),
    tone: { mark: v("--map-mark"), thread: v("--map-thread"), area: v("--map-area"), label: v("--map-label") },
    areaFill: { mark: fill("--map-mark"), thread: fill("--map-thread"), area: v("--map-area-fill"),
      label: fill("--map-label") },
    glow: v("--map-glow"),
    focus: v("--gold-hi"),
  };
}

/** What the draw marks out: the item under the pointer, the item with focus, and new items' flare (0 to 1, once). */
export type GlowLevel = "full" | "soft" | "off";

/** The glow's strength at a level (D314): whole, half, or none at all, hover and focus included. */
export function glowAlpha(level: GlowLevel): number {
  return level === "off" ? 0 : level === "soft" ? 0.5 : 1;
}

/** A level as a space's setting holds it: full, soft or off; anything else, or none, full (D314). */
export function glowLevel(value: unknown): GlowLevel {
  return value === "soft" || value === "off" ? value : "full";
}

export interface OverlayState {
  hover: number; focus: number; flare: number; serif: string; sans: string;
  glow?: GlowLevel;  // the map's glow level (D314); full without one
}

function path(ctx: CanvasRenderingContext2D, points: { x: number; y: number }[], closed: boolean): void {
  ctx.beginPath();
  points.forEach((p, i) => (i === 0 ? ctx.moveTo(p.x, p.y) : ctx.lineTo(p.x, p.y)));
  if (closed) ctx.closePath();
}

function icon(ctx: CanvasRenderingContext2D, name: Icon | undefined, x: number, y: number, radius: number,
              colour: string): void {
  const shape = name !== undefined ? ICONS[name] : undefined;
  ctx.strokeStyle = colour;
  ctx.lineCap = "round";
  if (shape === undefined) {
    ctx.beginPath();
    ctx.arc(x, y, radius * 0.3, 0, Math.PI * 2);
    ctx.fillStyle = colour;
    ctx.fill();
    return;
  }
  const scale = (radius * 1.25) / ICON_SIZE;
  const ox = x - (ICON_SIZE * scale) / 2;
  const oy = y - (ICON_SIZE * scale) / 2;
  ctx.lineWidth = Math.max(1, 1.5 * scale);
  for (const [x0, y0, x1, y1] of shape.segments) {
    ctx.beginPath();
    ctx.moveTo(ox + (x0 ?? 0) * scale, oy + (y0 ?? 0) * scale);
    ctx.lineTo(ox + (x1 ?? 0) * scale, oy + (y1 ?? 0) * scale);
    ctx.stroke();
  }
  for (const [cx, cy, r] of shape.rings) {
    ctx.beginPath();
    ctx.arc(ox + (cx ?? 0) * scale, oy + (cy ?? 0) * scale, (r ?? 0) * scale, 0, Math.PI * 2);
    ctx.stroke();
  }
}

function words(ctx: CanvasRenderingContext2D, text: string, x: number, y: number, px: number, font: string,
               colour: string, halo: string, align: CanvasTextAlign): void {
  ctx.font = `600 ${px}px ${font}`;
  ctx.textAlign = align;
  ctx.textBaseline = "middle";
  ctx.lineJoin = "round";
  ctx.lineWidth = 4;
  ctx.strokeStyle = halo;
  ctx.strokeText(text, x, y);
  ctx.fillStyle = colour;
  ctx.fillText(text, x, y);
}

/** Draws what `place` placed, in its order, onto a canvas the size of the relief's (CSS pixels, already scaled). */
export function drawOverlay(ctx: CanvasRenderingContext2D, placed: Placed[], layers: ShownLayer[],
                            colours: OverlayColours, state: OverlayState): void {
  const glow = glowAlpha(state.glow ?? "full");
  placed.forEach((it, i) => {
    const layer = layers[it.layer];
    if (layer === undefined) return;
    const tone = colours.tone[layer.tone];
    const lit = i === state.hover || i === state.focus;
    if (layer.kind === "areas") {
      path(ctx, it.points, true);
      ctx.fillStyle = colours.areaFill[layer.tone];
      ctx.fill();
      ctx.lineWidth = lit ? 2.5 : 1.5;
      ctx.strokeStyle = tone;
      ctx.stroke();
    } else if (layer.kind === "lines") {
      path(ctx, it.points, false);
      ctx.lineJoin = "round";
      ctx.lineCap = "round";
      if (glow > 0) {
        ctx.lineWidth = lit ? 9 : 6;
        ctx.strokeStyle = colours.glow;  // the still glow along it (G22 (a)), at the map's level (D314)
        ctx.globalAlpha = glow;
        ctx.stroke();
        ctx.globalAlpha = 1;
      }
      const n = it.points.length;
      ctx.lineWidth = 2.5;
      ctx.strokeStyle = tone;
      if (!it.item.fade) {
        path(ctx, it.points, false);  // one path, one stroke, however long the line (D319)
        ctx.stroke();
      } else {
        // Older points fainter (D89), in eight bands of the line's length, each one path: a long trail is eight
        // strokes rather than one a segment.
        const bands = Math.min(FADE_BANDS, n - 1);
        for (let band = 0; band < bands; ++band) {
          const from = Math.floor((band * (n - 1)) / bands);
          const to = Math.floor(((band + 1) * (n - 1)) / bands);
          ctx.globalAlpha = 0.35 + (0.65 * (band + 1)) / bands;
          path(ctx, it.points.slice(from, to + 1), false);
          ctx.stroke();
        }
        ctx.globalAlpha = 1;
      }
    } else if (layer.kind === "marks") {
      const r = MARK_RADIUS[it.item.size];
      const { x, y } = it.anchor;
      if (glow > 0) {
        ctx.beginPath();
        ctx.arc(x, y, r + (lit ? 6 : 4), 0, Math.PI * 2);
        ctx.fillStyle = colours.glow;
        ctx.globalAlpha = glow;
        ctx.fill();
        ctx.globalAlpha = 1;
      }
      if (it.item.fresh && state.flare > 0) {  // the one flare of a thing new since the map was last opened (D310)
        ctx.beginPath();
        ctx.arc(x, y, r + 4 + 14 * (1 - state.flare), 0, Math.PI * 2);
        ctx.lineWidth = 2;
        ctx.strokeStyle = tone;
        ctx.globalAlpha = state.flare;
        ctx.stroke();
        ctx.globalAlpha = 1;
      }
      ctx.beginPath();
      ctx.arc(x, y, r, 0, Math.PI * 2);
      ctx.fillStyle = colours.halo;
      ctx.fill();
      ctx.lineWidth = 1.5;
      ctx.strokeStyle = tone;
      ctx.stroke();
      icon(ctx, layer.icon, x, y, r, tone);
      if (it.labelled === true) {
        words(ctx, it.item.text, x + r + 6, y, LABEL_PX.small, state.sans, tone, colours.halo, "left");
      }
    } else {
      words(ctx, it.item.text, it.anchor.x, it.anchor.y, LABEL_PX[it.item.size], state.serif, tone, colours.halo,
            "center");
    }
    if (i === state.focus) {
      ctx.beginPath();
      const r = layer.kind === "marks" ? MARK_RADIUS[it.item.size] + 5 : 10;
      if (layer.kind === "labels" && it.box) {
        ctx.rect(it.box.x - 2, it.box.y - 2, it.box.w + 4, it.box.h + 4);
      } else {
        ctx.arc(it.anchor.x, it.anchor.y, r, 0, Math.PI * 2);
      }
      ctx.lineWidth = 2;
      ctx.strokeStyle = colours.focus;
      ctx.stroke();
    }
  });
}
