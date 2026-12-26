// browser.h: the menu's Open in browser (D492, §7.2 item 14): the browser view's own address given to Windows, which opens
// it in the player's browser. That address and no other, on the player's press alone.
#pragma once

namespace grace::host::browser {

// GraceUI's thread, at the press: asked for on a thread of its own, since Windows may take its time, and so may a browser
// that starts. A press while one is still being opened does nothing. A line in the log says how it went, without the
// address (PV3); if Windows could not, a notice says so.
void open() noexcept;

}  // namespace grace::host::browser
