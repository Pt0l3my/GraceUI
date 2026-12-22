// SPDX-License-Identifier: MIT
// pictures.ts: a graph's pictures in the browser view (1.31, D370): the JPEG a node names by its `image`, fetched from
// the page's own origin (GET /api/picture/<space>/<key>, this PC's pages alone) and kept in memory for the view's life.
// Each is loaded once into an image the view keeps, at most four at a time (the server reads eight at once), and asked
// again twice should it fail (a busy server answers 503), a second later and behind those not asked for yet, so that
// pictures that are not there never hold up those that are; then it is let go, and its node keeps its body (invariant
// 2: nothing is drawn in its place). A graph asks for its newest 512 alone (D377; the game's one texture holds 210).
// The server sends no-store, so a picture lives here alone and never on the disk; the graph's faces and the rows' steps
// draw from the image this holds, never asking again.

export const PICTURE_LOADS = 4;
export const PICTURES_MAX = 512;
const TRIES = 3;
const RETRY_MS = 1000;

export function pictureUrl(space: string, key: string): string {
  return `/api/picture/${space}/${key}`;  // both are of a-z, 0-9, '.', '_' and '-' alone: nothing to escape
}

/** The pictures a graph asks for: its nodes' keys, the newest first by time, each once, PICTURES_MAX at most (D377). */
export function newestPictures(nodes: readonly { t: number; image?: string }[]): string[] {
  const named = nodes.filter((n): n is { t: number; image: string } => n.image !== undefined);
  named.sort((a, b) => b.t - a.t);
  return [...new Set(named.map((n) => n.image))].slice(0, PICTURES_MAX);
}

type State = "waiting" | "loading" | "failed" | HTMLImageElement;

/** A graph's pictures: asked for by key, loaded in turn, `onLoad` called (on no particular frame) as each comes. */
export class PictureLoader {
  private readonly state = new Map<string, State>();
  private readonly queue: [key: string, attempt: number][] = [];
  private active = 0;
  private stopped = false;
  private readonly space: string;
  private readonly onLoad: () => void;

  constructor(space: string, onLoad: () => void) {
    this.space = space;
    this.onLoad = onLoad;
  }

  /**
   * Asks for each key not yet asked for, in order. A showcase build (D359) is static files with no picture route behind
   * them, so it asks for none and every node keeps its body, as a tile there is "none".
   */
  want(keys: Iterable<string>): void {
    if (this.stopped || typeof Image === "undefined") return;
    if (typeof __GRACEUI_SHOWCASE__ !== "undefined" && __GRACEUI_SHOWCASE__) return;  // undefined where Node tests run
    for (const key of keys) {
      if (!this.state.has(key)) {
        this.state.set(key, "waiting");
        this.queue.push([key, 1]);
      }
    }
    this.pump();
  }

  /** The picture of `key`, decoded and whole, or null while it comes or after it failed. */
  get(key: string): HTMLImageElement | null {
    const s = this.state.get(key);
    return typeof s === "object" ? s : null;
  }

  /** The view has gone: nothing more is loaded or told, and what was kept is let go. */
  stop(): void {
    this.stopped = true;
    this.queue.length = 0;
    this.state.clear();
  }

  private pump(): void {
    while (!this.stopped && this.active < PICTURE_LOADS && this.queue.length > 0) {
      const [key, attempt] = this.queue.shift()!;
      this.active += 1;
      this.state.set(key, "loading");
      this.load(key, attempt);
    }
  }

  private load(key: string, attempt: number): void {
    const image = new Image();
    image.decoding = "async";
    image.alt = "";
    image.onload = () => {
      if (this.stopped) return;
      this.state.set(key, image);
      this.done();
      this.onLoad();
    };
    image.onerror = () => {
      if (this.stopped) return;
      if (attempt < TRIES) {
        this.state.set(key, "waiting");
        setTimeout(() => {
          if (this.stopped) return;
          this.queue.push([key, attempt + 1]);
          this.pump();
        }, RETRY_MS);
      } else {
        this.state.set(key, "failed");
      }
      this.done();
    };
    image.src = pictureUrl(this.space, key);
  }

  private done(): void {
    this.active -= 1;
    this.pump();
  }
}

/**
 * Draws `image` cut to a disc of radius `r` at (x, y), its middle square scaled to fill it, as a node's face (proposal
 * 0021 §3.7): the body's rim and glow stay the scene's around it.
 */
export function drawFace(ctx: CanvasRenderingContext2D, image: HTMLImageElement, x: number, y: number, r: number,
                         alpha = 1): void {
  const side = Math.min(image.naturalWidth, image.naturalHeight);
  if (side <= 0 || r <= 0) return;
  const sx = (image.naturalWidth - side) / 2;
  const sy = (image.naturalHeight - side) / 2;
  ctx.save();
  ctx.globalAlpha = alpha;
  ctx.beginPath();
  ctx.arc(x, y, r, 0, Math.PI * 2);
  ctx.clip();
  ctx.drawImage(image, sx, sy, side, side, x - r, y - r, r * 2, r * 2);
  ctx.restore();
}
