// SPDX-License-Identifier: MIT
// relief.ts: the map's 3D relief in the browser (DESIGN §4.13, G27 (a), D98), on WebGL2. The ground is drawn one patch
// an image tile, its heights from the map's height tiles and its colour from the tile's image; a map shown without its
// image is styled in GraceUI's own map tokens (a ramp by height, contour lines and hillshade). Where a tile's image is
// see-through there is no land, whatever its heights say, and the ground behind shows through what is so in part (D402). It draws
// only when asked (a change of the view or a tile come), never in a loop (invariant 14). Holes, where there is no ground
// or the space showed none, are left out: nothing is drawn that the space did not hand over (D90).
import { EXAGGERATION, levelFor, mayShow, metresPerPixel, viewProjection, type Mat4, type Orbit } from "./camera.ts";
import { FLOATS_PER_VERTEX, HeightField, buildPatch, heightExtent, patchIndices, type Extent } from "./mesh.ts";
import { HEIGHT_SAMPLES, TILE_PX, heightGrid, imageExtent, levelGrid, mapMetres, type MapDescription, type Tile,
  type TileKey } from "./tiles.ts";

const VERTEX = `#version 300 es
in vec3 a_pos;
in vec3 a_normal;
in vec2 a_uv;
in float a_hole;
uniform mat4 u_vp;
out vec3 v_normal;
out vec2 v_uv;
out float v_hole;
out float v_height;
void main() {
  v_normal = a_normal;
  v_uv = a_uv;
  v_hole = a_hole;
  v_height = a_pos.y;
  gl_Position = u_vp * vec4(a_pos, 1.0);
}`;

const FRAGMENT = `#version 300 es
precision highp float;
in vec3 v_normal;
in vec2 v_uv;
in float v_hole;
in float v_height;
uniform sampler2D u_image;
uniform bool u_has_image;
uniform vec3 u_ground;
uniform vec3 u_light;
uniform vec3 u_sea;
uniform vec3 u_low;
uniform vec3 u_high;
uniform vec3 u_peak;
uniform vec4 u_contour;
uniform float u_top;
uniform float u_step;
out vec4 colour;
void main() {
  if (v_hole > 0.01) discard;
  float lit = max(dot(normalize(v_normal), u_light), 0.0);
  vec3 base;
  if (u_has_image) {
    vec4 image = texture(u_image, v_uv);  // its colours by its alpha, so that no colour bleeds in from outside the map
    if (image.a < 0.004) discard;
    base = image.rgb * (0.55 + 0.6 * lit) + u_ground * (1.0 - image.a);
  } else {
    float t = clamp(v_height / max(u_top, 1.0), 0.0, 1.0);
    vec3 ramp = v_height <= 0.05 ? u_sea : (t < 0.5 ? mix(u_low, u_high, t * 2.0) : mix(u_high, u_peak, t * 2.0 - 1.0));
    base = ramp * (0.45 + 0.75 * lit);
    if (v_height > 0.05) {
      float level = v_height / u_step;
      float line = abs(fract(level - 0.5) - 0.5) / max(fwidth(level), 1e-4);
      base = mix(base, u_contour.rgb, u_contour.a * (1.0 - min(line, 1.0)));
    }
  }
  colour = vec4(base, 1.0);
}`;

/** The map tokens' colours, read from the page's CSS (one token file, invariant 13). */
export interface ReliefColours {
  ground: [number, number, number];
  sea: [number, number, number];
  low: [number, number, number];
  high: [number, number, number];
  peak: [number, number, number];
  contour: [number, number, number, number];
}

interface Patch {
  vao: WebGLVertexArrayObject;
  buffer: WebGLBuffer;
  built: string;  // the field's level and revision of tiles when it was built
}

const LIGHT: [number, number, number] = [-0.5, 0.8, -0.35];  // from the north-west, as maps are lit

/** Draws one map's relief on a canvas; the caller hands it tiles as they come and asks it to draw. */
export class Relief {
  readonly gl: WebGL2RenderingContext;
  private readonly map: MapDescription;
  private fields: HeightField[] = [];
  private readonly program: WebGLProgram;
  private readonly indices: WebGLBuffer;
  private readonly indexCount: number;
  private readonly patches = new Map<string, Patch>();
  private readonly textures = new Map<string, WebGLTexture>();
  private readonly nones = new Set<string>();  // image tiles answered "none"
  private readonly locations: Record<string, WebGLUniformLocation | null>;
  private colours: ReliefColours;
  private top = 1;

