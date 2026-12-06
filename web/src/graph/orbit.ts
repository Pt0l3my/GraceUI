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

/** The view that shows the whole graph: a little from the side and above, so that its depth reads. */
export function graphHome(extent: GraphExtent, aspect: number): GraphOrbit {
  const halfX = extent.length / 2 + extent.radius * 0.6 + 0.8;
  const halfY = extent.radius + 1.2;
  const tanY = Math.tan(GRAPH_FOV_Y / 2);
  const tanX = tanY * Math.max(aspect, 0.2);
  const distance = Math.max(halfX / tanX, halfY / tanY, 5) + extent.radius * 0.6;
  // A little below the axis, so that the floor beneath it shows too.
  return { target: [0, -extent.radius * 0.3, 0], distance, yaw: HOME_YAW, pitch: HOME_PITCH };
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
