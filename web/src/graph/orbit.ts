// SPDX-License-Identifier: MIT
// orbit.ts: a graph's camera (proposal 0020 §2.6), pure. The world is the layout's: x along time, y up, z across. The
// camera orbits a target: its yaw round the vertical, its pitch above the level (never past straight above or below,
// so that up stays up), and its distance. It moves only when the player drags, scrolls or presses a key (invariant 14).
import { lookAt, multiply, perspective, type Mat4, type Vec3 } from "../map/camera.ts";

export interface GraphOrbit {
  target: Vec3;
  distance: number;
  yaw: number;    // radians round the vertical; 0 looks along −z, across the time axis
  pitch: number;  // radians above the level
}

export const GRAPH_FOV_Y = (40 * Math.PI) / 180;
export const PITCH_LIMIT = (80 * Math.PI) / 180;
const HOME_YAW = -0.32;
const HOME_PITCH = 0.3;

export interface GraphExtent {
  length: number;  // the time axis's length
  radius: number;  // the outermost kind's radius
}

const HOME_FILL = 0.84;    // the share of the frame the things fill, the rest for their labels
const HOME_MARGIN = 0.7;   // round each thing, in the world's units: its body and its light
const HOME_NEAREST = 12;   // so that one thing alone keeps its size, with its floor about it

/**
 * The view that shows the whole graph: a little from the side and above, so that its depth reads. With the places of
 * the things it shows, it is the nearest that holds them all, their middle in the frame's (D509): a graph of a few
 * things, all to one side of the axis, would stand at the frame's edge otherwise. Without any, the extent's own. As
 * grace-view's graph_home.
 */
export function graphHome(extent: GraphExtent, aspect: number, points: readonly Vec3[] = []): GraphOrbit {
  const halfX = extent.length / 2 + extent.radius * 0.6 + 0.8;
  const halfY = extent.radius + 1.2;
  const tanY = Math.tan(GRAPH_FOV_Y / 2);
  const tanX = tanY * Math.max(aspect, 0.2);
  if (points.length > 0) return holding(points, tanX * HOME_FILL, tanY * HOME_FILL);
  const distance = Math.max(halfX / tanX, halfY / tanY, 5) + extent.radius * 0.6;
  // A little below the axis, so that the floor beneath it shows too.
  return { target: [0, -extent.radius * 0.3, 0], distance, yaw: HOME_YAW, pitch: HOME_PITCH };
}

// A thing at a across, b up and c towards the eye is within the frame when |a − A| + margin ≤ tan × (E − c), the eye at A
// across, B up and E out: so A and B are each the middle of the two sides' bounds, and E the least that parts them.
function holding(points: readonly Vec3[], tanX: number, tanY: number): GraphOrbit {
  const [sy, cy, sp, cp] = [Math.sin(HOME_YAW), Math.cos(HOME_YAW), Math.sin(HOME_PITCH), Math.cos(HOME_PITCH)];
  const right: Vec3 = [cy, 0, -sy];
  const up: Vec3 = [-sp * sy, cp, -sp * cy];
  const out: Vec3 = [cp * sy, sp, cp * cy];
  const dot = (p: Vec3, q: Vec3): number => p[0] * q[0] + p[1] * q[1] + p[2] * q[2];
  let [x0, x1, y0, y1, z0, z1] = [Infinity, -Infinity, Infinity, -Infinity, Infinity, -Infinity];
  for (const p of points) {
    const [a, b, c] = [dot(p, right), dot(p, up), dot(p, out)];
    x0 = Math.min(x0, a - tanX * c);
    x1 = Math.max(x1, a + tanX * c);
    y0 = Math.min(y0, b - tanY * c);
    y1 = Math.max(y1, b + tanY * c);
    z0 = Math.min(z0, c);
    z1 = Math.max(z1, c);
  }
  const eye = Math.max((x1 - x0 + 2 * HOME_MARGIN) / (2 * tanX), (y1 - y0 + 2 * HOME_MARGIN) / (2 * tanY));
  const [a, b, c] = [(x0 + x1) / 2, (y0 + y1) / 2, (z0 + z1) / 2];
  return {
    target: [a * right[0] + b * up[0] + c * out[0], a * right[1] + b * up[1] + c * out[1],
             a * right[2] + b * up[2] + c * out[2]],
    distance: Math.max(eye - c, HOME_NEAREST), yaw: HOME_YAW, pitch: HOME_PITCH,
  };
}

