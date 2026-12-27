// SPDX-License-Identifier: MIT
// graph-view.tsx: a graph in the browser view (proposal 0020): a space's things and their links in 3D, with play time
// along one axis, in the full look (scene.ts) or the plain one (overlay.ts's drawPlain; GraceUI › Menu › Graphs, and
// wherever WebGL2 is missing). The mouse turns (drag), pans (the wheel held, the right button or Shift) and zooms (the
// wheel rolled); a click or Enter
// opens a node's detail. The keys walk the nodes: ← and → in time, ↑ and ↓ along the focused node's links. The legend
// and the play-time range narrow what is drawn; the space is never told. Drawn only when something changes: nothing
// moves on its own (invariant 14). Only what the space sent is drawn or counted (invariant 2).
import { useEffect, useMemo, useRef, useState } from "preact/hooks";
import { chainSteps, layoutGraph } from "../graph/layout.ts";
import { readGraphBody, type GraphBody, type GraphInfo } from "../graph/body.ts";
import { GraphScene, graphColours, type GraphColours, type SceneLink, type SceneNode } from "../graph/scene.ts";
import { axisTicks, drawLabels, drawPlain, onScreen, pick, placeLabels, placeTicks, tickWords, type OnScreen } from
  "../graph/overlay.ts";
import { clampGraphOrbit, graphFit, graphHome, graphMatrices, panned, turned, zoomed, type GraphOrbit }
  from "../graph/orbit.ts";
import { project } from "../map/camera.ts";
import { playTime } from "../map/layers.ts";
import type { Json } from "../protocol.ts";
import { PictureLoader, newestPictures, drawFace } from "../graph/pictures.ts";
import { drawnZoom, pointIn } from "./own-pixels.ts";
import { noAutoscroll } from "./press.ts";

const TURN = Math.PI / 12;
const ZOOM = 1.25;
const LABELS = 14;
const NO_PARTS: readonly (Json | undefined)[] = [];

export interface GraphViewProps {
  space: string;
  info: GraphInfo;
  body: Json | undefined;
  parts?: readonly (Json | undefined)[];  // the bodies of the members its parts name, in their order (D364)
  glow?: number;          // 1 full, 0.5 soft, 0 off (D314)
  plain?: boolean;        // GraceUI › Menu › Graphs: Plain
  chosen?: string | null; // the node whose detail the page draws below the graph (D361), by its id
  pictures?: boolean;     // nodes' pictures may be fetched (1.31, D370): this PC's own page, never a paired device's
  onOpenDetail?: (node: string, detail: string) => void;
}

