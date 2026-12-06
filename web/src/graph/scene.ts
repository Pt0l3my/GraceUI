// SPDX-License-Identifier: MIT
// scene.ts: a graph's full look in the browser (proposal 0020 §2.5; the owner's words through Engine's K34), on
// WebGL2, with our own shaders and no library. Drawn only when asked (a change of view, data or state), never in a
// loop: every light is still (invariant 14). In order:
//   1. the backdrop: the graph's ground, a soft field of light behind the cluster, darker to the edges;
//   2. the floor beneath the time axis: faint rings and the axis's tick lines, fading out, under the cluster's soft
//      shadows;
//   3. the nodes: lit spheres drawn as impostors (one quad each, the surface and its depth found in the fragment
//      shader), a warm key and a cool fill light, a rim in the kind's tone, the kind's icon set in the face;
//   4. the links: tubes, ribbons facing the eye shaded across their width as cylinders, with a core of light; a thread
//      thicker and gold; each fading towards the node it leaves;
//   5. the halos round the nodes, additive, at the glow level, hidden behind nearer bodies;
//   6. still motes of light at several depths.
// Fog takes colour and contrast from what is far. Labels and the axis's words are the overlay's (graph-view.tsx), on
// plates, so that they read at 4.5:1 whatever glows behind them (invariant 13).
import { parseColour } from "../map/relief.ts";
import { ICONS, ICON_SIZE, ICON_STROKE } from "../icons.ts";
import type { GraphMatrices } from "./orbit.ts";

export type Rgba = [number, number, number, number];

export interface GraphColours {
  ground: Rgba;
  field: Rgba;
  floor: Rgba;
  key: Rgba;
  fill: Rgba;
  link: Rgba;
  glow: Rgba;
  mote: Rgba;
  plate: string;
  label: string;
  tones: Rgba[];
  toneCss: string[];
  focus: string;
}

export const TONES = 6;

export function graphColours(read: (name: string) => string): GraphColours {
  const v = (name: string): string => read(name).trim();
  const c = (name: string): Rgba => parseColour(v(name));
  const tones: Rgba[] = [];
  const toneCss: string[] = [];
  for (let i = 1; i <= TONES; ++i) {
    tones.push(c(`--graph-tone-${i}`));
    toneCss.push(v(`--graph-tone-${i}`));
  }
  return { ground: c("--graph-ground"), field: c("--graph-field"), floor: c("--graph-floor"), key: c("--graph-key"),
    fill: c("--graph-fill"), link: c("--graph-link"), glow: c("--graph-glow"), mote: c("--graph-mote"),
    plate: v("--graph-plate"), label: v("--graph-label"), tones, toneCss, focus: v("--gold-hi") };
}

/** A node as the scene draws it: where, how large, its kind's tone and icon, and its state. */
export interface SceneNode {
  x: number;
  y: number;
  z: number;
  size: number;  // the layout's (1 to 1.6)
  tone: number;  // its kind's index among the tones
  icon: string;
}

export interface SceneLink {
  a: number;  // the node it leaves
  b: number;  // the node it reaches
  thread: boolean;
}

export interface SceneState {
  shown: boolean[];  // per node: left out by the legend or the time range when false
  faint?: boolean[]; // per node: outside the chain the player framed (1.30, proposal 0021 §2.5), it falls back
  focus: number;     // −1 for none
  hover: number;
  glow: number;      // 0, 0.5 or 1 (the space's glow level, D314)
}

export const NODE_RADIUS = 0.3;  // world units, at size 1

const FOG = `
uniform vec3 u_fog;
uniform vec2 u_fog_range;
float fog_of(float depth) {
  return clamp((depth - u_fog_range.x) / max(u_fog_range.y - u_fog_range.x, 1e-3), 0.0, 1.0) * 0.82;
}`;

const BACKDROP_VS = `#version 300 es
in vec2 a_pos;
out vec2 v_uv;
void main() { v_uv = a_pos * 0.5 + 0.5; gl_Position = vec4(a_pos, 0.0, 1.0); }`;

const BACKDROP_FS = `#version 300 es
precision highp float;
in vec2 v_uv;
uniform vec3 u_ground;
uniform vec3 u_field;
uniform float u_aspect;
out vec4 colour;
void main() {
  vec2 p = (v_uv - vec2(0.5, 0.56)) * vec2(u_aspect, 1.0);
  float d = length(p);
  vec3 c = mix(u_field, u_ground, smoothstep(0.0, 0.95, d));
  c *= 1.0 - 0.38 * smoothstep(0.45, 1.25, length((v_uv - 0.5) * vec2(u_aspect, 1.0)));
  float n = fract(sin(dot(gl_FragCoord.xy, vec2(12.9898, 78.233))) * 43758.5453);
  colour = vec4(c + (n - 0.5) / 255.0, 1.0);
}`;

