// SPDX-License-Identifier: MIT
// map-view.tsx: a space's map in the browser view (DESIGN §4.13, D91, G27 (a)): its 3D relief, tilted, turned and zoomed
// with the pointer, the keys or the buttons below it. Tiles are asked for as the view needs them (proposal 0016) and
// kept in memory for the revision the space's topic names; a new revision asks again. Its layers (D307 to D311) are
// drawn over the relief: a legend to show or hide each for the moment, a tooltip at hover or focus, the focus walk on
// the keys, a chosen item's detail beside it, a timeline where items carry times, and one flare for new things. It
// draws when something changes, never in a loop (invariant 14; the flare is one, once), and says in words what it
// cannot draw.
import { useEffect, useMemo, useRef, useState } from "preact/hooks";
import { clampOrbit, facing, home, metresPerPixel, pan, type Orbit } from "../map/camera.ts";
import { itemsTimed, playTime, type MapItem } from "../map/layers.ts";
import { drawOverlay, hit, nearest, overlayColours, place, stepFrom, type GlowLevel } from "../map/overlay.ts";
import type { Placed, ShownLayer } from "../map/overlay.ts";
import { Relief, coloursFromCss } from "../map/relief.ts";
import { TileLoader, heightGrid, levelGrid, type Fetcher, type MapDescription, type TileKey } from "../map/tiles.ts";
import { drawnZoom, pointIn } from "./own-pixels.ts";
import { noAutoscroll } from "./press.ts";

const FLARE_MS = 1200;  // the one flare of new things, when the map first shows them (D310)

const TURN = Math.PI / 12;   // 15° a press
const TILT = Math.PI / 18;   // 10° a press
const ZOOM = 1.25;

export interface MapViewProps {
  space: string;
  map: MapDescription;       // the same object while the page data is unchanged: a new one makes the relief anew
  name?: string;             // its name, as the revision topic gives it (D296)
  rev: number | null;        // the revision topic's rev, null until it has come
  styled?: boolean;          // the relief in GraceUI's own styling, without the space's image (Settings › Map's base: none)
  fetcher?: Fetcher;         // the tests' own
  layers?: ShownLayer[];     // its published layers, bottom to top (an unpublished one is absent, invariant 2)
  opensShown?: Record<string, boolean>;  // each layer's `shown` setting as the space holds it; absent, shown
  now?: number | null;       // the play time now (D309), from the map's now topic
  glow?: GlowLevel;          // the map's glow level (D314), from the setting its `glow` names; full without one
  chosen?: string | null;    // the chosen item, "<layer>/<item>", whose detail the page shows
  onChoose?: (layer: ShownLayer, item: MapItem) => void;
}

function describe(o: Orbit): string {
  const tilt = Math.round((o.pitch * 180) / Math.PI);
  return `Facing ${facing(o.yaw)}${tilt > 0 ? `, tilted ${tilt}°` : ", from straight above"}.`;
}

