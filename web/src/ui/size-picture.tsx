// The small picture under a slider of what size its number gives (protocol 1.45, D543), as the in-game menu draws it
// (src/grace-view/size_picture.cpp, whose numbers these are): a person with a screen beside them, or the display with a
// box at its foot, as large as the value says, and the default's size in a faint edge. It says nothing the slider's own
// value doesn't, so it is hidden from a screen reader.
import type { SettingPreview } from "../protocol.ts";

const GROUND = 106;
const PERSON = 40;
const WIDE = 176;
const HIGH = 99;

interface Box { x: number; y: number; w: number; h: number }

/** Where the screen or the box lies at `share` of its default's size. */
export function sizeBox(what: SettingPreview, share: number): Box {
  if (what === "beside") {
    const side = 40 * share;
    const middle = Math.max(PERSON * 0.83, side / 2 + 4);
    return { x: 52, y: GROUND - middle - side / 2, w: side, h: side };
  }
  const w = Math.min(WIDE - 8, 72 * share);
  const h = Math.min(HIGH - 8, 22 * share);
  return { x: 4 + (WIDE - w) / 2, y: 6 + HIGH - 5 - h, w, h };
}

function Panel({ at, rows }: { at: Box; rows: number }) {
  const inset = Math.max(1, at.w * 0.1);
  const line = Math.max(1, at.h * (rows > 1 ? 0.05 : 0.1));
  return (
    <>
      <rect class="size-picture__panel" x={at.x + 0.5} y={at.y + 0.5} width={at.w - 1} height={at.h - 1} rx="2" />
      {rows > 1 ? (
        <>
          <rect class="size-picture__title" x={at.x + inset} y={at.y + at.h * 0.13} width={at.w * 0.5} height={line} />
          {Array.from({ length: rows }, (_, i) => (
            <rect key={i} class="size-picture__line" x={at.x + inset} y={at.y + at.h * (0.36 + 0.18 * i)}
                  width={at.w - 2 * inset} height={line} />
          ))}
        </>
      ) : (
        <rect class="size-picture__line" x={at.x + inset} y={at.y + (at.h - line) / 2} width={at.w * 0.55} height={line} />
      )}
    </>
  );
}

export function SizePicture({ what, value, whole }: { what: SettingPreview; value: number; whole: number }) {
  const share = Math.min(Math.max(whole > 0 ? value / whole : 1, 0.1), 2.5);
  const now = sizeBox(what, share);
  const own = sizeBox(what, 1);
  return (
    <svg class="size-picture" viewBox="0 0 184 112" width="184" height="112" aria-hidden="true" data-share={share.toFixed(2)}>
      {what === "beside" ? (
        <>
          <rect class="size-picture__edge" x="4" y={GROUND} width="176" height="1" />
          <circle class="size-picture__person" cx="29.5" cy={GROUND - PERSON + 5.5} r="5.5" />
          <rect class="size-picture__person" x="21" y={GROUND - PERSON + 13} width="17" height={PERSON - 13} rx="5" />
          <Panel at={now} rows={3} />
        </>
      ) : (
        <>
          <rect class="size-picture__display" x="4.5" y="6.5" width={WIDE - 1} height={HIGH - 1} rx="3" />
          <Panel at={now} rows={1} />
        </>
      )}
      {Math.abs(share - 1) > 0.01 && (
        <rect class="size-picture__own" x={own.x + 0.5} y={own.y + 0.5} width={own.w - 1} height={own.h - 1} rx="2" />
      )}
    </svg>
  );
}