const FLOOR_VS = `#version 300 es
in vec2 a_pos;
uniform mat4 u_vp;
uniform mat4 u_view;
uniform vec4 u_box;   // half extents x, z, the floor's y, unused
out vec2 v_xz;
out float v_depth;
void main() {
  vec3 w = vec3(a_pos.x * u_box.x, u_box.z, a_pos.y * u_box.y);
  v_xz = w.xz;
  v_depth = -(u_view * vec4(w, 1.0)).z;
  gl_Position = u_vp * vec4(w, 1.0);
}`;

const FLOOR_FS = `#version 300 es
precision highp float;
in vec2 v_xz;
in float v_depth;
uniform vec4 u_box;
uniform vec4 u_line;
uniform float u_ticks[24];
uniform int u_tick_count;
${FOG}
out vec4 colour;
float line_at(float d, float w) { return 1.0 - smoothstep(0.0, w, abs(d)); }
void main() {
  vec2 q = v_xz / u_box.xy;
  float r = length(q);
  float edge = 1.0 - smoothstep(0.55, 1.0, r);
  float ring = fract(r * 7.0);
  float rings = line_at(min(ring, 1.0 - ring), fwidth(r * 7.0) * 1.2) * 0.8;
  float axis = line_at(v_xz.y, fwidth(v_xz.y) * 1.5);
  float ticks = 0.0;
  for (int i = 0; i < 24; ++i) {
    if (i >= u_tick_count) break;
    float near_axis = 1.0 - smoothstep(0.6, 1.6, abs(v_xz.y));
    ticks = max(ticks, line_at(v_xz.x - u_ticks[i], fwidth(v_xz.x) * 1.5) * near_axis);
  }
  float a = max(max(rings, axis), ticks) * u_line.a * edge * (1.0 - fog_of(v_depth));
  colour = vec4(u_line.rgb * a, a);
}`;

const SHADOW_VS = `#version 300 es
in vec2 a_corner;
in vec4 i_node;     // x, y, z, radius
in float i_shown;
uniform mat4 u_vp;
uniform float u_floor;
out vec2 v_p;
out float v_alpha;
void main() {
  float s = i_node.w * 3.0;
  vec3 w = vec3(i_node.x + a_corner.x * s, u_floor + 0.002, i_node.z + a_corner.y * s);
  v_p = a_corner;
  float height = max(i_node.y - u_floor, 0.0);
  v_alpha = i_shown * 0.34 / (1.0 + height * 0.18);
  gl_Position = u_vp * vec4(w, 1.0);
}`;

const SHADOW_FS = `#version 300 es
precision highp float;
in vec2 v_p;
in float v_alpha;
out vec4 colour;
void main() {
  float d = dot(v_p, v_p);
  float a = v_alpha * exp(-d * 3.2) * (1.0 - smoothstep(0.8, 1.0, d));
  colour = vec4(0.0, 0.0, 0.0, a);
}`;

const NODE_VS = `#version 300 es
in vec2 a_corner;
in vec4 i_node;     // x, y, z, radius
in vec3 i_tone;
in vec4 i_icon;     // its icon's cell in the atlas: u0, v0, u1, v1
in vec2 i_state;    // emphasis (0 plain, 1 hover, 2 focus), dim (0 or 1)
uniform mat4 u_view;
uniform mat4 u_proj;
out vec3 v_view;
out vec3 v_centre;
out float v_radius;
out vec3 v_tone;
out vec4 v_icon;
out vec2 v_state;
void main() {
  vec4 c = u_view * vec4(i_node.xyz, 1.0);
  float s = i_node.w * 1.35;
  vec3 corner = c.xyz + vec3(a_corner * s, 0.0);
  v_view = corner;
  v_centre = c.xyz;
  v_radius = i_node.w;
  v_tone = i_tone;
  v_icon = i_icon;
  v_state = i_state;
  gl_Position = u_proj * vec4(corner, 1.0);
}`;