/**
 * The view that frames some points (a chain's steps, proposal 0021 §2.5): its yaw and pitch kept, its target their
 * middle, its distance the one that holds them all with a body's margin, at least 3; the same points, the same view, a
 * jump on the player's press and never a glide (invariant 14). As grace-view's graph_fit.
 */
export function graphFit(o: GraphOrbit, points: readonly Vec3[], aspect: number): GraphOrbit {
  if (points.length === 0) return o;
  const lo: Vec3 = [Infinity, Infinity, Infinity];
  const hi: Vec3 = [-Infinity, -Infinity, -Infinity];
  for (const p of points) {
    for (let k = 0; k < 3; ++k) {
      lo[k] = Math.min(lo[k]!, p[k]!);
      hi[k] = Math.max(hi[k]!, p[k]!);
    }
  }
  const target: Vec3 = [(lo[0] + hi[0]) / 2, (lo[1] + hi[1]) / 2, (lo[2] + hi[2]) / 2];
  let r = 0;
  for (const p of points) {
    r = Math.max(r, Math.hypot(p[0] - target[0], p[1] - target[1], p[2] - target[2]));
  }
  const tan = Math.tan(GRAPH_FOV_Y / 2) * Math.min(1, Math.max(aspect, 0.2));
  return { ...o, target, distance: Math.max((r + 1) / tan, 3) };
}

export function eyeOfGraph(o: GraphOrbit): Vec3 {
  const c = Math.cos(o.pitch);
  return [o.target[0] + o.distance * c * Math.sin(o.yaw), o.target[1] + o.distance * Math.sin(o.pitch),
          o.target[2] + o.distance * c * Math.cos(o.yaw)];
}

export interface GraphMatrices {
  view: Mat4;
  proj: Mat4;
  vp: Mat4;
  eye: Vec3;
  near: number;
  far: number;
}

export function graphMatrices(o: GraphOrbit, aspect: number, extent: GraphExtent): GraphMatrices {
  const eye = eyeOfGraph(o);
  const reach = extent.length + extent.radius * 8 + 20;
  const near = Math.max(0.05, o.distance * 0.01);
  const far = o.distance + reach * 2;
  const view = lookAt(eye, o.target, [0, 1, 0]);
  const proj = perspective(GRAPH_FOV_Y, aspect, near, far);
  return { view, proj, vp: multiply(proj, view), eye, near, far };
}

export function clampGraphOrbit(o: GraphOrbit, extent: GraphExtent): GraphOrbit {
  const reach = extent.length / 2 + extent.radius * 4 + 10;
  const clamp = (v: number, lo: number, hi: number): number => Math.min(hi, Math.max(lo, v));
  return {
    target: [clamp(o.target[0], -reach, reach), clamp(o.target[1], -reach / 2, reach / 2),
             clamp(o.target[2], -reach, reach)],
    distance: clamp(o.distance, 1.5, reach * 6 + 40),
    yaw: ((o.yaw % (2 * Math.PI)) + 3 * Math.PI) % (2 * Math.PI) - Math.PI,
    pitch: clamp(o.pitch, -PITCH_LIMIT, PITCH_LIMIT),
  };
}

/** Turned by a drag of dx, dy pixels: a full width of drag a half turn. */
export function turned(o: GraphOrbit, dx: number, dy: number, width: number): GraphOrbit {
  const k = Math.PI / Math.max(width, 1);
  return { ...o, yaw: o.yaw - dx * k, pitch: o.pitch + dy * k };
}

/** Panned by dx, dy pixels, in the plane facing the eye, the point under the pointer staying under it. */
export function panned(o: GraphOrbit, dx: number, dy: number, height: number): GraphOrbit {
  const perPixel = (2 * o.distance * Math.tan(GRAPH_FOV_Y / 2)) / Math.max(height, 1);
  const right: Vec3 = [Math.cos(o.yaw), 0, -Math.sin(o.yaw)];
  const up: Vec3 = [-Math.sin(o.pitch) * Math.sin(o.yaw), Math.cos(o.pitch), -Math.sin(o.pitch) * Math.cos(o.yaw)];
  const t = o.target;
  return { ...o, target: [t[0] - (right[0] * dx - up[0] * dy) * perPixel, t[1] + up[1] * dy * perPixel,
                          t[2] - (right[2] * dx - up[2] * dy) * perPixel] };
}

/** Zoomed by a factor (above 1 nearer). */
export function zoomed(o: GraphOrbit, factor: number): GraphOrbit {
  return { ...o, distance: o.distance / factor };
}