  constructor(gl: WebGL2RenderingContext, map: MapDescription, colours: ReliefColours) {
    this.gl = gl;
    this.map = map;
    this.colours = colours;
    this.fields = this.newFields();
    this.program = link(gl, VERTEX, FRAGMENT);
    const indices = patchIndices();
    this.indexCount = indices.length;
    this.indices = must(gl.createBuffer(), "an index buffer");
    gl.bindBuffer(gl.ELEMENT_ARRAY_BUFFER, this.indices);
    gl.bufferData(gl.ELEMENT_ARRAY_BUFFER, indices, gl.STATIC_DRAW);
    this.locations = {};
    for (const name of ["u_vp", "u_image", "u_has_image", "u_ground", "u_light", "u_sea", "u_low", "u_high", "u_peak", "u_contour",
      "u_top", "u_step"]) {
      this.locations[name] = gl.getUniformLocation(this.program, name);
    }
  }

  private newFields(): HeightField[] {
    const levels = this.map.heights?.levels ?? 0;
    if (levels === 0) return [new HeightField(this.map, 0)];  // flat
    return Array.from({ length: levels }, (_, k) => new HeightField(this.map, k));
  }

  get metres(): [number, number] {
    return mapMetres(this.map);
  }

  setColours(colours: ReliefColours): void {
    this.colours = colours;
  }

