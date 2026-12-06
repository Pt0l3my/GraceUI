// SPDX-License-Identifier: MIT
// overlay.ts: what a graph draws over its scene in the browser (proposal 0020 §2.5, §2.6), pure where it can be: where
// each node falls on the screen, which labels show (the focus's, the pointer's, the focus's neighbours', then the
// nearest, never two overlapping), the time axis's ticks in play time, and the plain look's drawing on a 2D canvas (for
// weaker PCs, and wherever WebGL2 is missing). Labels sit on plates of graph.plate, so that they read at 4.5:1 whatever
// glows behind them (invariant 13).
import { project, type Mat4 } from "../map/camera.ts";
import { playTime } from "../map/layers.ts";
import { ICONS, ICON_SIZE, ICON_STROKE } from "../icons.ts";
import { NODE_RADIUS, linkAlpha, type GraphColours, type SceneLink, type SceneNode } from "./scene.ts";

export interface OnScreen {
  x: number;
  y: number;
  depth: number;   // the eye's distance along its view: larger is farther
  r: number;       // the body's radius in pixels
  front: boolean;  // in front of the eye
}

export function onScreen(nodes: readonly SceneNode[], vp: Mat4, proj: Mat4, width: number, height: number): OnScreen[] {
  const focal = (proj[5] ?? 1) * height / 2;
  return nodes.map((n) => {
    const p = project(vp, [n.x, n.y, n.z]);
    const front = p.w > 0;
    return { x: (p.x * 0.5 + 0.5) * width, y: (0.5 - p.y * 0.5) * height, depth: p.w, front,
             r: front ? (NODE_RADIUS * n.size * focal) / p.w : 0 };
  });
}

/** The shown node under a point, the nearest the eye where bodies overlap; −1 for none. */
export function pick(at: readonly OnScreen[], shown: readonly boolean[], x: number, y: number): number {
  let best = -1;
  let bestDepth = Infinity;
  at.forEach((p, i) => {
    if (!p.front || shown[i] === false) return;
    const reach = Math.max(p.r, 7);  // a target of 14 px at least, however far
    if ((p.x - x) ** 2 + (p.y - y) ** 2 <= reach * reach && p.depth < bestDepth) {
      best = i;
      bestDepth = p.depth;
    }
  });
  return best;
}

export interface Placed {
  node: number;
  x: number;       // the plate's left
  y: number;       // its top
  w: number;
  h: number;
  text: string;
}

export const PLATE_PAD_X = 6;
export const PLATE_H = 20;

/**
 * The labels to draw: the wanted ones first, in their order, then the nearest shown nodes, up to `max` in all; each
 * below its body, left out where it would overlap one already placed or fall off the screen.
 */
export function placeLabels(at: readonly OnScreen[], shown: readonly boolean[], labels: readonly string[],
                            wanted: readonly number[], max: number, width: number, height: number,
                            measure: (text: string) => number,
                            taken: readonly { x: number; y: number; w: number; h: number }[] = []): Placed[] {
  const order: number[] = [];
  const seen = new Set<number>();
  for (const i of wanted) {
    if (i >= 0 && !seen.has(i)) {
      seen.add(i);
      order.push(i);
    }
  }
  const rest = at.map((p, i) => i).filter((i) => !seen.has(i) && at[i]!.front && shown[i] !== false)
    .sort((a, b) => at[a]!.depth - at[b]!.depth);
  order.push(...rest);
  const placed: Placed[] = [];
  for (const i of order) {
    if (placed.length >= max) break;
    const p = at[i];
    const text = labels[i];
    if (p === undefined || text === undefined || !p.front || shown[i] === false) continue;
    const w = Math.ceil(measure(text)) + PLATE_PAD_X * 2;
    const x = Math.round(p.x - w / 2);
    const y = Math.round(p.y + p.r + 4);
    if (x < 2 || y < 2 || x + w > width - 2 || y + PLATE_H > height - 2) continue;
    if ([...taken, ...placed].some((q) => x < q.x + q.w + 4 && q.x < x + w + 4 && y < q.y + q.h + 2 &&
                                          q.y < y + PLATE_H + 2)) {
      continue;
    }
    placed.push({ node: i, x, y, w, h: PLATE_H, text });
  }
  return placed;
}