const NODE_FS = `#version 300 es
precision highp float;
in vec3 v_view;
in vec3 v_centre;
in float v_radius;
in vec3 v_tone;
in vec4 v_icon;
in vec2 v_state;
uniform mat4 u_proj;
uniform vec3 u_key;
uniform vec3 u_fill;
uniform vec3 u_engrave;
uniform sampler2D u_icons;
${FOG}
out vec4 colour;
void main() {
  vec3 d = normalize(v_view);
  float b = dot(d, v_centre);
  float c = dot(v_centre, v_centre) - v_radius * v_radius;
  float disc = b * b - c;
  if (disc < 0.0) discard;
  vec3 hit = d * (b - sqrt(disc));
  vec3 n = normalize(hit - v_centre);
  vec3 v = -d;
  vec3 l1 = normalize(vec3(-0.55, 0.75, 0.55));
  vec3 l2 = normalize(vec3(0.75, -0.25, 0.45));
  float dif1 = max(dot(n, l1), 0.0);
  float dif2 = max(dot(n, l2), 0.0);
  float spec = pow(max(dot(n, normalize(l1 + v)), 0.0), 42.0);
  float facing = max(dot(n, v), 0.0);
  float rim = pow(1.0 - facing, 2.6);
  float emphasis = v_state.x;
  vec3 albedo = v_tone * 0.58;
  vec3 col = albedo * (0.22 + 0.9 * dif1 * u_key + 0.45 * dif2 * u_fill)
           + u_key * spec * 0.7
           + v_tone * rim * (0.9 + 0.5 * emphasis);
  // The kind's icon, set into the face that looks at the eye, light as if cut into a lit stone.
  vec3 frame_x = normalize(cross(vec3(0.0, 1.0, 0.0), v));
  vec3 frame_y = cross(v, frame_x);
  vec2 face = vec2(dot(n, frame_x), dot(n, frame_y)) / 0.78;
  if (abs(face.x) < 1.0 && abs(face.y) < 1.0) {
    vec2 uv = mix(v_icon.xy, v_icon.zw, vec2(face.x * 0.5 + 0.5, 0.5 - face.y * 0.5));
    float ink = texture(u_icons, uv).a * smoothstep(0.35, 0.7, facing);
    col = mix(col, u_engrave, ink * 0.82);
  }
  col *= mix(1.0, 0.5, v_state.y);
  float depth = -hit.z;
  col = mix(col, u_fog, fog_of(depth));
  colour = vec4(col, 1.0);
  vec4 clip = u_proj * vec4(hit, 1.0);
  gl_FragDepth = clip.z / clip.w * 0.5 + 0.5;
}`;

const HALO_VS = `#version 300 es
in vec2 a_corner;
in vec4 i_node;
in vec3 i_tone;
in vec2 i_state;
uniform mat4 u_view;
uniform mat4 u_proj;
out vec2 v_p;
out vec3 v_tone;
out vec2 v_state;
out float v_depth;
void main() {
  vec4 c = u_view * vec4(i_node.xyz, 1.0);
  float s = i_node.w * (3.0 + 0.8 * i_state.x);
  vec3 corner = c.xyz + vec3(a_corner * s, 0.0);
  v_p = a_corner;
  v_tone = i_tone;
  v_state = i_state;
  v_depth = -c.z;
  gl_Position = u_proj * vec4(corner, 1.0);
}`;

const HALO_FS = `#version 300 es
precision highp float;
in vec2 v_p;
in vec3 v_tone;
in vec2 v_state;
in float v_depth;
uniform vec4 u_glow;
uniform float u_level;
${FOG}
out vec4 colour;
void main() {
  float d = dot(v_p, v_p);
  float a = exp(-d * 3.6) * (1.0 - smoothstep(0.85, 1.0, d));
  float strength = u_glow.a * u_level * (1.0 + 0.9 * v_state.x) * mix(1.0, 0.3, v_state.y) * (1.0 - fog_of(v_depth));
  vec3 c = mix(u_glow.rgb, v_tone, 0.45) * a * strength;
  colour = vec4(c, 0.0);
}`;

const LINK_VS = `#version 300 es
in vec2 a_corner;      // u along (0 or 1), v across (−1 or 1)
in vec3 i_a;
in vec3 i_b;
in vec4 i_look;        // width, core, alpha, thread (0 or 1)
uniform mat4 u_view;
uniform mat4 u_proj;
out float v_u;
out float v_v;
out vec4 v_look;
out float v_depth;
void main() {
  vec3 a = (u_view * vec4(i_a, 1.0)).xyz;
  vec3 b = (u_view * vec4(i_b, 1.0)).xyz;
  vec3 p = mix(a, b, a_corner.x);
  vec3 along = normalize(b - a + vec3(1e-5));
  vec3 side = normalize(cross(along, -p) + vec3(1e-6));
  vec3 q = p + side * a_corner.y * i_look.x;
  v_u = a_corner.x;
  v_v = a_corner.y;
  v_look = i_look;
  v_depth = -q.z;
  gl_Position = u_proj * vec4(q, 1.0);
}`;

const LINK_FS = `#version 300 es
precision highp float;
in float v_u;
in float v_v;
in vec4 v_look;
in float v_depth;
uniform vec3 u_link;
uniform vec3 u_thread;
uniform vec3 u_key;
uniform vec4 u_glow;
uniform float u_level;
${FOG}
out vec4 colour;
void main() {
  float cyl = sqrt(max(1.0 - v_v * v_v, 0.0));
  vec3 base = mix(u_link, u_thread, v_look.w);
  vec3 c = base * (0.22 + 0.78 * cyl) + u_key * pow(max(cyl - 0.25 * v_v, 0.0), 14.0) * 0.35;
  float core = exp(-(v_v * v_v) / 0.05) * v_look.y;
  c += u_glow.rgb * core * (0.4 + 0.6 * u_level);
  c = mix(c, u_fog, fog_of(v_depth));
  float a = (1.0 - smoothstep(0.7, 1.0, abs(v_v))) * mix(0.3, 1.0, smoothstep(0.0, 0.85, v_u)) * v_look.z;
  colour = vec4(c * a, a);
}`;