export function MapView({ space, map, name, rev, styled = false, fetcher, layers = [], opensShown = {}, now = null,
                         glow = "full", chosen = null, onChoose }: MapViewProps) {
  const title = name ?? map.name ?? "Map";
  const overlayRef = useRef<HTMLCanvasElement>(null);
  const placedRef = useRef<Placed[]>([]);
  const drawnRef = useRef<ShownLayer[]>([]);
  // The legend's choices for the moment, the space never told (proposal 0018 §2); each layer as its setting opens it.
  const [hidden, setHidden] = useState<Set<string>>(() => new Set());
  const seenLayers = useRef<Set<string>>(new Set());
  const [time, setTime] = useState<number | null>(null);  // the timeline's time; null: now
  const [hover, setHover] = useState(-1);
  const [focus, setFocus] = useState(-1);
  const [tip, setTip] = useState<{ x: number; y: number; text: string } | null>(null);
  const tipRef = useRef<HTMLParagraphElement>(null);
  const flareRef = useRef(0);
  const flaredRef = useRef(false);
  const stateRef = useRef({ hover: -1, focus: -1 });
  stateRef.current = { hover, focus };
  // A layer opens as its setting says, the first time it is published; after that the legend's choice stands.
  for (const layer of layers) {
    if (!seenLayers.current.has(layer.id)) {
      seenLayers.current.add(layer.id);
      if (opensShown[layer.id] === false) hidden.add(layer.id);
    }
  }
  const shownLayers = useMemo(() => layers.filter((l) => !hidden.has(l.id)), [layers, hidden, hidden.size]);
  drawnRef.current = shownLayers;
  // The timeline (D309): from the earliest time any shown item carries to now, never past it.
  const span = useMemo(() => itemsTimed(shownLayers.flatMap((l) => l.items)), [shownLayers]);
  const end = span === null ? 0 : Math.max(span.first, now ?? span.last);
  const at = span === null || time === null ? Infinity : Math.min(time, end);
  const timeRef = useRef(Infinity);
  timeRef.current = at;
  const glowRef = useRef<GlowLevel>("full");
  glowRef.current = glow;
  const canvasRef = useRef<HTMLCanvasElement>(null);
  const reliefRef = useRef<Relief | null>(null);
  const loaderRef = useRef<TileLoader | null>(null);
  const orbitRef = useRef<Orbit | null>(null);
  const frameRef = useRef<number | null>(null);
  const sizeRef = useRef<[number, number]>([0, 0]);
  const [problem, setProblem] = useState<string | null>(null);
  const [status, setStatus] = useState("");
  const helpId = `map-help-${space}-${map.id}`.replace(/[^A-Za-z0-9-]/g, "_");

  // Asks for what the view needs: the coarsest height level and image level whole, then the levels the zoom calls for,
  // their tiles in view, nearest the target first.
  const want = (): void => {
    const relief = reliefRef.current;
    const loader = loaderRef.current;
    const o = orbitRef.current;
    if (relief === null || loader === null || o === null) return;
    const [w, d] = relief.metres;
    const keys: { key: TileKey; priority: number }[] = [];
    const whole = (kind: "image" | "height", level: number, grid: [number, number] | undefined, first: number): void => {
      if (grid === undefined) return;
      for (let y = 0; y < grid[1]; ++y) {
        for (let x = 0; x < grid[0]; ++x) {
          keys.push({ key: { kind, level, x, y },
            priority: Math.hypot(((x + 0.5) * w) / grid[0] - o.x, ((y + 0.5) * d) / grid[1] - o.z) + first });
        }
      }
    };
    const heightLevels = map.heights?.levels ?? 0;
    if (heightLevels > 0) {
      whole("height", heightLevels - 1, heightGrid(map, heightLevels - 1), -2e9);
    }
    if (!styled) {
      whole("image", map.levels.length - 1, levelGrid(map, map.levels.length - 1), -1e9);
    }
    const [cw, ch] = sizeRef.current;
    keys.push(...relief.visible(o, cw, ch).keys.filter((k) => !styled || k.key.kind === "height"));
    loader.forgetWanted();
    loader.want(keys);
  };

  const draw = (): void => {
    if (frameRef.current !== null) return;
    frameRef.current = requestAnimationFrame(() => {
      frameRef.current = null;
      const relief = reliefRef.current;
      const o = orbitRef.current;
      const [cw, ch] = sizeRef.current;
      if (relief === null || o === null || cw === 0 || ch === 0) return;
      if (styled) {
        relief.drawStyled(o, cw, ch);
      } else {
        relief.draw(o, cw, ch);
      }
      drawLayers(relief, o);
    });
  };

  // The layers over the relief, placed through its camera at the timeline's time (D311).
  const drawLayers = (relief: Relief, o: Orbit): void => {
    const canvas = overlayRef.current;
    const ctx = canvas?.getContext("2d") ?? null;
    if (canvas === null || ctx === null) return;
    const [cw, ch] = sizeRef.current;
    const width = canvas.clientWidth;
    const height = canvas.clientHeight;
    if (canvas.width !== cw || canvas.height !== ch) {
      canvas.width = cw;
      canvas.height = ch;
    }
    ctx.setTransform(1, 0, 0, 1, 0, 0);
    ctx.clearRect(0, 0, cw, ch);
    ctx.setTransform(cw / Math.max(1, width), 0, 0, ch / Math.max(1, height), 0, 0);
    const shown = drawnRef.current;
    const style = getComputedStyle(canvas);
    const serif = style.getPropertyValue("--font-serif").trim() || "serif";
    const sans = style.getPropertyValue("--font-sans").trim() || "sans-serif";
    const [w, d] = relief.metres;
    const grid = map.levels[0]?.tiles ?? [1, 1];
    const ground = { perPixel: [w / ((grid[0] ?? 1) * 256), d / ((grid[1] ?? 1) * 256)] as [number, number],
      heightAt: (x: number, z: number) => relief.heightAt(x, z), step: relief.sampleStep * 2 };
    const at = timeRef.current;
    placedRef.current = place(shown, relief.matrix(o, cw, ch), ground, width, height, at, (text, px) => {
      ctx.font = `600 ${px}px ${serif}`;
      return ctx.measureText(text).width;
    });
    drawOverlay(ctx, placedRef.current, shown, overlayColours((n) => style.getPropertyValue(n)),
                { ...stateRef.current, flare: flareRef.current, serif, sans, glow: glowRef.current });
  };

  const move = (next: Orbit, say: boolean): void => {
    const relief = reliefRef.current;
    if (relief === null) return;
    const [w, d] = relief.metres;
    orbitRef.current = clampOrbit(next, w, d);
    if (say) setStatus(describe(orbitRef.current));
    want();
    draw();
  };

  // The relief and its loader, made once per map and style; the revision is followed below.
  useEffect(() => {
    const canvas = canvasRef.current;
    if (canvas === null) return;
    const gl = canvas.getContext("webgl2", { antialias: true });
    if (gl === null) {
      setProblem("This browser cannot draw the map in 3D.");
      return;
    }
    const style = getComputedStyle(document.documentElement);
    let relief: Relief;
    try {
      relief = new Relief(gl, map, coloursFromCss((name) => style.getPropertyValue(name)));
    } catch {
      setProblem("This browser cannot draw the map in 3D.");
      return;
    }
    reliefRef.current = relief;
    const loader = new TileLoader(space, map, (key, tile) => {
      relief.put(key, tile);
      draw();
    }, fetcher);
    loaderRef.current = loader;
    const fit = (): void => {
      const ratio = Math.min(2, (window.devicePixelRatio || 1) * drawnZoom(canvas));  // sharp where the page is zoomed
      const width = Math.max(1, Math.round(canvas.clientWidth * ratio));
      const height = Math.max(1, Math.round(canvas.clientHeight * ratio));
      canvas.width = width;
      canvas.height = height;
      sizeRef.current = [width, height];
      if (orbitRef.current === null) {
        const [w, d] = relief.metres;
        orbitRef.current = home(w, d, width / height);
        setStatus(describe(orbitRef.current));
      }
      want();
      draw();
    };
    const observer = new ResizeObserver(fit);
    observer.observe(canvas);
    fit();
    const lost = (e: Event): void => {
      e.preventDefault();
      setProblem("The map's drawing was interrupted. It comes back on its own if the browser allows.");
    };
    canvas.addEventListener("webglcontextlost", lost);
    return () => {
      observer.disconnect();
      canvas.removeEventListener("webglcontextlost", lost);
      if (frameRef.current !== null) cancelAnimationFrame(frameRef.current);
      frameRef.current = null;
      loader.stop();
      relief.dispose();
      reliefRef.current = null;
      loaderRef.current = null;
      orbitRef.current = null;
    };
  }, [space, map, styled]);

  // A new revision: the relief keeps nothing of the old one, and everything is asked for again (what the old one
  // showed may no longer be shown, D90).
  useEffect(() => {
    const loader = loaderRef.current;
    if (loader === null || rev === null || loader.current === rev) return;
    if (loader.current >= 0) {
      reliefRef.current?.reset();
    }
    loader.revision(rev);
    want();
    draw();
  }, [rev, space, map, styled]);

  // The tooltip sits over its item, placed by CSSOM, which the CSP allows (no inline style).
  useEffect(() => {
    tipRef.current?.style.setProperty("--tip-x", `${tip?.x ?? 0}px`);
    tipRef.current?.style.setProperty("--tip-y", `${tip?.y ?? 0}px`);
  }, [tip]);

  // The layers, the legend, the timeline, the hover and the focus each draw again; nothing moves by itself.
  useEffect(() => {
    if (hover >= placedRef.current.length) setHover(-1);
    draw();
  }, [shownLayers, at, hover, focus, chosen, glow]);

  // New things flare once when the map first shows them (D310): one rise and fall over 1.2 s, never under reduced
  // motion, and never again while the map stays open (invariant 14).
  useEffect(() => {
    if (flaredRef.current || !shownLayers.some((l) => l.items.some((i) => i.fresh))) return undefined;
    flaredRef.current = true;
    if (window.matchMedia("(prefers-reduced-motion: reduce)").matches) return undefined;
    const start = performance.now();
    let frame = 0;
    const tick = (t: number): void => {
      const f = Math.min(1, (t - start) / FLARE_MS);
      flareRef.current = Math.sin(Math.PI * f);
      const relief = reliefRef.current;
      const o = orbitRef.current;
      if (relief !== null && o !== null) drawLayers(relief, o);
      if (f < 1) {
        frame = requestAnimationFrame(tick);
      } else {
        flareRef.current = 0;
        draw();
      }
    };
    frame = requestAnimationFrame(tick);
    return () => cancelAnimationFrame(frame);
  }, [shownLayers]);

  // What the tooltip and the status line say of an item: its tip, else its words, with its layer's name.
  const describeItem = (i: number): string | null => {
    const it = placedRef.current[i];
    const layer = it !== undefined ? drawnRef.current[it.layer] : undefined;
    if (it === undefined || layer === undefined) return null;
    const words = it.item.tip !== "" ? it.item.tip : it.item.text;
    return words !== "" ? `${layer.name}: ${words}` : layer.name;
  };
  const showTip = (i: number): void => {
    const it = placedRef.current[i];
    const words = describeItem(i);
    setTip(it !== undefined && words !== null ? { x: it.anchor.x, y: it.anchor.y, text: words } : null);
  };
  const choose = (i: number): void => {
    const it = placedRef.current[i];
    const layer = it !== undefined ? drawnRef.current[it.layer] : undefined;
    if (it !== undefined && layer !== undefined) onChoose?.(layer, it.item);
  };

  // The keys, on the focused map (DESIGN §5.9's repeat rules let a held arrow move it along).
  const onKey = (e: KeyboardEvent): void => {
    const o = orbitRef.current;
    if (o === null) return;
    // The focus walk (proposal 0018 §4): F to the item nearest the centre, the arrows to the nearest the way they
    // point, Enter to show its detail, Escape back to moving the map.
    if ((e.key === "f" || e.key === "F") && !e.ctrlKey && !e.metaKey && !e.altKey) {  // Ctrl+F stays the browser's
      const canvas = canvasRef.current;
      const i = canvas !== null ? nearest(placedRef.current, canvas.clientWidth / 2, canvas.clientHeight / 2) : -1;
      e.preventDefault();
      setFocus(i);
      if (i >= 0) {
        showTip(i);
        setStatus(describeItem(i) ?? "");
      } else {
        setStatus("Nothing on the map here.");
      }
      return;
    }
    if (focus >= 0) {
      const step = { ArrowLeft: [-1, 0], ArrowRight: [1, 0], ArrowUp: [0, -1], ArrowDown: [0, 1] }[e.key];
      if (step !== undefined) {
        e.preventDefault();
        const i = stepFrom(placedRef.current, focus, step[0] ?? 0, step[1] ?? 0);
        if (i >= 0) {
          setFocus(i);
          showTip(i);
          setStatus(describeItem(i) ?? "");
        }
        return;
      }
      if (e.key === "Enter") {
        e.preventDefault();
        choose(focus);
        return;
      }
      if (e.key === "Escape") {
        e.preventDefault();
        e.stopPropagation();
        setFocus(-1);
        setTip(null);
        setStatus(describe(o));
        return;
      }
    }
    let next: Orbit | null = null;
    switch (e.key) {
      case "ArrowLeft": next = pan(o, -1, 0); break;
      case "ArrowRight": next = pan(o, 1, 0); break;
      case "ArrowUp": next = pan(o, 0, 1); break;
      case "ArrowDown": next = pan(o, 0, -1); break;
      case "+": case "=": next = { ...o, distance: o.distance / ZOOM }; break;
      case "-": case "_": next = { ...o, distance: o.distance * ZOOM }; break;
      case "q": case "Q": next = { ...o, yaw: o.yaw - TURN }; break;
      case "e": case "E": next = { ...o, yaw: o.yaw + TURN }; break;
      case "PageUp": next = { ...o, pitch: o.pitch + TILT }; break;
      case "PageDown": next = { ...o, pitch: o.pitch - TILT }; break;
      case "Home": {
        const relief = reliefRef.current;
        const [cw, ch] = sizeRef.current;
        if (relief !== null) next = home(relief.metres[0], relief.metres[1], cw / Math.max(1, ch));
        break;
      }
      default: return;
    }
    e.preventDefault();
    if (next !== null) move(next, true);
  };

  // The pointer: a drag moves the land with it, the wheel held as well (D509); with the right button or Shift held it
  // turns and tilts; the wheel zooms.
  const drag = useRef<{ id: number; x: number; y: number; turn: boolean; moved: number } | null>(null);
  const own = (e: PointerEvent): { x: number; y: number } => pointIn(e.currentTarget as HTMLCanvasElement, e);
  const onPointerDown = (e: PointerEvent): void => {
    if (e.button > 2) return;
    (e.currentTarget as HTMLCanvasElement).setPointerCapture(e.pointerId);
    drag.current = { id: e.pointerId, ...own(e), turn: e.button === 2 || e.shiftKey, moved: 0 };
  };
  const onPointerMove = (e: PointerEvent): void => {
    const d = drag.current;
    const o = orbitRef.current;
    const p = own(e);
    if (d === null) {
      // No button held: the item under the pointer is lit and its tooltip shown (proposal 0018 §3).
      const i = hit(placedRef.current, drawnRef.current, p.x, p.y);
      if (i !== hover) {
        setHover(i);
        if (i >= 0) showTip(i);
        else if (focus < 0) setTip(null);
      }
      return;
    }
    if (d.id !== e.pointerId || o === null) return;
    const dx = p.x - d.x;
    const dy = p.y - d.y;
    d.x = p.x;
    d.y = p.y;
    d.moved += Math.abs(dx) + Math.abs(dy);
    if (d.turn) {
      move({ ...o, yaw: o.yaw - dx * 0.006, pitch: o.pitch + dy * 0.006 }, false);
    } else {
      const canvas = canvasRef.current;
      const ratio = canvas !== null && canvas.clientHeight > 0 ? sizeRef.current[1] / canvas.clientHeight : 1;
      const perPixel = metresPerPixel(o, sizeRef.current[1]) * ratio;
      const step = o.distance * 0.1;
      move(pan(o, (-dx * perPixel) / step, (dy * perPixel) / step), false);
    }
  };
  const onPointerUp = (e: PointerEvent): void => {
    const d = drag.current;
    if (d?.id === e.pointerId) {
      drag.current = null;
      if (d.moved < 4 && !d.turn && e.type === "pointerup" && e.button === 0) {
        // A click, not a drag: the item under it is chosen, its detail shown beside the map.
        const p = own(e);
        const i = hit(placedRef.current, drawnRef.current, p.x, p.y);
        if (i >= 0) {
          setFocus(i);
          showTip(i);
          choose(i);
          return;
        }
      }
      if (orbitRef.current !== null) setStatus(describe(orbitRef.current));
    }
  };
  useEffect(() => {
    const canvas = canvasRef.current;
    if (canvas === null) return;
    const wheel = (e: WheelEvent): void => {
      const o = orbitRef.current;
      if (o === null) return;
      e.preventDefault();
      move({ ...o, distance: o.distance * Math.exp(e.deltaY * 0.0015) }, false);
    };
    canvas.addEventListener("wheel", wheel, { passive: false });
    return () => canvas.removeEventListener("wheel", wheel);
  }, []);

  const press = (change: (o: Orbit) => Orbit) => () => {
    const o = orbitRef.current;
    if (o !== null) move(change(o), true);
  };
  const whole = (): void => {
    const relief = reliefRef.current;
    const [cw, ch] = sizeRef.current;
    if (relief !== null) move(home(relief.metres[0], relief.metres[1], cw / Math.max(1, ch)), true);
  };

  const toggle = (id: string): void => {
    const next = new Set(hidden);
    if (next.has(id)) next.delete(id);
    else next.add(id);
    setHidden(next);
    setFocus(-1);
    setTip(null);
  };

  return (
    <div class="map" role="group" aria-label={title}>
      {problem !== null && <p class="map__problem">{problem}</p>}
      <div class="map__stage" hidden={problem !== null}>
        <canvas ref={canvasRef} class="map__canvas" tabIndex={0} aria-label={`${title}, a 3D map`}
                data-focus={`map:${map.id}`} data-focus-named=""
                aria-describedby={helpId} onKeyDown={onKey} onPointerDown={onPointerDown}
                onPointerMove={onPointerMove} onPointerUp={onPointerUp} onPointerCancel={onPointerUp}
                onPointerLeave={() => { if (drag.current === null) { setHover(-1); if (focus < 0) setTip(null); } }}
                onBlur={() => { setFocus(-1); setTip(null); }}
                onContextMenu={(e) => e.preventDefault()} onMouseDown={noAutoscroll} />
        <canvas ref={overlayRef} class="map__overlay" aria-hidden="true" />
        {tip !== null && <p ref={tipRef} class="map__tip" role="tooltip">{tip.text}</p>}
      </div>
      <div class="map__bar">
        <button type="button" class="button" onClick={press((o) => ({ ...o, distance: o.distance / ZOOM }))}>Zoom in</button>
        <button type="button" class="button" onClick={press((o) => ({ ...o, distance: o.distance * ZOOM }))}>Zoom out</button>
        <button type="button" class="button" onClick={press((o) => ({ ...o, yaw: o.yaw - TURN }))}>Turn left</button>
        <button type="button" class="button" onClick={press((o) => ({ ...o, yaw: o.yaw + TURN }))}>Turn right</button>
        <button type="button" class="button" onClick={press((o) => ({ ...o, pitch: o.pitch + TILT }))}>Tilt more</button>
        <button type="button" class="button" onClick={press((o) => ({ ...o, pitch: o.pitch - TILT }))}>Tilt less</button>
        <button type="button" class="button" onClick={whole}>Whole map</button>
        <span class="map__status" role="status">{status}</span>
      </div>
      <p id={helpId} class="map__help">
        Drag to move the land, with the left button or the mouse wheel held; drag with the right button or Shift held to
        turn and tilt it; the wheel zooms. On the focused map: the arrow keys move, + and − zoom, Q and E turn, Page Up
        and Page Down tilt, Home shows it whole.
        {layers.length > 0 && " Point at a mark to read it, or click it to see more; on the keys, F goes to the one " +
          "nearest the middle, the arrows to the next, Enter shows more and Escape goes back to moving the map."}
      </p>
      {layers.length > 0 && (
        <div class="map__legend" role="group" aria-label="Shown on the map">
          {layers.map((l) => (
            <button type="button" key={l.id} class={`map__key map__key--${l.tone}`} aria-pressed={!hidden.has(l.id)}
                    data-layer={l.id} data-focus={`map-layer:${map.id}/${l.id}`} onClick={() => toggle(l.id)}>
              <span class={`map__swatch map__swatch--${l.kind}`} aria-hidden="true" />{l.name}
            </button>
          ))}
        </div>
      )}
      {span !== null && (
        <div class="map__timeline">
          <label class="map__timeline-label" for={`${helpId}-time`}>Up to</label>
          <input id={`${helpId}-time`} type="range" class="map__timeline-range" min={span.first} max={end}
                 data-focus={`map-time:${map.id}`} data-focus-named="Up to"
                 step={1} value={Number.isFinite(at) ? at : end}
                 aria-valuetext={time === null || at >= end ? "Now" : playTime(at)}
                 onInput={(e) => {
                   const v = Number((e.currentTarget as HTMLInputElement).value);
                   setTime(v >= end ? null : v);
                 }} />
          <span class="map__timeline-words">{time === null || at >= end ? "Now" : `${playTime(at)} of play`}</span>
        </div>
      )}
    </div>
  );
}