const TICK_STEPS = [60, 300, 600, 900, 1800, 3600, 7200, 10800, 21600, 43200, 86400, 172800, 432000];

/** The time axis's ticks: round play times a step apart, at most `max`, each at its place along the axis. */
export function axisTicks(axis: readonly [number, number][], max = 8): { t: number; x: number }[] {
  if (axis.length === 0) return [];
  const first = axis[0]![0];
  const last = axis[axis.length - 1]![0];
  if (axis.length === 1 || last === first) return [{ t: first, x: axis[0]![1] }];
  const fits = (s: number): boolean => Math.floor(last / s) - Math.ceil(first / s) + 1 <= max;
  const step = TICK_STEPS.find(fits) ?? TICK_STEPS[TICK_STEPS.length - 1]!;
  const out: { t: number; x: number }[] = [];
  let j = 0;
  for (let t = Math.ceil(first / step) * step; t <= last; t += step) {
    while (j < axis.length - 2 && axis[j + 1]![0] < t) ++j;
    const [t0, x0] = axis[j]!;
    const [t1, x1] = axis[j + 1]!;
    out.push({ t, x: t1 === t0 ? x0 : x0 + ((t - t0) / (t1 - t0)) * (x1 - x0) });
  }
  return out;
}

export function tickWords(t: number): string {
  return t === 0 ? "Start" : playTime(t);
}

export interface TickPlate {
  x: number;  // the plate's left
  y: number;  // its top
  w: number;
  h: number;
  text: string;
}

/** The axis's words where they fall, each on its plate below its tick; one that would overlap another is left out. */
export function placeTicks(points: readonly { x: number; y: number; text: string }[], width: number, height: number,
                           measure: (text: string) => number): TickPlate[] {
  const out: TickPlate[] = [];
  for (const p of points) {
    const w = Math.ceil(measure(p.text)) + PLATE_PAD_X * 2;
    const x = Math.round(p.x - w / 2);
    const y = Math.round(p.y + 6);
    if (x < 2 || y < 2 || x + w > width - 2 || y + PLATE_H > height - 2) continue;
    if (out.some((q) => x < q.x + q.w + 6 && q.x < x + w + 6 && y < q.y + q.h + 2 && q.y < y + PLATE_H + 2)) continue;
    out.push({ x, y, w, h: PLATE_H, text: p.text });
  }
  return out;
}

function plate(ctx: CanvasRenderingContext2D, x: number, y: number, w: number, h: number, colour: string): void {
  ctx.fillStyle = colour;
  ctx.beginPath();
  ctx.roundRect(x, y, w, h, 4);
  ctx.fill();
}

/** The labels and the axis's words, on their plates. */
export function drawLabels(ctx: CanvasRenderingContext2D, placed: readonly Placed[], ticks: readonly TickPlate[],
                           colours: GraphColours, font: string, focus: number): void {
  ctx.font = font;
  ctx.textBaseline = "middle";
  ctx.textAlign = "left";
  for (const t of ticks) {
    plate(ctx, t.x, t.y, t.w, t.h, colours.plate);
    ctx.fillStyle = colours.label;
    ctx.fillText(t.text, t.x + PLATE_PAD_X, t.y + t.h / 2 + 0.5);
  }
  for (const p of placed) {
    plate(ctx, p.x, p.y, p.w, p.h, colours.plate);
    if (p.node === focus) {
      ctx.strokeStyle = colours.focus;
      ctx.lineWidth = 1;
      ctx.beginPath();
      ctx.roundRect(p.x + 0.5, p.y + 0.5, p.w - 1, p.h - 1, 4);
      ctx.stroke();
    }
    ctx.fillStyle = colours.label;
    ctx.fillText(p.text, p.x + PLATE_PAD_X, p.y + p.h / 2 + 0.5);
  }
}