  /** A tile has come (or "none"): heights go into their level's field, an image into a texture. */
  put(key: TileKey, tile: Tile): void {
    if (key.kind === "height") {
      const field = this.fields[key.level];
      if (field === undefined || !field.hasHeights) return;
      if (tile.kind === "height") {
        field.put(key.x, key.y, tile.samples);
        this.top = Math.max(this.top, field.highest() * EXAGGERATION);
      } else {
        field.none(key.x, key.y);
      }
      return;
    }
    if (tile.kind !== "image") {  // "none": nothing is drawn there
      this.nones.add(`${key.level}/${key.x}/${key.y}`);
      return;
    }
    const gl = this.gl;
    const texture = must(gl.createTexture(), "a texture");
    gl.bindTexture(gl.TEXTURE_2D, texture);
    gl.pixelStorei(gl.UNPACK_ALIGNMENT, 4);
    gl.texImage2D(gl.TEXTURE_2D, 0, gl.RGBA8, TILE_PX, TILE_PX, 0, gl.RGBA, gl.UNSIGNED_BYTE,
                  byAlpha(tile.pixels));
    gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MIN_FILTER, gl.LINEAR);
    gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MAG_FILTER, gl.LINEAR);
    gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_S, gl.CLAMP_TO_EDGE);
    gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_T, gl.CLAMP_TO_EDGE);
    this.textures.set(`${key.level}/${key.x}/${key.y}`, texture);
  }

  /** The height under a point of the map, for the camera's target: the finest level that has it; 0 where none has. */
  groundAt(x: number, z: number): number {
    const [w, d] = this.metres;
    for (const field of this.fields) {
      const h = field.at(x / w, z / d);
      if (!Number.isNaN(h)) return h * EXAGGERATION;
    }
    return 0;
  }

  /** The height under a point of the map in metres, as the space gave it, the finest level that has it first; NaN where
   * none has it (not shown: a layer's point there sits at the datum, flat, EldenNet's answer (f)). */
  heightAt(x: number, z: number): number {
    const [w, d] = this.metres;
    for (const field of this.fields) {
      const h = field.at(x / w, z / d);
      if (!Number.isNaN(h)) return h;
    }
    return Number.NaN;
  }

  /** Metres between level 0's height samples, the step a layer's line is draped over the land at. */
  get sampleStep(): number {
    const [w] = this.metres;
    return w / ((this.map.heights?.tiles[0] ?? 1) * (HEIGHT_SAMPLES - 1));
  }

  /** The camera's view and projection for a canvas of this aspect, as the relief draws with it. */
  matrix(o: Orbit, width: number, height: number): Mat4 {
    return this.viewOf(o, width / Math.max(1, height));
  }

  /** The height level the zoom calls for: samples about three screen pixels apart. */
  heightLevel(o: Orbit, viewportHeight: number): number {
    const levels = this.map.heights?.levels ?? 0;
    if (levels === 0) return 0;
    const [w] = this.metres;
    const spacing0 = w / ((this.map.heights?.tiles[0] ?? 1) * (HEIGHT_SAMPLES - 1));
    const k = Math.round(Math.log2((metresPerPixel(o, viewportHeight) * 3) / spacing0));
    return Math.min(levels - 1, Math.max(0, k));
  }

  /** What the view needs at this orbit: the image level, its tiles that may show and the heights under them, nearest
   * the target first. */
  visible(o: Orbit, width: number, height: number): { level: number; keys: { key: TileKey; priority: number }[] } {
    const [w] = this.metres;
    const level = levelFor(this.map.levels.map((l) => [l.tiles[0] ?? 1, l.tiles[1] ?? 1] as [number, number]), w,
                           metresPerPixel(o, height));
    const aspect = width / Math.max(1, height);
    const keys = this.tilesAt(level, o, aspect);
    const k = this.heightLevel(o, height);
    const field = this.fields[k];
    if (field !== undefined && field.hasHeights) {
      keys.push(...this.heightTilesAt(field, o, aspect));
    }
    return { level, keys };
  }

  private viewOf(o: Orbit, aspect: number): Mat4 {
    const [w, d] = this.metres;
    return viewProjection(o, this.groundAt(o.x, o.z), aspect, Math.max(w, d));
  }

  private shows(m: Mat4, e: Extent): boolean {
    const [w, d] = this.metres;
    return mayShow(m, [e.u0 * w, -1, e.v0 * d], [e.u1 * w, this.top + 1, e.v1 * d]);
  }

  private tilesAt(level: number, o: Orbit, aspect: number): { key: TileKey; priority: number }[] {
    const grid = levelGrid(this.map, level);
    if (grid === undefined) return [];
    const [w, d] = this.metres;
    const m = this.viewOf(o, aspect);
    const out: { key: TileKey; priority: number }[] = [];
    for (let y = 0; y < grid[1]; ++y) {
      for (let x = 0; x < grid[0]; ++x) {
        const e = imageExtent(this.map, level, x, y);
        if (e === null || !this.shows(m, e)) continue;
        const priority = Math.hypot(((e.u0 + e.u1) / 2) * w - o.x, ((e.v0 + e.v1) / 2) * d - o.z);
        out.push({ key: { kind: "image", level, x, y }, priority });
      }
    }
    return out.sort((a, b) => a.priority - b.priority);
  }

  private heightTilesAt(field: HeightField, o: Orbit, aspect: number): { key: TileKey; priority: number }[] {
    const grid = heightGrid(this.map, field.level);
    if (grid === undefined) return [];
    const [w, d] = this.metres;
    const m = this.viewOf(o, aspect);
    const out: { key: TileKey; priority: number }[] = [];
    for (let y = 0; y < grid[1]; ++y) {
      for (let x = 0; x < grid[0]; ++x) {
        const e = heightExtent(field, x, y);
        if (e === null || !this.shows(m, e)) continue;
        out.push({ key: { kind: "height", level: field.level, x, y },
          priority: Math.hypot(((e.u0 + e.u1) / 2) * w - o.x, ((e.v0 + e.v1) / 2) * d - o.z) - 1e7 });
      }
    }
    return out;
  }

  /** The finest field from `from` down to the coarsest whose tiles under a part have all come; null if none has. */
  private fieldFor(e: Extent, from: number): HeightField | null {
    for (let k = from; k < this.fields.length; ++k) {
      const field = this.fields[k];
      if (field !== undefined && field.ready(e)) return field;
    }
    return null;
  }

  private begin(o: Orbit, width: number, height: number, image: boolean): Mat4 {
    const gl = this.gl;
    gl.viewport(0, 0, width, height);
    const [r, g, b] = this.colours.ground;
    gl.clearColor(r, g, b, 1);
    gl.clear(gl.COLOR_BUFFER_BIT | gl.DEPTH_BUFFER_BIT);
    gl.enable(gl.DEPTH_TEST);
    gl.depthFunc(gl.LEQUAL);
    gl.useProgram(this.program);
    const m = this.viewOf(o, width / Math.max(1, height));
    const loc = this.locations;
    gl.uniformMatrix4fv(loc["u_vp"] ?? null, false, m);
    gl.uniform3fv(loc["u_ground"] ?? null, this.colours.ground);
    gl.uniform3fv(loc["u_light"] ?? null, normalise3(LIGHT));
    gl.uniform3fv(loc["u_sea"] ?? null, this.colours.sea);
    gl.uniform3fv(loc["u_low"] ?? null, this.colours.low);
    gl.uniform3fv(loc["u_high"] ?? null, this.colours.high);
    gl.uniform3fv(loc["u_peak"] ?? null, this.colours.peak);
    gl.uniform4fv(loc["u_contour"] ?? null, this.colours.contour);
    gl.uniform1f(loc["u_top"] ?? null, this.top);
    gl.uniform1f(loc["u_step"] ?? null, 50 * EXAGGERATION);
    gl.uniform1i(loc["u_image"] ?? null, 0);
    gl.uniform1i(loc["u_has_image"] ?? null, image ? 1 : 0);
    return m;
  }

  /** Whether everything the view needs of a level has come, its tiles and the heights under them. */
  private whole(level: number, o: Orbit, aspect: number, heightLevel: number): boolean {
    return this.tilesAt(level, o, aspect).every(({ key }) => {
      const text = `${level}/${key.x}/${key.y}`;
      const e = imageExtent(this.map, level, key.x, key.y);
      return this.nones.has(text) || (this.textures.has(text) && e !== null && this.fieldFor(e, heightLevel) !== null);
    });
  }

  /** Draws the view: the coarsest image level beneath as it has come, the chosen level over it; that alone once it is
   * whole, for the coarse image's edge is wider than the fine one's and would show round it (D402). */
  draw(o: Orbit, width: number, height: number): void {
    this.begin(o, width, height, true);
    const gl = this.gl;
    const { level } = this.visible(o, width, height);
    const k = this.heightLevel(o, height);
    const coarsest = this.map.levels.length - 1;
    if (level === coarsest || !this.whole(level, o, width / Math.max(1, height), k)) {
      // The coarsest level first, pushed back, so the finer one wins where both have come.
      gl.enable(gl.POLYGON_OFFSET_FILL);
      gl.polygonOffset(4, 16);
      this.drawLevel(coarsest, o, width / Math.max(1, height), k);
      gl.disable(gl.POLYGON_OFFSET_FILL);
    }
    if (level !== coarsest) {
      this.drawLevel(level, o, width / Math.max(1, height), k);
    }
    gl.bindVertexArray(null);
  }

  private drawLevel(level: number, o: Orbit, aspect: number, heightLevel: number): void {
    const gl = this.gl;
    for (const { key } of this.tilesAt(level, o, aspect)) {
      const text = `${level}/${key.x}/${key.y}`;
      const texture = this.textures.get(text);
      const e = imageExtent(this.map, level, key.x, key.y);
      if (texture === undefined || e === null) continue;  // not come, or "none": nothing is drawn there
      const field = this.fieldFor(e, heightLevel);
      if (field === null) continue;
      const patch = this.patch(`i${text}`, field, e);
      gl.activeTexture(gl.TEXTURE0);
      gl.bindTexture(gl.TEXTURE_2D, texture);
      gl.bindVertexArray(patch.vao);
      gl.drawElements(gl.TRIANGLES, this.indexCount, gl.UNSIGNED_SHORT, 0);
    }
  }

  /** Draws the relief styled in the map tokens alone, where heights have come, for a map shown without its image. */
  drawStyled(o: Orbit, width: number, height: number): void {
    const m = this.begin(o, width, height, false);
    const gl = this.gl;
    const k = this.heightLevel(o, height);
    const field = this.fields[k];
    const grid = heightGrid(this.map, k);
    if (field === undefined || grid === undefined) {
      return;
    }
    for (let y = 0; y < grid[1]; ++y) {
      for (let x = 0; x < grid[0]; ++x) {
        const e = heightExtent(field, x, y);
        if (e === null || !this.shows(m, e)) continue;
        const source = this.fieldFor(e, k);
        if (source === null) continue;
        const patch = this.patch(`h${k}/${x}/${y}`, source, e);
        gl.bindVertexArray(patch.vao);
        gl.drawElements(gl.TRIANGLES, this.indexCount, gl.UNSIGNED_SHORT, 0);
      }
    }
    gl.bindVertexArray(null);
  }

  private patch(text: string, field: HeightField, e: Extent): Patch {
    const gl = this.gl;
    const built = `${field.level}:${field.revisionOfTiles}`;
    const had = this.patches.get(text);
    if (had !== undefined && had.built === built) {
      return had;
    }
    const vertices = buildPatch(field, e);
    const vao = had?.vao ?? must(gl.createVertexArray(), "a vertex array");
    const buffer = had?.buffer ?? must(gl.createBuffer(), "a vertex buffer");
    gl.bindVertexArray(vao);
    gl.bindBuffer(gl.ARRAY_BUFFER, buffer);
    gl.bufferData(gl.ARRAY_BUFFER, vertices, gl.STATIC_DRAW);
    const stride = FLOATS_PER_VERTEX * 4;
    const attribute = (name: string, size: number, offset: number): void => {
      const at = gl.getAttribLocation(this.program, name);
      if (at < 0) return;
      gl.enableVertexAttribArray(at);
      gl.vertexAttribPointer(at, size, gl.FLOAT, false, stride, offset * 4);
    };
    attribute("a_pos", 3, 0);
    attribute("a_normal", 3, 3);
    attribute("a_uv", 2, 6);
    attribute("a_hole", 1, 8);
    gl.bindBuffer(gl.ELEMENT_ARRAY_BUFFER, this.indices);
    gl.bindVertexArray(null);
    const patch = { vao, buffer, built };
    this.patches.set(text, patch);
    return patch;
  }

  /** Forgets every tile, for a new revision: what the old one showed may no longer be shown (D90). */
  reset(): void {
    const gl = this.gl;
    for (const p of this.patches.values()) {
      gl.deleteVertexArray(p.vao);
      gl.deleteBuffer(p.buffer);
    }
    for (const t of this.textures.values()) {
      gl.deleteTexture(t);
    }
    this.patches.clear();
    this.textures.clear();
    this.nones.clear();
    this.fields = this.newFields();
    this.top = 1;
  }

  /** Lets every GPU object go: the view is closing. */
  dispose(): void {
    this.reset();
    this.gl.deleteBuffer(this.indices);
    this.gl.deleteProgram(this.program);
  }
}