export function GraphView({ space, info, body, parts = NO_PARTS, glow = 1, plain = false, chosen = null,
                           pictures = false, onOpenDetail }: GraphViewProps) {
  // Read again only when the topic or one of its parts changes: each body is its own object until republished.
  const graph: GraphBody = useMemo(() => readGraphBody(info, body, parts), [info, body, ...parts]);
  const kindIndex = useMemo(() => new Map(info.kinds.map((k, i) => [k.id, i])), [info]);
  const layout = useMemo(() => layoutGraph(info.kinds.map((k) => k.id), graph.nodes, graph.links), [info, graph]);
  // The nodes as the layout placed them (its order: time, kind, id), and the links between them.
  const byId = useMemo(() => new Map(graph.nodes.map((n) => [n.id, n])), [graph]);
  const nodes = useMemo(() => layout.nodes.map((p) => byId.get(p.id)!), [layout, byId]);
  const index = useMemo(() => new Map(layout.nodes.map((p, i) => [p.id, i])), [layout]);
  const threads = useMemo(() => new Set(info.links.filter((l) => l.style === "thread").map((l) => l.id)), [info]);
  // The chains in the order of their strands, each with its steps (1.30, proposal 0021): a strand is a thread through
  // its steps in order, drawn as the journey's order is, in gold.
  const chainOf = useMemo(() => new Map(graph.chains.map((c) => [c.id, c])), [graph]);
  const steps = useMemo(() => chainSteps(layout.chains, nodes), [layout, nodes]);
  const scene: { nodes: SceneNode[]; links: SceneLink[] } = useMemo(() => ({
    nodes: layout.nodes.map((p, i) => {
      const k = kindIndex.get(nodes[i]!.kind) ?? 0;
      return { x: p.x, y: p.y, z: p.z, size: p.size, tone: k, icon: info.kinds[k]?.icon ?? "spark" };
    }),
    links: [
      ...graph.links.map((l) => ({ a: index.get(l.from)!, b: index.get(l.to)!, thread: threads.has(l.kind) })),
      ...steps.flatMap((s) => s.slice(1).map((b, j) => ({ a: s[j]!, b, thread: true }))),
    ],
  }), [layout, nodes, graph, index, kindIndex, info, threads, steps]);
  const neighbours = useMemo(() => {
    const out: number[][] = scene.nodes.map(() => []);
    for (const l of scene.links) {
      out[l.a]!.push(l.b);
      out[l.b]!.push(l.a);
    }
    return out.map((list) => [...new Set(list)].sort((a, b) => a - b));
  }, [scene]);

  // The legend's and the range's choices, for the moment, the space never told.
  const [hidden, setHidden] = useState<Set<string>>(() => new Set(info.kinds.filter((k) => !k.shown).map((k) => k.id)));
  const first = layout.axis[0]?.[0] ?? 0;
  const last = layout.axis[layout.axis.length - 1]?.[0] ?? 0;
  const [range, setRange] = useState<[number | null, number | null]>([null, null]);
  const from = range[0] ?? first;
  const to = range[1] ?? last;
  const shown = useMemo(() => nodes.map((n) => !hidden.has(n.kind) && n.t >= from && n.t <= to),
                        [nodes, hidden, from, to]);
  // The focus, the open card and the walk's anchor are held by their nodes' ids, and their places read from the body
  // drawn (D366): a journey that grows, or a part republished, moves the layout's order under them, and a key pressed
  // in the render that takes a new body still reaches the node the player chose.
  const [focusId, setFocusId] = useState<string | null>(null);
  const [hover, setHover] = useState(-1);
  const [detailId, setDetailId] = useState<string | null>(null);
  const [anchorAt, setAnchorAt] = useState<{ node: string; at: number } | null>(null);
  const placeOf = (id: string | null): number => (id === null ? -1 : index.get(id) ?? -1);
  const idOf = (i: number): string | null => (i >= 0 ? nodes[i]?.id ?? null : null);
  const focus = placeOf(focusId);
  const detail = placeOf(detailId);
  const anchor = anchorAt !== null && index.has(anchorAt.node) ? { node: index.get(anchorAt.node)!, at: anchorAt.at }
    : null;
  const setFocus = (i: number): void => setFocusId(idOf(i));
  const setDetail = (i: number): void => setDetailId(idOf(i));
  const setAnchor = (a: { node: number; at: number } | null): void => {
    const id = a === null ? null : idOf(a.node);
    setAnchorAt(a === null || id === null ? null : { node: id, at: a.at });
  };
  const [status, setStatus] = useState("");
  const [problem, setProblem] = useState<string | null>(null);
  // The chain the player framed (1.30, proposal 0021 §2.5): the others fall back while it is.
  const [framed, setFramed] = useState<string | null>(null);
  const rows = useMemo(() => layout.chains.flatMap((id, c) => {
    const chain = chainOf.get(id);
    return chain === undefined ? [] : [{ chain, steps: steps[c] ?? [] }];
  }), [layout, chainOf, steps]);
  const faint = useMemo(() => framed === null ? undefined : nodes.map((n) => n.chain !== framed), [framed, nodes]);

  const canvasRef = useRef<HTMLCanvasElement>(null);
  const overlayRef = useRef<HTMLCanvasElement>(null);
  const sceneRef = useRef<GraphScene | null>(null);
  const coloursRef = useRef<GraphColours | null>(null);
  const orbitRef = useRef<GraphOrbit | null>(null);
  const sizeRef = useRef<[number, number, number]>([0, 0, 1]);
  const atRef = useRef<OnScreen[]>([]);
  const frameRef = useRef<number | null>(null);
  const [full, setFull] = useState(!plain);
  const live = useRef({ focus, hover, shown, faint, glow, full });
  live.current = { focus, hover, shown, faint, glow, full: full && !plain };
  // What the next frame draws, read when it is drawn, never from an earlier render's closure.
  const data = useRef({ scene, layout, nodes, neighbours });
  data.current = { scene, layout, nodes, neighbours };
  // The nodes' pictures (1.31, D370): loaded once each for the view's life, the faces drawn and the rows painted as
  // each comes; a node whose picture never comes keeps its body.
  const loaderRef = useRef<PictureLoader | null>(null);
  const drawRef = useRef<() => void>(() => {});
  const [, setPicturesCome] = useState(0);
  useEffect(() => {
    if (!pictures) return undefined;
    const loader = new PictureLoader(space, () => {
      setPicturesCome((n) => n + 1);
      drawRef.current();
    });
    loaderRef.current = loader;
    return () => {
      loader.stop();
      loaderRef.current = null;
    };
  }, [space, pictures]);
  useEffect(() => {
    loaderRef.current?.want(newestPictures(nodes));
  }, [nodes, pictures]);
  const helpId = `graph-help-${space}-${info.id}`.replace(/[^A-Za-z0-9-]/g, "_");
  const extent = { length: layout.length, radius: layout.radius };

  const draw = (): void => {
    if (frameRef.current !== null) return;
    frameRef.current = requestAnimationFrame(() => {
      frameRef.current = null;
      const o = orbitRef.current;
      const colours = coloursRef.current;
      const overlay = overlayRef.current;
      const [w, h, ratio] = sizeRef.current;
      if (o === null || colours === null || overlay === null || w === 0 || h === 0) return;
      const { scene, layout, nodes, neighbours } = data.current;
      const extent = { length: layout.length, radius: layout.radius };
      const m = graphMatrices(o, w / h, extent);
      const st = live.current;
      const at = onScreen(scene.nodes, m.vp, m.proj, w, h);
      atRef.current = at;
      const ctx = overlay.getContext("2d");
      if (ctx === null) return;
      const ticks = axisTicks(layout.axis);
      const floorY = -(layout.radius + 1.6);
      if (st.full && sceneRef.current !== null) {
        sceneRef.current.draw(m, o.distance, Math.round(w * ratio), Math.round(h * ratio),
                              { shown: st.shown, faint: st.faint, focus: st.focus, hover: st.hover, glow: st.glow },
                              { xs: ticks.map((t) => t.x) });
        ctx.setTransform(ratio, 0, 0, ratio, 0, 0);
        ctx.clearRect(0, 0, w, h);
      } else {
        ctx.setTransform(ratio, 0, 0, ratio, 0, 0);
        drawPlain(ctx, scene.nodes, scene.links, at, st.shown, colours, st.focus, st.hover, w, h, st.faint);
      }
      const loader = loaderRef.current;
      if (loader !== null) drawFaces(ctx, at, st.shown, nodes, loader, st.faint);
      const font = `${getComputedStyle(overlay).fontSize || "13px"} ${getComputedStyle(overlay).fontFamily}`;
      ctx.font = font;
      const measure = (text: string): number => ctx.measureText(text).width;
      const tickPlates = placeTicks(ticks.flatMap((t) => {
        const p = project(m.vp, [t.x, floorY, 0]);
        if (p.w <= 0) return [];
        return [{ x: (p.x * 0.5 + 0.5) * w, y: (0.5 - p.y * 0.5) * h, text: tickWords(t.t) }];
      }), w, h, measure);
      const wanted = [st.focus, st.hover, ...(st.focus >= 0 ? neighbours[st.focus] ?? [] : [])];
      const placed = placeLabels(at, st.shown, nodes.map((n) => n.label), wanted, LABELS, w, h, measure, tickPlates);
      drawLabels(ctx, placed, tickPlates, colours, font, st.focus);
    });
  };

  drawRef.current = draw;

  // The view that holds every thing shown (D509): the first one, and Home's.
  const whole = (w: number, h: number): GraphOrbit =>
    graphHome(extent, w / Math.max(h, 1),
              scene.nodes.filter((_, i) => shown[i]).map((n): [number, number, number] => [n.x, n.y, n.z]));

  // The canvases' size, the scene and the first view, once the element is laid out.
  useEffect(() => {
    const canvas = canvasRef.current;
    const overlay = overlayRef.current;
    if (canvas === null || overlay === null) return;
    const read = (name: string): string => getComputedStyle(canvas).getPropertyValue(name);
    coloursRef.current = graphColours(read);
    if (!plain) {
      try {
        sceneRef.current = new GraphScene(canvas, coloursRef.current);
        setFull(true);
      } catch {
        sceneRef.current = null;
        setFull(false);
      }
    }
    const fit = (): void => {
      const ratio = Math.min((window.devicePixelRatio || 1) * drawnZoom(canvas), 2);  // sharp where the page is zoomed
      const w = canvas.clientWidth;
      const h = canvas.clientHeight;
      sizeRef.current = [w, h, ratio];
      for (const c of [canvas, overlay]) {
        c.width = Math.round(w * ratio);
        c.height = Math.round(h * ratio);
      }
      if (orbitRef.current === null && w > 0 && h > 0) {
        orbitRef.current = whole(w, h);
      }
      draw();
    };
    fit();
    const observer = new ResizeObserver(fit);
    observer.observe(canvas);
    const lost = (): void => setProblem("The graph's drawing was lost; open the page again to draw it.");
    canvas.addEventListener("webglcontextlost", lost);
    return () => {
      canvas.removeEventListener("webglcontextlost", lost);
      observer.disconnect();
      sceneRef.current?.dispose();
      sceneRef.current = null;
      if (frameRef.current !== null) cancelAnimationFrame(frameRef.current);
    };
  }, [plain]);

  // A new body: the scene takes it, the view keeps its place unless nothing was drawn before. What the player chose
  // stays chosen by its id; a node gone lets it go, and the status line says the focus afresh (D366).
  useEffect(() => {
    sceneRef.current?.setData(scene.nodes, scene.links, extent);
    const [w, h] = sizeRef.current;
    if (orbitRef.current === null && w > 0 && h > 0) orbitRef.current = whole(w, h);
    if (focusId !== null) {
      if (focus < 0) setFocusId(null);
      setStatus(focus >= 0 ? describeNode(focus) : "");
    }
    if (detailId !== null && detail < 0) setDetailId(null);
    if (anchorAt !== null && anchor === null) setAnchorAt(null);
    if (framed !== null && !layout.chains.includes(framed)) setFramed(null);  // a chain gone lets go its framing
    draw();
  }, [scene]);
  useEffect(() => draw(), [focus, hover, shown, faint, glow, full]);
  // The lit step's row in view, as a step chosen in the graph brings its row (proposal 0021 §2.5).
  const rootRef = useRef<HTMLDivElement>(null);
  useEffect(() => {
    const id = focus >= 0 ? nodes[focus]?.id : undefined;
    if (id === undefined || nodes[focus]?.chain === undefined) return;
    const step = rootRef.current?.querySelector(`[data-step="${CSS.escape(id)}"]`);
    if (step instanceof HTMLElement && typeof step.scrollIntoView === "function") {
      step.scrollIntoView({ block: "nearest", inline: "nearest" });
    }
  }, [focus]);

  const move = (next: GraphOrbit): void => {
    orbitRef.current = clampGraphOrbit(next, extent);
    draw();
  };

  const describeNode = (i: number): string => {
    const n = nodes[i];
    if (n === undefined) return "";
    const kind = info.kinds[kindIndex.get(n.kind) ?? 0]?.name ?? n.kind;
    const links = neighbours[i]?.filter((j) => shown[j]).length ?? 0;
    return `${n.label}, ${kind}, ${playTime(n.t)} of play, ${links === 1 ? "1 link" : `${links} links`}`;
  };

  // The focus moves to a node, brought into view if it is off the screen (a jump, never a glide: invariant 14).
  const focusOn = (i: number, keepAnchor = false): void => {
    setFocus(i);
    if (!keepAnchor) setAnchor(null);
    setStatus(i >= 0 ? describeNode(i) : "");
    const p = atRef.current[i];
    const [w, h] = sizeRef.current;
    const o = orbitRef.current;
    const n = scene.nodes[i];
    if (p !== undefined && o !== null && n !== undefined &&
        (!p.front || p.x < w * 0.08 || p.x > w * 0.92 || p.y < h * 0.08 || p.y > h * 0.92)) {
      move({ ...o, target: [n.x, n.y, n.z] });
    }
  };

  // A chain framed: its shown steps fill the view at once (a jump, never a glide: invariant 14), its first lit unless
  // one of its steps is; the others fall back. Null lets the framing go.
  const frame = (id: string | null): void => {
    setFramed(id);
    const c = id === null ? -1 : layout.chains.indexOf(id);
    const s = c < 0 ? [] : (steps[c] ?? []).filter((i) => shown[i]);
    if (s.length === 0) return;
    if (!s.includes(focus)) focusOn(s[0]!);
    const o = orbitRef.current;
    const [w, h] = sizeRef.current;
    if (o !== null) {
      move(graphFit(o, s.map((i) => [scene.nodes[i]!.x, scene.nodes[i]!.y, scene.nodes[i]!.z]), w / Math.max(h, 1)));
    }
  };

  // A row's title is its stop (proposal 0021 §2.8): ← and → light its steps in turn, Enter frames the chain and, once
  // framed with one of its steps lit, opens that step; Escape lets the framing go.
  const onRowKey = (e: KeyboardEvent, id: string, s: number[]): void => {
    if (e.key === "ArrowLeft" || e.key === "ArrowRight") {
      if (s.length === 0) return;
      e.preventDefault();
      const at = s.indexOf(focus);
      const next = at < 0 ? (e.key === "ArrowRight" ? 0 : s.length - 1)
        : Math.min(s.length - 1, Math.max(0, at + (e.key === "ArrowRight" ? 1 : -1)));
      focusOn(s[next]!);
      return;
    }
    if (e.key === "Enter" && framed === id && s.includes(focus)) {
      e.preventDefault();
      open(focus);
      return;
    }
    if (e.key === "Escape" && (framed !== null || detail >= 0)) {
      e.preventDefault();
      e.stopPropagation();
      if (detail >= 0) setDetail(-1);  // the step's card first, then the framing, as the game's
      else frame(null);
    }
  };

  const open = (i: number): void => {
    const n = nodes[i];
    if (n === undefined) return;
    if (n.detail !== undefined && onOpenDetail !== undefined) {
      setDetail(-1);
      onOpenDetail(n.id, n.detail);  // its family's member, drawn by the page's blocks below the graph
      return;
    }
    setDetail(i);
  };

  const shownOrder = (): number[] => nodes.map((_, i) => i).filter((i) => shown[i]);

  const onKey = (e: KeyboardEvent): void => {
    const o = orbitRef.current;
    if (o === null) return;
    if (e.key === "ArrowLeft" || e.key === "ArrowRight") {
      const order = shownOrder();
      if (order.length === 0) return;
      e.preventDefault();
      const at = order.indexOf(focus);
      const next = at < 0 ? (e.key === "ArrowRight" ? order[0]! : order[order.length - 1]!)
        : order[Math.min(order.length - 1, Math.max(0, at + (e.key === "ArrowRight" ? 1 : -1)))]!;
      focusOn(next);
      return;
    }
    if ((e.key === "ArrowUp" || e.key === "ArrowDown") && focus >= 0) {
      e.preventDefault();
      const base = anchor?.node ?? focus;
      const list = (neighbours[base] ?? []).filter((j) => shown[j]);
      if (list.length === 0) {
        setStatus(`${nodes[focus]?.label ?? ""}: no links shown`);
        return;
      }
      const at = anchor === null ? (e.key === "ArrowDown" ? 0 : list.length - 1)
        : (anchor.at + (e.key === "ArrowDown" ? 1 : -1) + list.length) % list.length;
      setAnchor({ node: base, at });
      focusOn(list[at]!, true);
      return;
    }
    if (e.key === "Enter" && focus >= 0) {
      e.preventDefault();
      open(focus);
      return;
    }
    if (e.key === "Escape" && (detail >= 0 || focus >= 0 || framed !== null)) {
      e.preventDefault();
      e.stopPropagation();
      if (detail >= 0) setDetail(-1);
      else if (focus >= 0) focusOn(-1);
      else frame(null);
      return;
    }
    let next: GraphOrbit | null = null;
    switch (e.key) {
      case "+": case "=": next = zoomed(o, ZOOM); break;
      case "-": case "_": next = zoomed(o, 1 / ZOOM); break;
      case "q": case "Q": next = { ...o, yaw: o.yaw - TURN }; break;
      case "e": case "E": next = { ...o, yaw: o.yaw + TURN }; break;
      case "PageUp": next = { ...o, pitch: o.pitch + TURN }; break;
      case "PageDown": next = { ...o, pitch: o.pitch - TURN }; break;
      case "Home": {
        const [w, h] = sizeRef.current;
        next = whole(w, h);
        break;
      }
      default: return;
    }
    e.preventDefault();
    move(next);
  };

  // The pointer: a drag turns; with the wheel (D509), the right button or Shift held it pans; the wheel zooms; a click
  // chooses.
  const drag = useRef<{ id: number; x: number; y: number; pan: boolean; moved: number } | null>(null);
  const own = (e: PointerEvent): { x: number; y: number } => pointIn(e.currentTarget as HTMLCanvasElement, e);
  const onPointerDown = (e: PointerEvent): void => {
    if (e.button > 2) return;
    (e.currentTarget as HTMLCanvasElement).setPointerCapture(e.pointerId);
    drag.current = { id: e.pointerId, ...own(e), pan: e.button !== 0 || e.shiftKey, moved: 0 };
  };
  const onPointerMove = (e: PointerEvent): void => {
    const d = drag.current;
    const o = orbitRef.current;
    const p = own(e);
    if (d === null) {
      const i = pick(atRef.current, shown, p.x, p.y);
      if (i !== hover) setHover(i);
      return;
    }
    if (d.id !== e.pointerId || o === null) return;
    const dx = p.x - d.x;
    const dy = p.y - d.y;
    d.x = p.x;
    d.y = p.y;
    d.moved += Math.abs(dx) + Math.abs(dy);
    const [w, h] = sizeRef.current;
    move(d.pan ? panned(o, dx, dy, h) : turned(o, dx, dy, w));
  };
  const onPointerUp = (e: PointerEvent): void => {
    const d = drag.current;
    if (d?.id !== e.pointerId) return;
    drag.current = null;
    if (d.moved < 4 && e.type === "pointerup" && e.button === 0) {
      const p = own(e);
      const i = pick(atRef.current, shown, p.x, p.y);
      if (i >= 0) {
        focusOn(i);
        open(i);
      }
    }
  };
  useEffect(() => {
    const canvas = canvasRef.current;
    if (canvas === null) return;
    const wheel = (e: WheelEvent): void => {
      const o = orbitRef.current;
      if (o === null) return;
      e.preventDefault();
      move(zoomed(o, Math.exp(-e.deltaY * 0.0015)));
    };
    canvas.addEventListener("wheel", wheel, { passive: false });
    return () => canvas.removeEventListener("wheel", wheel);
  }, [layout]);

  const toggle = (id: string): void => {
    const next = new Set(hidden);
    if (next.has(id)) next.delete(id);
    else next.add(id);
    setHidden(next);
    if (focus >= 0 && next.has(nodes[focus]?.kind ?? "")) focusOn(-1);
  };

  // Each kind's count within the play-time range, shown or not: what the legend would add (what the space sent).
  const counts = info.kinds.map((k) => nodes.filter((n) => n.kind === k.id && n.t >= from && n.t <= to).length);
  const summary = info.kinds.flatMap((k, i) => (nodes.some((n) => n.kind === k.id) ? [`${counts[i]} ${k.name}`] : []))
    .join(", ");
  const d = nodes[detail];
  const title = info.name;
  void chosen;

  return (
    <div class="graph" role="group" aria-label={title} ref={rootRef}>
      {problem !== null && <p class="graph__problem">{problem}</p>}
      <div class="graph__stage">
        {/* Its stops are the game's menu's too (D362): the graph, each kind of the legend and the range's two ends, in
            the structure both views share (U6, D333). */}
        <canvas ref={canvasRef} class="graph__canvas" tabIndex={0} data-graph={info.id}
                data-focus={`graph:${info.id}`} data-focus-named=""
                aria-label={`${title}, a 3D graph: ${summary}`} aria-describedby={helpId}
                onKeyDown={onKey} onPointerDown={onPointerDown} onPointerMove={onPointerMove}
                onPointerUp={onPointerUp} onPointerCancel={onPointerUp}
                onPointerLeave={() => { if (drag.current === null) setHover(-1); }}
                onContextMenu={(e) => e.preventDefault()} onMouseDown={noAutoscroll} />
        <canvas ref={overlayRef} class="graph__overlay" aria-hidden="true" />
      </div>
      <div class="graph__bar">
        <button type="button" class="button" onClick={() => orbitRef.current && move(zoomed(orbitRef.current, ZOOM))}>
          Zoom in
        </button>
        <button type="button" class="button"
                onClick={() => orbitRef.current && move(zoomed(orbitRef.current, 1 / ZOOM))}>Zoom out</button>
        <button type="button" class="button"
                onClick={() => orbitRef.current && move({ ...orbitRef.current, yaw: orbitRef.current.yaw - TURN })}>
          Turn left
        </button>
        <button type="button" class="button"
                onClick={() => orbitRef.current && move({ ...orbitRef.current, yaw: orbitRef.current.yaw + TURN })}>
          Turn right
        </button>
        <button type="button" class="button" onClick={() => {
          const [w, h] = sizeRef.current;
          move(whole(w, h));
        }}>Whole graph</button>
        <span class="graph__status" role="status">{status}</span>
      </div>
      <p id={helpId} class="graph__help">
        Drag to turn the graph; drag with the mouse wheel, the right button or Shift held to move it any way; the wheel
        zooms. On the focused graph: ← and → go through its things in time, ↑ and ↓ along the links of the one chosen,
        Enter opens it, + and − zoom, Q and E turn, Page Up and Page Down tilt, Home shows it whole.
      </p>
      {rows.some(({ steps: s }) => s.some((i) => shown[i])) && (
        <div class="graph__chains" role="group" aria-label="Chains">
          {rows.map(({ chain, steps: all }) => {
            const s = all.filter((i) => shown[i]);
            if (s.length === 0) return null;
            const tone = ((kindIndex.get(chain.kind) ?? 0) % 6) + 1;
            return (
              <div key={chain.id} class={`graph__chain${framed === chain.id ? " graph__chain--framed" : ""}`}>
                <button type="button" class={`graph__chain-title graph__key--tone${tone}`}
                        aria-pressed={framed === chain.id} data-chain={chain.id}
                        data-focus={`graph-chain:${info.id}/${chain.id}`}
                        onClick={() => frame(framed === chain.id ? null : chain.id)}
                        onKeyDown={(e) => onRowKey(e, chain.id, s)}>
                  <span class="graph__swatch" aria-hidden="true" />
                  <span data-focus-label="">{chain.title}</span>
                  <span class="graph__count">{s.length === 1 ? "1 step" : `${s.length} steps`}</span>
                </button>
                <ol class="graph__steps" aria-label={`The steps of ${chain.title}`}>
                  {s.map((i) => {
                    const n = nodes[i]!;
                    const k = ((kindIndex.get(n.kind) ?? 0) % 6) + 1;
                    const lit = i === focus ? " graph__step--lit" : i === hover ? " graph__step--hover" : "";
                    return (
                      <li key={n.id}>
                        <button type="button" tabIndex={-1} class={`graph__step graph__key--tone${k}${lit}`}
                                data-step={n.id} aria-current={i === focus ? "true" : undefined}
                                onMouseEnter={() => setHover(i)} onMouseLeave={() => setHover(-1)}
                                onClick={() => { focusOn(i); open(i); }}>
                          <span class="graph__step-n">{all.indexOf(i) + 1}</span>
                          {(() => {
                            const picture = n.image !== undefined ? loaderRef.current?.get(n.image) ?? null : null;
                            return picture !== null ? <StepPicture image={picture} />
                              : <span class="graph__swatch" aria-hidden="true" />;
                          })()}
                          <span class="graph__step-label">{n.label}</span>
                        </button>
                      </li>
                    );
                  })}
                </ol>
              </div>
            );
          })}
        </div>
      )}
      <div class="graph__legend" role="group" aria-label="Shown in the graph">
        {info.kinds.map((k, i) => !nodes.some((n) => n.kind === k.id) ? null : (  // of a kind there is none of, no word
          <button type="button" key={k.id} class={`graph__key graph__key--tone${(i % 6) + 1}`}
                  aria-pressed={!hidden.has(k.id)} data-kind={k.id} data-focus={`graph-kind:${info.id}/${k.id}`}
                  onClick={() => toggle(k.id)}>
            <span class="graph__swatch" aria-hidden="true" /><span data-focus-label="">{k.name}</span>
            <span class="graph__count">{counts[i]}</span>
          </button>
        ))}
      </div>
      {layout.axis.length > 1 && (
        <div class="graph__range" role="group" aria-label={info.time}>
          <label class="graph__range-label" for={`${helpId}-from`}>From</label>
          <input id={`${helpId}-from`} type="range" class="graph__range-input" min={first} max={last} step={1}
                 value={from} aria-valuetext={`${playTime(from)} of play`}
                 data-focus={`graph-from:${info.id}`} data-focus-named="From"
                 onInput={(e) => {
                   const v = Math.min(Number((e.currentTarget as HTMLInputElement).value), to);
                   setRange([v <= first ? null : v, range[1]]);
                 }} />
          <label class="graph__range-label" for={`${helpId}-to`}>to</label>
          <input id={`${helpId}-to`} type="range" class="graph__range-input" min={first} max={last} step={1}
                 value={to} aria-valuetext={`${playTime(to)} of play`}
                 data-focus={`graph-to:${info.id}`} data-focus-named="To"
                 onInput={(e) => {
                   const v = Math.max(Number((e.currentTarget as HTMLInputElement).value), from);
                   setRange([range[0], v >= last ? null : v]);
                 }} />
          <span class="graph__range-words">{`${tickWords(from)} to ${playTime(to)} of play`}</span>
        </div>
      )}
      {d !== undefined && (
        <section class="graph__detail" aria-label={d.label}>
          <h3 class="graph__detail-title">{d.label}</h3>
          <p class="graph__detail-facts">
            {`${info.kinds[kindIndex.get(d.kind) ?? 0]?.name ?? d.kind} · ${playTime(d.t)} of play`}
          </p>
          {d.tip !== undefined && <p class="graph__detail-tip">{d.tip}</p>}
          {(neighbours[detail] ?? []).filter((j) => shown[j]).length > 0 && (
            <ul class="graph__detail-links">
              {(neighbours[detail] ?? []).filter((j) => shown[j]).map((j) => (
                <li key={nodes[j]!.id}>
                  <button type="button" class="link" onClick={() => { focusOn(j); setDetail(j); }}>
                    {nodes[j]!.label}
                  </button>
                  <span class="graph__detail-kind">{info.kinds[kindIndex.get(nodes[j]!.kind) ?? 0]?.name}</span>
                </li>
              ))}
            </ul>
          )}
          <button type="button" class="button" onClick={() => setDetail(-1)}>Close</button>
        </section>
      )}
    </div>
  );
}

