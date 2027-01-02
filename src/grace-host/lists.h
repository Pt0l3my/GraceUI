// lists.h: the lists GraceUI draws on the mods' own panels (ABI 1.27, D520; G54). A mod gives one of its panels a list
// as JSON; grace-view's ListView reads it, lays it out and moves its focus, pure; here it is given its panel, its size,
// its faces and the holder's input. GraceUI's own thread does all of it: the present thread draws the panel's newest
// list as any panel's (standing in the world or lying on the display), and knows nothing of this.
//
// While a panel with a list holds input, the holder's events come to GraceUI and not to the mod: a mailbox of the
// holder mail's own (kOwner) takes them, and what the player chose, with the holder's end, goes to the mod's poll.
#pragma once

#include <cstdint>
#include <string>
#include <string_view>

#include "grace/abi/panels.h"
#include "grace/input/holder_mail.h"
#include "graceui.h"

namespace grace::host::lists {

// The holder mail's number for a holder whose panel has a list: past every mod's.
inline constexpr std::uint16_t kOwner = 63;

// ---- Mods' threads (surfaces.cpp).

// Panel `panel` of slot `index`, the mod's, shows the list `json` from now, in place of the one it had. False with why.
bool give(GraceUiConsumer consumer, std::uint32_t owner, std::uint32_t index, std::uint64_t panel, std::string_view json,
          std::string& why);
void take_away(std::uint32_t index, std::uint64_t panel) noexcept;
// The mod is gone, and its lists and what was waiting for its poll with it.
void forget(GraceUiConsumer consumer, std::uint32_t owner) noexcept;
// Holder `generation` is the mod's, on a panel with a list: its input is GraceUI's from now, and `told` whether its mod
// asked for its holder's events. Granted, granted again (the same holder, perhaps on another panel), or given a list
// while it held.
void granted(GraceUiConsumer consumer, std::uint32_t owner, std::uint32_t index, std::uint64_t panel,
             std::uint32_t generation, bool told);
// Holder `generation` is on a panel with no list now (another of its mod's, or the list was taken away): its input is no
// longer the lists'. Answers whether it was, and its mod asked for its events, which are to go to the mod again.
bool let_go(std::uint32_t generation);
// Holder `generation` was just granted, and nothing of it has been told yet: a list's holder before it, which GraceUI's
// thread may not have seen the end of, is told its end now, so that it comes before the new one's first events (D534).
void superseded(std::uint32_t generation);
// Of which holder what waits here next for the mod's poll is, none for nothing: its other holders' events go before or
// after it by their number, and those of the same holder, for a list beside it (D549), by when they came.
grace::input::Before waiting_of(GraceUiConsumer consumer, std::uint32_t owner) noexcept;
// What waits for the mod's poll, written to `out`: GRACEUI_OK with an event, or GRACEUI_FULL with frame_length for a
// buffer too small, and it waits on. False if nothing waits.
bool take(GraceUiConsumer consumer, std::uint32_t owner, GraceUiEvent& out, GraceUiStatus& status) noexcept;

// ---- The pointer alone (D549): while another panel of the mod's holds input with the mouse, its list on `panel` takes
// the pointer where it points at it; 0 for none. Until the mod says another, or the list is gone.
void point_at(std::uint32_t owner, std::uint64_t panel) noexcept;
// The window's thread: whether any mod named one; and a pointer's event of the holder's, in the back buffer's pixels.
// True if it was the list's, and is none of the holder's. It never waits.
bool any_pointed() noexcept;
bool pointer_took(const grace::input::Mail& mail) noexcept;

// ---- Any thread. A sheet was given: the lists are served from now, list or not.
void wanted() noexcept;
bool has_list(std::uint32_t index, std::uint64_t panel) noexcept;

// ---- GraceUI's own thread, at each wake.
void serve() noexcept;
// How soon it wants to be woken again by itself, in ms: while a list has the pad (its sticks, a held direction); 0 for
// not at all.
std::uint32_t wait_ms() noexcept;

#if defined(GRACEUI_TEST_EXPORTS)
struct TestView {
  std::uint32_t list = 0;   // 1: the panel has a list, laid out
  std::uint32_t held = 0;   // 1: it holds input; 2: the pointer alone is its (D549)
  float width = 0;
  float height = 0;
  float scroll = 0;
  std::uint32_t layouts = 0;  // times it was laid out
  char focused[96] = {};
  char under[96] = {};
};
bool test_view(std::uint32_t index, std::uint64_t panel, TestView& out) noexcept;
// Where row or tab `id` was last laid out, in the panel's pixels (x, y, w, h).
bool test_box(std::uint32_t index, std::uint64_t panel, const char* id, float (&out)[4]) noexcept;
#endif

}  // namespace grace::host::lists
