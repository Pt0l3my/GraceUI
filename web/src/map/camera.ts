// SPDX-License-Identifier: MIT
// camera.ts: the 3D relief's camera (DESIGN §4.13, G27 (a): tilt, rotate and zoom), pure. The world is in metres:
// X east, Y up, Z south, so the map's top row (north) is at Z = 0, as an image's top row is. The camera orbits a target on
// the ground: its distance, its yaw (0 looks north) and its pitch from straight down (0) to 60° (never to the horizon,
// so every ray from the screen meets the ground). Matrices are column-major, as WebGL takes them.

export type Mat4 = Float32Array;
export type Vec3 = [number, number, number];

export interface Orbit {
  x: number;         // the target, in metres east of the map's west edge
  z: number;         // the target, in metres south of its north edge
  distance: number;  // from the target to the eye, in metres
  yaw: number;       // radians; 0 looks north, π/2 east
  pitch: number;     // radians from straight down
}

export const FOV_Y = (45 * Math.PI) / 180;
export const PITCH_MAX = (60 * Math.PI) / 180;
export const EXAGGERATION = 1.5;  // the relief's heights, drawn half as tall again (proposal 0016: D298's view)

export function identity(): Mat4 {
  const m = new Float32Array(16);
  m[0] = m[5] = m[10] = m[15] = 1;
  return m;
}

export function multiply(a: Mat4, b: Mat4): Mat4 {
  const out = new Float32Array(16);
  for (let c = 0; c < 4; ++c) {
    for (let r = 0; r < 4; ++r) {
      let sum = 0;
      for (let k = 0; k < 4; ++k) {
        sum += (a[k * 4 + r] ?? 0) * (b[c * 4 + k] ?? 0);
      }
      out[c * 4 + r] = sum;
    }
  }
  return out;
}

export function perspective(fovY: number, aspect: number, near: number, far: number): Mat4 {
  const f = 1 / Math.tan(fovY / 2);
  const m = new Float32Array(16);
  m[0] = f / aspect;
  m[5] = f;
  m[10] = (far + near) / (near - far);
  m[11] = -1;
  m[14] = (2 * far * near) / (near - far);
  return m;
}

function sub(a: Vec3, b: Vec3): Vec3 {
  return [a[0] - b[0], a[1] - b[1], a[2] - b[2]];
}
function cross(a: Vec3, b: Vec3): Vec3 {
  return [a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]];
}
function dot(a: Vec3, b: Vec3): number {
  return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}
export function normalise(a: Vec3): Vec3 {
  const l = Math.hypot(a[0], a[1], a[2]) || 1;
  return [a[0] / l, a[1] / l, a[2] / l];
}

export function lookAt(eye: Vec3, target: Vec3, up: Vec3): Mat4 {
  const f = normalise(sub(target, eye));
  const s = normalise(cross(f, up));
  const u = cross(s, f);
  const m = identity();
  m[0] = s[0]; m[4] = s[1]; m[8] = s[2];
  m[1] = u[0]; m[5] = u[1]; m[9] = u[2];
  m[2] = -f[0]; m[6] = -f[1]; m[10] = -f[2];
  m[12] = -dot(s, eye);
  m[13] = -dot(u, eye);
  m[14] = dot(f, eye);
  return m;
}

/** The eye's place and its up, for an orbit around a target at a ground height (metres, already exaggerated). */
export function eyeOf(o: Orbit, ground: number): { eye: Vec3; target: Vec3; up: Vec3 } {
  const s = Math.sin(o.pitch);
  const c = Math.cos(o.pitch);
  const sy = Math.sin(o.yaw);
  const cy = Math.cos(o.yaw);
  const target: Vec3 = [o.x, ground, o.z];
  const eye: Vec3 = [o.x - o.distance * s * sy, ground + o.distance * c, o.z + o.distance * s * cy];
  // Perpendicular to the view, pointing ahead along the ground when looking straight down (north at yaw 0).
  const up: Vec3 = [c * sy, s, -c * cy];
  return { eye, target, up };
}

export function viewProjection(o: Orbit, ground: number, aspect: number, extent: number): Mat4 {
  const { eye, target, up } = eyeOf(o, ground);
  const near = Math.max(1, o.distance * 0.02);
  const far = o.distance * 4 + extent * 2;
  return multiply(perspective(FOV_Y, aspect, near, far), lookAt(eye, target, up));
}

/** A point's clip coordinates, divided: x and y in −1 to 1 when on screen; w ≤ 0 behind the eye. */
export function project(m: Mat4, p: Vec3): { x: number; y: number; z: number; w: number } {
  const x = (m[0] ?? 0) * p[0] + (m[4] ?? 0) * p[1] + (m[8] ?? 0) * p[2] + (m[12] ?? 0);
  const y = (m[1] ?? 0) * p[0] + (m[5] ?? 0) * p[1] + (m[9] ?? 0) * p[2] + (m[13] ?? 0);
  const z = (m[2] ?? 0) * p[0] + (m[6] ?? 0) * p[1] + (m[10] ?? 0) * p[2] + (m[14] ?? 0);
  const w = (m[3] ?? 0) * p[0] + (m[7] ?? 0) * p[1] + (m[11] ?? 0) * p[2] + (m[15] ?? 0);
  return w > 0 ? { x: x / w, y: y / w, z: z / w, w } : { x, y, z, w };
}

