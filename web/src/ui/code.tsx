// SPDX-License-Identifier: MIT
// code.tsx: code in the mono face, a document's code block or a report preview's code field (D251). Its line breaks
// are kept, and each line wraps to the block with what follows a break drawn a little in, so that a wrapped line never
// passes for a line of its own (D332), as grace-view draws it in game. A tab keeps its stop of four.
import type { JSX } from "preact";

export function CodeBlock({ text }: { text: string }): JSX.Element {
  // A block a line, its line break kept inside it: copied and read as the text itself, and drawn no taller.
  const lines = text.split("\n");
  return (
    <pre class="doc__code">
      <code>{lines.map((line, i) => (
        <span class="doc__code-line" key={i}>{i < lines.length - 1 ? line + "\n" : line}</span>
      ))}</code>
    </pre>
  );
}