const MOTE_VS = `#version 300 es
in vec4 a_mote;   // x, y, z, size
uniform mat4 u_view;
uniform mat4 u_proj;
uniform float u_scale;
out float v_depth;
void main() {
  vec4 c = u_view * vec4(a_mote.xyz, 1.0);
  v_depth = -c.z;
  gl_Position = u_proj * c;
  gl_PointSize = clamp(a_mote.w * u_scale / max(-c.z, 0.1), 1.0, 9.0);
}`;

const MOTE_FS = `#version 300 es
precision highp float;
in float v_depth;
uniform vec4 u_mote;
${FOG}
out vec4 colour;
void main() {
  vec2 p = gl_PointCoord * 2.0 - 1.0;
  float a = exp(-dot(p, p) * 3.0) * u_mote.a * (1.0 - fog_of(v_depth));
  colour = vec4(u_mote.rgb * a, 0.0);
}`;

function compile(gl: WebGL2RenderingContext, vs: string, fs: string): WebGLProgram {
  const program = gl.createProgram()!;
  for (const [type, source] of [[gl.VERTEX_SHADER, vs], [gl.FRAGMENT_SHADER, fs]] as const) {
    const shader = gl.createShader(type)!;
    gl.shaderSource(shader, source);
    gl.compileShader(shader);
    if (!gl.getShaderParameter(shader, gl.COMPILE_STATUS)) {
      throw new Error(`graph shader: ${gl.getShaderInfoLog(shader) ?? "did not compile"}`);
    }
    gl.attachShader(program, shader);
  }
  gl.linkProgram(program);
  if (!gl.getProgramParameter(program, gl.LINK_STATUS)) {
    throw new Error(`graph program: ${gl.getProgramInfoLog(program) ?? "did not link"}`);
  }
  return program;
}

const ATLAS_CELL = 64;

/** GraceUI's line icons, drawn once into a texture's cells (D277), white on clear: the face's engraving. */
function iconAtlas(): { canvas: HTMLCanvasElement; cells: Map<string, [number, number, number, number]> } {
  const names = Object.keys(ICONS);
  const columns = 8;
  const rows = Math.ceil(names.length / columns);
  const canvas = document.createElement("canvas");
  canvas.width = columns * ATLAS_CELL;
  canvas.height = rows * ATLAS_CELL;
  const ctx = canvas.getContext("2d")!;
  const cells = new Map<string, [number, number, number, number]>();
  const scale = (ATLAS_CELL - 8) / ICON_SIZE;
  ctx.strokeStyle = "#ffffff";
  ctx.lineCap = "round";
  ctx.lineJoin = "round";
  ctx.lineWidth = ICON_STROKE * scale * 1.15;
  names.forEach((name, i) => {
    const ox = (i % columns) * ATLAS_CELL + 4;
    const oy = Math.floor(i / columns) * ATLAS_CELL + 4;
    const icon = ICONS[name]!;
    ctx.beginPath();
    for (const [x0, y0, x1, y1] of icon.segments) {
      ctx.moveTo(ox + x0! * scale, oy + y0! * scale);
      ctx.lineTo(ox + x1! * scale, oy + y1! * scale);
    }
    for (const [cx, cy, r] of icon.rings) {
      ctx.moveTo(ox + (cx! + r!) * scale, oy + cy! * scale);
      ctx.arc(ox + cx! * scale, oy + cy! * scale, r! * scale, 0, Math.PI * 2);
    }
    ctx.stroke();
    const u0 = (ox - 4) / canvas.width;
    const v0 = (oy - 4) / canvas.height;
    cells.set(name, [u0, v0, u0 + ATLAS_CELL / canvas.width, v0 + ATLAS_CELL / canvas.height]);
  });
  return { canvas, cells };
}

/** A small hash, for the motes' still places: the same every time (nothing random, invariant 14). */
function hash(i: number, salt: number): number {
  let h = (i * 374761393 + salt * 668265263) | 0;
  h = Math.imul(h ^ (h >>> 13), 1274126177);
  h ^= h >>> 16;
  return (h >>> 0) / 4294967296;
}

export interface Ticks {
  xs: number[];  // where the axis's ticks fall
}

/**
 * A link's strength (D366): the links of the node led to (focused, else hovered) full, the thread of time full while
 * none is, and every other link faint, so that a dense web of people's links stays a quiet ground until asked for.
 * The game's menu draws by the same rule.
 */