/**
 * Whether a box of the world may show: false only when all eight corners lie beyond one clip plane, which never hides
 * what shows (it may keep a box just off screen).
 */
export function mayShow(m: Mat4, min: Vec3, max: Vec3): boolean {
  const out = [0, 0, 0, 0, 0, 0];
  for (let i = 0; i < 8; ++i) {
    const p: Vec3 = [i & 1 ? max[0] : min[0], i & 2 ? max[1] : min[1], i & 4 ? max[2] : min[2]];
    const x = (m[0] ?? 0) * p[0] + (m[4] ?? 0) * p[1] + (m[8] ?? 0) * p[2] + (m[12] ?? 0);
    const y = (m[1] ?? 0) * p[0] + (m[5] ?? 0) * p[1] + (m[9] ?? 0) * p[2] + (m[13] ?? 0);
    const z = (m[2] ?? 0) * p[0] + (m[6] ?? 0) * p[1] + (m[10] ?? 0) * p[2] + (m[14] ?? 0);
    const w = (m[3] ?? 0) * p[0] + (m[7] ?? 0) * p[1] + (m[11] ?? 0) * p[2] + (m[15] ?? 0);
    if (x < -w) out[0] = (out[0] ?? 0) + 1;
    if (x > w) out[1] = (out[1] ?? 0) + 1;
    if (y < -w) out[2] = (out[2] ?? 0) + 1;
    if (y > w) out[3] = (out[3] ?? 0) + 1;
    if (z < -w) out[4] = (out[4] ?? 0) + 1;
    if (z > w) out[5] = (out[5] ?? 0) + 1;
  }
  return out.every((n) => n < 8);
}

/** The view a map opens on: its whole land from straight above, north up. */
export function home(width: number, depth: number, aspect: number): Orbit {
  const fit = Math.max(depth, width / Math.max(aspect, 0.1));
  return { x: width / 2, z: depth / 2, distance: (fit / 2) / Math.tan(FOV_Y / 2) * 1.08, yaw: 0, pitch: 0 };
}

/** An orbit kept to the map: the target on the land, the distance from close by to the whole land, the pitch bounded. */
export function clampOrbit(o: Orbit, width: number, depth: number): Orbit {
  const far = (Math.max(width, depth) / Math.tan(FOV_Y / 2)) * 1.2;
  const near = Math.max(width, depth) / 400;
  const yaw = ((o.yaw % (2 * Math.PI)) + 2 * Math.PI) % (2 * Math.PI);
  return {
    x: Math.min(width, Math.max(0, o.x)),
    z: Math.min(depth, Math.max(0, o.z)),
    distance: Math.min(far, Math.max(near, o.distance)),
    yaw,
    pitch: Math.min(PITCH_MAX, Math.max(0, o.pitch)),
  };
}

/** Moves the target by a step across the screen: right and up as the eye sees them, scaled by the distance. */
export function pan(o: Orbit, right: number, ahead: number): Orbit {
  const step = o.distance * 0.1;
  const sy = Math.sin(o.yaw);
  const cy = Math.cos(o.yaw);
  // Ahead is the way the eye faces on the ground: north (−Z) at yaw 0; right is east (+X) at yaw 0.
  return { ...o, x: o.x + (right * cy + ahead * sy) * step, z: o.z + (right * sy - ahead * cy) * step };
}

/** The ground's metres under one screen pixel at the target, for choosing a level. */
export function metresPerPixel(o: Orbit, viewportHeight: number): number {
  return (2 * o.distance * Math.tan(FOV_Y / 2)) / Math.max(1, viewportHeight);
}

/** The finest level worth drawing: the coarsest whose image pixels are no larger than 1.5 screen pixels. */
export function levelFor(levels: [number, number][], width: number, perPixel: number): number {
  let chosen = 0;
  for (let i = levels.length - 1; i >= 0; --i) {
    const grid = levels[i];
    if (grid === undefined) continue;
    const imagePixel = width / (grid[0] * 256);
    if (imagePixel <= perPixel * 1.5) {
      return i;
    }
    chosen = i;
  }
  return chosen;
}

/** A compass word for the way the eye faces, for the view's status line. */
export function facing(yaw: number): string {
  const words = ["north", "north-east", "east", "south-east", "south", "south-west", "west", "north-west"];
  const i = Math.round((((yaw % (2 * Math.PI)) + 2 * Math.PI) % (2 * Math.PI)) / (Math.PI / 4)) % 8;
  return words[i] ?? "north";
}
