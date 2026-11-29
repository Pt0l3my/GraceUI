// SPDX-License-Identifier: MIT
// map-view.tsx: a space's map in the browser view (DESIGN §4.13, D91, G27 (a)): its 3D relief, tilted, turned and zoomed
// with the pointer, the keys or the buttons below it. Tiles are asked for as the view needs them (proposal 0016) and
// kept in memory for the revision the space's topic names; a new revision asks again. It draws when something changes,
// never in a loop (invariant 14), and says in words what it cannot draw.
import { useEffect, useRef, useState } from "preact/hooks";
import { clampOrbit, facing, home, metresPerPixel, pan, type Orbit } from "../map/camera.ts";
import { Relief, coloursFromCss } from "../map/relief.ts";
import { TileLoader, heightGrid, levelGrid, type Fetcher, type MapDescription, type TileKey } from "../map/tiles.ts";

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
}

function describe(o: Orbit): string {
  const tilt = Math.round((o.pitch * 180) / Math.PI);
  return `Facing ${facing(o.yaw)}${tilt > 0 ? `, tilted ${tilt}°` : ", from straight above"}.`;
}

export function MapView({ space, map, name, rev, styled = false, fetcher }: MapViewProps) {
  const title = name ?? map.name ?? "Map";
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
    });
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
      const ratio = Math.min(2, window.devicePixelRatio || 1);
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

  // The keys, on the focused map (DESIGN §5.9's repeat rules let a held arrow move it along).
  const onKey = (e: KeyboardEvent): void => {
    const o = orbitRef.current;
    if (o === null) return;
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

  // The pointer: a drag moves the land with it; with the right button or Shift held it turns and tilts; the wheel zooms.
  const drag = useRef<{ id: number; x: number; y: number; turn: boolean } | null>(null);
  const onPointerDown = (e: PointerEvent): void => {
    if (e.button !== 0 && e.button !== 2) return;
    (e.currentTarget as HTMLCanvasElement).setPointerCapture(e.pointerId);
    drag.current = { id: e.pointerId, x: e.clientX, y: e.clientY, turn: e.button === 2 || e.shiftKey };
  };
  const onPointerMove = (e: PointerEvent): void => {
    const d = drag.current;
    const o = orbitRef.current;
    if (d === null || d.id !== e.pointerId || o === null) return;
    const dx = e.clientX - d.x;
    const dy = e.clientY - d.y;
    d.x = e.clientX;
    d.y = e.clientY;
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
    if (drag.current?.id === e.pointerId) {
      drag.current = null;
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

  return (
    <div class="map" role="group" aria-label={title}>
      {problem !== null && <p class="map__problem">{problem}</p>}
      <canvas ref={canvasRef} class="map__canvas" tabIndex={0} aria-label={`${title}, a 3D map`}
              aria-describedby={helpId} onKeyDown={onKey} onPointerDown={onPointerDown} onPointerMove={onPointerMove}
              onPointerUp={onPointerUp} onPointerCancel={onPointerUp} onContextMenu={(e) => e.preventDefault()}
              hidden={problem !== null} />
      <p id={helpId} class="map__help">
        Drag to move the land; drag with the right button or Shift held to turn and tilt it; the wheel zooms. On the
        focused map: the arrow keys move, + and − zoom, Q and E turn, Page Up and Page Down tilt, Home shows it whole.
      </p>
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
    </div>
  );
}