/** An image's colours multiplied by its alpha, as a texture sampled between its texels needs them: a see-through texel
 * then weighs nothing, whatever colour it holds. The same bytes where every one is opaque. */
export function byAlpha(pixels: Uint8Array): Uint8Array {
  let out = pixels;
  for (let k = 3; k < pixels.length; k += 4) {
    const a = pixels[k] ?? 0;
    if (a === 255) continue;
    if (out === pixels) out = pixels.slice();
    for (let c = k - 3; c < k; ++c) {
      out[c] = Math.round(((pixels[c] ?? 0) * a) / 255);
    }
  }
  return out;
}

function normalise3(v: [number, number, number]): [number, number, number] {
  const l = Math.hypot(v[0], v[1], v[2]);
  return [v[0] / l, v[1] / l, v[2] / l];
}

function must<T>(value: T | null, what: string): T {
  if (value === null) {
    throw new Error(`The map could not make ${what}.`);
  }
  return value;
}

function link(gl: WebGL2RenderingContext, vertex: string, fragment: string): WebGLProgram {
  const compile = (type: number, source: string): WebGLShader => {
    const shader = must(gl.createShader(type), "a shader");
    gl.shaderSource(shader, source);
    gl.compileShader(shader);
    if (!gl.getShaderParameter(shader, gl.COMPILE_STATUS)) {
      throw new Error(`The map's shader did not compile: ${gl.getShaderInfoLog(shader) ?? ""}`);
    }
    return shader;
  };
  const program = must(gl.createProgram(), "a program");
  gl.attachShader(program, compile(gl.VERTEX_SHADER, vertex));
  gl.attachShader(program, compile(gl.FRAGMENT_SHADER, fragment));
  gl.linkProgram(program);
  if (!gl.getProgramParameter(program, gl.LINK_STATUS)) {
    throw new Error(`The map's shaders did not link: ${gl.getProgramInfoLog(program) ?? ""}`);
  }
  return program;
}