export function linkAlpha(l: { a: number; b: number; thread: boolean }, lead: number): number {
  if (lead >= 0 && (l.a === lead || l.b === lead)) return 1;
  return l.thread && lead < 0 ? 1 : 0.35;
}

export class GraphScene {
  private readonly gl: WebGL2RenderingContext;
  private readonly backdrop: WebGLProgram;
  private readonly floor: WebGLProgram;
  private readonly shadow: WebGLProgram;
  private readonly node: WebGLProgram;
  private readonly halo: WebGLProgram;
  private readonly link: WebGLProgram;
  private readonly mote: WebGLProgram;
  private readonly quad: WebGLBuffer;
  private readonly strip: WebGLBuffer;
  private readonly tri: WebGLBuffer;
  private readonly nodeBuf: WebGLBuffer;
  private readonly linkBuf: WebGLBuffer;
  private readonly moteBuf: WebGLBuffer;
  private readonly icons: WebGLTexture;
  private readonly cells: Map<string, [number, number, number, number]>;
  private nodes: SceneNode[] = [];
  private links: SceneLink[] = [];
  private motes = 0;
  private extent = { length: 0, radius: 0 };

  private colours: GraphColours;

  constructor(canvas: HTMLCanvasElement, colours: GraphColours) {
    this.colours = colours;
    const gl = canvas.getContext("webgl2", { antialias: true, premultipliedAlpha: true, alpha: false });
    if (gl === null) {
      throw new Error("graph: no WebGL2");
    }
    this.gl = gl;
    this.backdrop = compile(gl, BACKDROP_VS, BACKDROP_FS);
    this.floor = compile(gl, FLOOR_VS, FLOOR_FS);
    this.shadow = compile(gl, SHADOW_VS, SHADOW_FS);
    this.node = compile(gl, NODE_VS, NODE_FS);
    this.halo = compile(gl, HALO_VS, HALO_FS);
    this.link = compile(gl, LINK_VS, LINK_FS);
    this.mote = compile(gl, MOTE_VS, MOTE_FS);
    this.quad = gl.createBuffer()!;
    gl.bindBuffer(gl.ARRAY_BUFFER, this.quad);
    gl.bufferData(gl.ARRAY_BUFFER, new Float32Array([-1, -1, 1, -1, -1, 1, 1, 1]), gl.STATIC_DRAW);
    this.strip = gl.createBuffer()!;
    gl.bindBuffer(gl.ARRAY_BUFFER, this.strip);
    gl.bufferData(gl.ARRAY_BUFFER, new Float32Array([0, -1, 1, -1, 0, 1, 1, 1]), gl.STATIC_DRAW);
    this.tri = gl.createBuffer()!;
    gl.bindBuffer(gl.ARRAY_BUFFER, this.tri);
    gl.bufferData(gl.ARRAY_BUFFER, new Float32Array([-1, -1, 3, -1, -1, 3]), gl.STATIC_DRAW);
    this.nodeBuf = gl.createBuffer()!;
    this.linkBuf = gl.createBuffer()!;
    this.moteBuf = gl.createBuffer()!;
    const atlas = iconAtlas();
    this.cells = atlas.cells;
    this.icons = gl.createTexture()!;
    gl.bindTexture(gl.TEXTURE_2D, this.icons);
    gl.pixelStorei(gl.UNPACK_PREMULTIPLY_ALPHA_WEBGL, false);
    gl.texImage2D(gl.TEXTURE_2D, 0, gl.RGBA, gl.RGBA, gl.UNSIGNED_BYTE, atlas.canvas);
    gl.generateMipmap(gl.TEXTURE_2D);
    gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MIN_FILTER, gl.LINEAR_MIPMAP_LINEAR);
    gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MAG_FILTER, gl.LINEAR);
  }

  setColours(colours: GraphColours): void {
    this.colours = colours;
  }

  /** The graph's bodies and links, and its extent; the motes are placed once for it, still. */
  setData(nodes: SceneNode[], links: SceneLink[], extent: { length: number; radius: number }): void {
    this.nodes = nodes;
    this.links = links;
    this.extent = extent;
    const gl = this.gl;
    const count = Math.round(Math.min(360, 90 + extent.length * 2.4));
    const data = new Float32Array(count * 4);
    const hx = extent.length / 2 + extent.radius * 3 + 6;
    const hy = extent.radius * 2.4 + 4;
    const hz = extent.radius * 3.5 + 6;
    for (let i = 0; i < count; ++i) {
      data[i * 4] = (hash(i, 1) * 2 - 1) * hx;
      data[i * 4 + 1] = (hash(i, 2) * 2 - 1) * hy;
      data[i * 4 + 2] = (hash(i, 3) * 2 - 1) * hz;
      data[i * 4 + 3] = 1.2 + hash(i, 4) * 2.4;
    }
    gl.bindBuffer(gl.ARRAY_BUFFER, this.moteBuf);
    gl.bufferData(gl.ARRAY_BUFFER, data, gl.STATIC_DRAW);
    this.motes = count;
  }

  floorY(): number {
    return -(this.extent.radius + 1.6);
  }

  private attribute(program: WebGLProgram, name: string, buffer: WebGLBuffer, size: number, stride: number,
                    offset: number, divisor: number): void {
    const gl = this.gl;
    const at = gl.getAttribLocation(program, name);
    if (at < 0) {
      return;
    }
    gl.bindBuffer(gl.ARRAY_BUFFER, buffer);
    gl.enableVertexAttribArray(at);
    gl.vertexAttribPointer(at, size, gl.FLOAT, false, stride, offset);
    gl.vertexAttribDivisor(at, divisor);
  }

  private reset(): void {
    const gl = this.gl;
    const max = gl.getParameter(gl.MAX_VERTEX_ATTRIBS) as number;
    for (let i = 0; i < max; ++i) {
      gl.disableVertexAttribArray(i);
      gl.vertexAttribDivisor(i, 0);
    }
  }

  private fog(program: WebGLProgram, distance: number): void {
    const gl = this.gl;
    const [r, g, b] = this.colours.ground;
    gl.uniform3f(gl.getUniformLocation(program, "u_fog"), r, g, b);
    const r0 = this.extent.radius + 2;
    gl.uniform2f(gl.getUniformLocation(program, "u_fog_range"), distance - r0,
                 distance + r0 * 3 + this.extent.length / 2);
  }

  draw(m: GraphMatrices, distance: number, width: number, height: number, state: SceneState, ticks: Ticks): void {
    const gl = this.gl;
    const c = this.colours;
    gl.viewport(0, 0, width, height);
    gl.disable(gl.DEPTH_TEST);
    gl.disable(gl.BLEND);
    gl.depthMask(true);
    gl.clearColor(c.ground[0], c.ground[1], c.ground[2], 1);
    gl.clearDepth(1);
    gl.clear(gl.COLOR_BUFFER_BIT | gl.DEPTH_BUFFER_BIT);
    // 1. The backdrop.
    this.reset();
    gl.useProgram(this.backdrop);
    this.attribute(this.backdrop, "a_pos", this.tri, 2, 0, 0, 0);
    gl.uniform3f(gl.getUniformLocation(this.backdrop, "u_ground"), c.ground[0], c.ground[1], c.ground[2]);
    gl.uniform3f(gl.getUniformLocation(this.backdrop, "u_field"), c.field[0], c.field[1], c.field[2]);
    gl.uniform1f(gl.getUniformLocation(this.backdrop, "u_aspect"), width / Math.max(height, 1));
    gl.drawArrays(gl.TRIANGLES, 0, 3);
    // 2. The floor and the cluster's shadows on it.
    gl.enable(gl.BLEND);
    gl.blendFunc(gl.ONE, gl.ONE_MINUS_SRC_ALPHA);
    const floorY = this.floorY();
    const hx = this.extent.length / 2 + this.extent.radius * 2.6 + 4;
    const hz = this.extent.radius * 2.6 + 4;
    this.reset();
    gl.useProgram(this.floor);
    this.attribute(this.floor, "a_pos", this.quad, 2, 0, 0, 0);
    gl.uniformMatrix4fv(gl.getUniformLocation(this.floor, "u_vp"), false, m.vp);
    gl.uniformMatrix4fv(gl.getUniformLocation(this.floor, "u_view"), false, m.view);
    gl.uniform4f(gl.getUniformLocation(this.floor, "u_box"), hx, hz, floorY, 0);
    gl.uniform4f(gl.getUniformLocation(this.floor, "u_line"), c.floor[0], c.floor[1], c.floor[2], c.floor[3]);
    const tickXs = new Float32Array(24);
    ticks.xs.slice(0, 24).forEach((x, i) => { tickXs[i] = x; });
    gl.uniform1fv(gl.getUniformLocation(this.floor, "u_ticks"), tickXs);
    gl.uniform1i(gl.getUniformLocation(this.floor, "u_tick_count"), Math.min(24, ticks.xs.length));
    this.fog(this.floor, distance);
    gl.drawArrays(gl.TRIANGLE_STRIP, 0, 4);
    // Per-node instance data: x, y, z, radius, tone rgb, icon cell, emphasis, dim, shown.
    const n = this.nodes.length;
    const STRIDE = 14;
    const inst = new Float32Array(Math.max(n, 1) * STRIDE);
    const neighbours = new Set<number>();
    if (state.focus >= 0) {
      for (const l of this.links) {
        if (l.a === state.focus) neighbours.add(l.b);
        if (l.b === state.focus) neighbours.add(l.a);
      }
    }
    this.nodes.forEach((node, i) => {
      const o = i * STRIDE;
      const tone = c.tones[node.tone % c.tones.length]!;
      const cell = this.cells.get(node.icon) ?? [0, 0, 0, 0];
      const emphasis = i === state.focus ? 2 : i === state.hover ? 1 : 0;
      const dim = (state.focus >= 0 && i !== state.focus && !neighbours.has(i)) || state.faint?.[i] === true ? 1 : 0;
      inst.set([node.x, node.y, node.z, NODE_RADIUS * node.size, tone[0], tone[1], tone[2], cell[0], cell[1], cell[2],
                cell[3], emphasis, dim, state.shown[i] === false ? 0 : 1], o);
    });
    gl.bindBuffer(gl.ARRAY_BUFFER, this.nodeBuf);
    gl.bufferData(gl.ARRAY_BUFFER, inst, gl.DYNAMIC_DRAW);
    const B = STRIDE * 4;
    this.reset();
    gl.useProgram(this.shadow);
    gl.blendFunc(gl.SRC_ALPHA, gl.ONE_MINUS_SRC_ALPHA);
    this.attribute(this.shadow, "a_corner", this.quad, 2, 0, 0, 0);
    this.attribute(this.shadow, "i_node", this.nodeBuf, 4, B, 0, 1);
    this.attribute(this.shadow, "i_shown", this.nodeBuf, 1, B, 13 * 4, 1);
    gl.uniformMatrix4fv(gl.getUniformLocation(this.shadow, "u_vp"), false, m.vp);
    gl.uniform1f(gl.getUniformLocation(this.shadow, "u_floor"), floorY);
    gl.drawArraysInstanced(gl.TRIANGLE_STRIP, 0, 4, n);
    // 3. The nodes, shown ones only: a hidden node is not drawn at all.
    const shownInst = new Float32Array(Math.max(n, 1) * STRIDE);
    let shownCount = 0;
    for (let i = 0; i < n; ++i) {
      if (state.shown[i] !== false) {
        shownInst.set(inst.subarray(i * STRIDE, (i + 1) * STRIDE), shownCount * STRIDE);
        ++shownCount;
      }
    }
    gl.bindBuffer(gl.ARRAY_BUFFER, this.nodeBuf);
    gl.bufferData(gl.ARRAY_BUFFER, shownInst, gl.DYNAMIC_DRAW);
    gl.enable(gl.DEPTH_TEST);
    gl.depthFunc(gl.LEQUAL);
    gl.disable(gl.BLEND);
    this.reset();
    gl.useProgram(this.node);
    this.attribute(this.node, "a_corner", this.quad, 2, 0, 0, 0);
    this.attribute(this.node, "i_node", this.nodeBuf, 4, B, 0, 1);
    this.attribute(this.node, "i_tone", this.nodeBuf, 3, B, 4 * 4, 1);
    this.attribute(this.node, "i_icon", this.nodeBuf, 4, B, 7 * 4, 1);
    this.attribute(this.node, "i_state", this.nodeBuf, 2, B, 11 * 4, 1);
    gl.uniformMatrix4fv(gl.getUniformLocation(this.node, "u_view"), false, m.view);
    gl.uniformMatrix4fv(gl.getUniformLocation(this.node, "u_proj"), false, m.proj);
    gl.uniform3f(gl.getUniformLocation(this.node, "u_key"), c.key[0], c.key[1], c.key[2]);
    gl.uniform3f(gl.getUniformLocation(this.node, "u_fill"), c.fill[0], c.fill[1], c.fill[2]);
    gl.uniform3f(gl.getUniformLocation(this.node, "u_engrave"), c.key[0] * 0.96, c.key[1] * 0.93, c.key[2] * 0.86);
    gl.activeTexture(gl.TEXTURE0);
    gl.bindTexture(gl.TEXTURE_2D, this.icons);
    gl.uniform1i(gl.getUniformLocation(this.node, "u_icons"), 0);
    this.fog(this.node, distance);
    gl.drawArraysInstanced(gl.TRIANGLE_STRIP, 0, 4, shownCount);
    // 4. The links between shown nodes: tubes, behind bodies where a body is nearer.
    const LSTRIDE = 10;
    const linkData = new Float32Array(Math.max(this.links.length, 1) * LSTRIDE);
    let linkCount = 0;
    for (const l of this.links) {
      const a = this.nodes[l.a];
      const b = this.nodes[l.b];
      if (a === undefined || b === undefined || state.shown[l.a] === false || state.shown[l.b] === false) {
        continue;
      }
      // The lead's links full, the thread full while none is led to, the rest faint (D366, linkAlpha).
      const lead = state.focus >= 0 ? state.focus : state.hover;
      const lit = lead >= 0 && (l.a === lead || l.b === lead);
      const back = state.faint?.[l.a] === true || state.faint?.[l.b] === true ? 0.35 : 1;  // outside a framed chain
      linkData.set([a.x, a.y, a.z, b.x, b.y, b.z, l.thread ? 0.085 : 0.042, l.thread ? 0.9 : lit ? 0.75 : 0.25,
                    linkAlpha(l, lead) * back, l.thread ? 1 : 0], linkCount * LSTRIDE);
      ++linkCount;
    }
    gl.bindBuffer(gl.ARRAY_BUFFER, this.linkBuf);
    gl.bufferData(gl.ARRAY_BUFFER, linkData, gl.DYNAMIC_DRAW);
    gl.enable(gl.BLEND);
    gl.blendFunc(gl.ONE, gl.ONE_MINUS_SRC_ALPHA);
    gl.depthMask(false);
    const LB = LSTRIDE * 4;
    this.reset();
    gl.useProgram(this.link);
    this.attribute(this.link, "a_corner", this.strip, 2, 0, 0, 0);
    this.attribute(this.link, "i_a", this.linkBuf, 3, LB, 0, 1);
    this.attribute(this.link, "i_b", this.linkBuf, 3, LB, 3 * 4, 1);
    this.attribute(this.link, "i_look", this.linkBuf, 4, LB, 6 * 4, 1);
    gl.uniformMatrix4fv(gl.getUniformLocation(this.link, "u_view"), false, m.view);
    gl.uniformMatrix4fv(gl.getUniformLocation(this.link, "u_proj"), false, m.proj);
    gl.uniform3f(gl.getUniformLocation(this.link, "u_link"), c.link[0], c.link[1], c.link[2]);
    const thread = c.tones[0]!;
    gl.uniform3f(gl.getUniformLocation(this.link, "u_thread"), thread[0], thread[1], thread[2]);
    gl.uniform3f(gl.getUniformLocation(this.link, "u_key"), c.key[0], c.key[1], c.key[2]);
    gl.uniform4f(gl.getUniformLocation(this.link, "u_glow"), c.glow[0], c.glow[1], c.glow[2], c.glow[3]);
    gl.uniform1f(gl.getUniformLocation(this.link, "u_level"), state.glow);
    this.fog(this.link, distance);
    gl.drawArraysInstanced(gl.TRIANGLE_STRIP, 0, 4, linkCount);
    // 5. The halos, additive, hidden behind nearer bodies.
    if (state.glow > 0) {
      gl.blendFunc(gl.ONE, gl.ONE);
      gl.bindBuffer(gl.ARRAY_BUFFER, this.nodeBuf);
      this.reset();
      gl.useProgram(this.halo);
      this.attribute(this.halo, "a_corner", this.quad, 2, 0, 0, 0);
      this.attribute(this.halo, "i_node", this.nodeBuf, 4, B, 0, 1);
      this.attribute(this.halo, "i_tone", this.nodeBuf, 3, B, 4 * 4, 1);
      this.attribute(this.halo, "i_state", this.nodeBuf, 2, B, 11 * 4, 1);
      gl.uniformMatrix4fv(gl.getUniformLocation(this.halo, "u_view"), false, m.view);
      gl.uniformMatrix4fv(gl.getUniformLocation(this.halo, "u_proj"), false, m.proj);
      gl.uniform4f(gl.getUniformLocation(this.halo, "u_glow"), c.glow[0], c.glow[1], c.glow[2], c.glow[3]);
      gl.uniform1f(gl.getUniformLocation(this.halo, "u_level"), state.glow);
      this.fog(this.halo, distance);
      gl.drawArraysInstanced(gl.TRIANGLE_STRIP, 0, 4, shownCount);
    }
    // 6. The still motes.
    gl.blendFunc(gl.ONE, gl.ONE);
    this.reset();
    gl.useProgram(this.mote);
    this.attribute(this.mote, "a_mote", this.moteBuf, 4, 0, 0, 0);
    gl.uniformMatrix4fv(gl.getUniformLocation(this.mote, "u_view"), false, m.view);
    gl.uniformMatrix4fv(gl.getUniformLocation(this.mote, "u_proj"), false, m.proj);
    gl.uniform1f(gl.getUniformLocation(this.mote, "u_scale"), height * 0.06);
    gl.uniform4f(gl.getUniformLocation(this.mote, "u_mote"), c.mote[0], c.mote[1], c.mote[2],
                 c.mote[3] * (0.35 + 0.65 * state.glow));
    this.fog(this.mote, distance);
    gl.drawArrays(gl.POINTS, 0, this.motes);
    gl.depthMask(true);
    gl.disable(gl.BLEND);
  }

  dispose(): void {
    const gl = this.gl;
    for (const p of [this.backdrop, this.floor, this.shadow, this.node, this.halo, this.link, this.mote]) {
      gl.deleteProgram(p);
    }
    for (const b of [this.quad, this.strip, this.tri, this.nodeBuf, this.linkBuf, this.moteBuf]) {
      gl.deleteBuffer(b);
    }
    gl.deleteTexture(this.icons);
  }
}
