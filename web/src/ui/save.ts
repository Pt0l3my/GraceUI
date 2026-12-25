// SPDX-License-Identifier: MIT
// save.ts: a file handed to the browser to save, as any download of its own: a report's shared text (D263), and a file
// a space gave with a command's answer (D464). Nothing is opened or shown, and the page keeps no copy.
import type { GivenFile } from "../transport/transport.ts";

export function saveFile({ name, blob }: GivenFile): void {
  const url = URL.createObjectURL(blob);
  const link = document.createElement("a");
  link.href = url;
  link.download = name;
  document.body.append(link);
  link.click();
  link.remove();
  setTimeout(() => URL.revokeObjectURL(url), 1000);
}