function icon(ctx: CanvasRenderingContext2D, name: string, cx: number, cy: number, size: number): void {
  const shape = ICONS[name];
  if (shape === undefined) return;
  const k = size / ICON_SIZE;
  const ox = cx - size / 2;
  const oy = cy - size / 2;
  ctx.lineWidth = Math.max(1, ICON_STROKE * k);
  ctx.lineCap = "round";
  ctx.beginPath();
  for (const [x0, y0, x1, y1] of shape.segments) {
    ctx.moveTo(ox + x0! * k, oy + y0! * k);
    ctx.lineTo(ox + x1! * k, oy + y1! * k);
  }
  for (const [x, y, r] of shape.rings) {
    ctx.moveTo(ox + (x! + r!) * k, oy + y! * k);
    ctx.arc(ox + x! * k, oy + y! * k, r! * k, 0, Math.PI * 2);
  }
  ctx.stroke();
}

/** The plain look: flat discs with their icons and plain lines, far first, on the graph's ground. */
export function drawPlain(ctx: CanvasRenderingContext2D, nodes: readonly SceneNode[], links: readonly SceneLink[],
                          at: readonly OnScreen[], shown: readonly boolean[], colours: GraphColours, focus: number,
                          hover: number, width: number, height: number, faint?: readonly boolean[]): void {
  const css = (c: readonly number[]): string =>
    `rgb(${Math.round(c[0]! * 255)} ${Math.round(c[1]! * 255)} ${Math.round(c[2]! * 255)} / ${c[3] ?? 1})`;
  ctx.fillStyle = css(colours.ground);
  ctx.fillRect(0, 0, width, height);
  for (const l of links) {
    const a = at[l.a];
    const b = at[l.b];
    if (a === undefined || b === undefined || !a.front || !b.front || shown[l.a] === false || shown[l.b] === false) {
      continue;
    }
    const lead = focus >= 0 ? focus : hover;
    ctx.strokeStyle = l.thread ? colours.toneCss[0]! : css(colours.link);
    ctx.globalAlpha = linkAlpha(l, lead) * (faint?.[l.a] === true || faint?.[l.b] === true ? 0.35 : 1);
    ctx.lineWidth = l.thread ? 2.5 : 1.25;
    ctx.beginPath();
    ctx.moveTo(a.x, a.y);
    ctx.lineTo(b.x, b.y);
    ctx.stroke();
  }
  ctx.globalAlpha = 1;
  const order = nodes.map((_, i) => i).filter((i) => at[i]!.front && shown[i] !== false)
    .sort((a, b) => at[b]!.depth - at[a]!.depth);
  for (const i of order) {
    const p = at[i]!;
    const n = nodes[i]!;
    const r = Math.max(p.r, 5);
    ctx.globalAlpha = faint?.[i] === true ? 0.35 : 1;  // outside a framed chain (proposal 0021 §2.5)
    ctx.fillStyle = colours.plate;
    ctx.strokeStyle = colours.toneCss[n.tone % colours.toneCss.length]!;
    ctx.lineWidth = i === focus ? 3 : i === hover ? 2.5 : 1.75;
    ctx.beginPath();
    ctx.arc(p.x, p.y, r, 0, Math.PI * 2);
    ctx.fill();
    ctx.stroke();
    if (r >= 8) {
      icon(ctx, n.icon, p.x, p.y, r * 1.15);
    }
    if (i === focus) {
      ctx.strokeStyle = colours.focus;
      ctx.lineWidth = 2;
      ctx.beginPath();
      ctx.arc(p.x, p.y, r + 4, 0, Math.PI * 2);
      ctx.stroke();
    }
  }
  ctx.globalAlpha = 1;
}