/**
 * The nodes' pictures as their faces (1.31, D370; proposal 0021 §3.7): each a disc inside its body's rim, drawn far to
 * near over the scene, faint with the rest of a framed chain's others; a body smaller than 5 px keeps its glow alone,
 * and a face whose middle a nearer body covers is not drawn, so that a picture never shows through what is in front.
 */
function drawFaces(ctx: CanvasRenderingContext2D, at: readonly OnScreen[], shown: readonly boolean[],
                   nodes: readonly { image?: string }[], loader: PictureLoader,
                   faint: readonly boolean[] | undefined): void {
  const faces: number[] = [];
  nodes.forEach((n, i) => {
    const p = at[i];
    if (n.image !== undefined && p !== undefined && p.front && shown[i] !== false && p.r >= 5 &&
        loader.get(n.image) !== null) {
      faces.push(i);
    }
  });
  if (faces.length === 0) return;
  faces.sort((a, b) => at[b]!.depth - at[a]!.depth);
  for (const i of faces) {
    const p = at[i]!;
    const hidden = at.some((q, j) => j !== i && q.front && shown[j] !== false && q.depth < p.depth &&
                                     (q.x - p.x) ** 2 + (q.y - p.y) ** 2 < (q.r * 0.9) ** 2);
    if (!hidden) {
      drawFace(ctx, loader.get(nodes[i]!.image!)!, p.x, p.y, p.r * 0.78, faint?.[i] === true ? 0.35 : 1);
    }
  }
}

/** A row step's picture (proposal 0021 §3.7): a small square with rounded corners, painted from the loaded picture. */
function StepPicture({ image }: { image: HTMLImageElement }) {
  const ref = useRef<HTMLCanvasElement>(null);
  useEffect(() => {
    const canvas = ref.current;
    const ctx = canvas?.getContext("2d") ?? null;
    if (canvas === null || ctx === null) return;
    const ratio = Math.min(window.devicePixelRatio || 1, 2);
    const side = Math.round(canvas.clientWidth * ratio) || 48;
    canvas.width = side;
    canvas.height = side;
    const s = Math.min(image.naturalWidth, image.naturalHeight);
    if (s > 0) {
      ctx.drawImage(image, (image.naturalWidth - s) / 2, (image.naturalHeight - s) / 2, s, s, 0, 0, side, side);
    }
  }, [image]);
  return <canvas ref={ref} class="graph__step-picture" aria-hidden="true" />;
}