/** The map tokens, read from the page's custom properties (tokens.css), as 0–1 channels. */
export function coloursFromCss(read: (name: string) => string): ReliefColours {
  const rgb = (name: string): [number, number, number] => {
    const [r, g, b] = parseColour(read(name));
    return [r, g, b];
  };
  return {
    ground: rgb("--ground-1"),
    sea: rgb("--map-sea"),
    low: rgb("--map-low"),
    high: rgb("--map-high"),
    peak: rgb("--map-peak"),
    contour: parseColour(read("--map-contour")),
  };
}

/** A CSS colour as tokens.css writes them: "#RRGGBB" or "rgb(R G B / A%)"; black for anything else. */
export function parseColour(text: string): [number, number, number, number] {
  const t = text.trim();
  const hex = /^#([0-9a-fA-F]{6})$/.exec(t);
  if (hex?.[1] !== undefined) {
    const n = Number.parseInt(hex[1], 16);
    return [((n >> 16) & 255) / 255, ((n >> 8) & 255) / 255, (n & 255) / 255, 1];
  }
  const fn = /^rgba?\(\s*(\d+)\s+(\d+)\s+(\d+)\s*(?:\/\s*([\d.]+)(%?))?\s*\)$/.exec(t);
  if (fn !== null) {
    const alpha = fn[4] === undefined ? 1 : Number(fn[4]) / (fn[5] === "%" ? 100 : 1);
    return [Number(fn[1]) / 255, Number(fn[2]) / 255, Number(fn[3]) / 255, alpha];
  }
  return [0, 0, 0, 1];
}

