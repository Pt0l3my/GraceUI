// standing.h: the mods' panels that stand in the game's world (ABI 1.27, D519; G54). A mod says once a frame where its
// panel stands and through what camera it is seen; grace-draw's world.h does the geometry, pure, and places.h keeps what
// was said and where each was last drawn. Here is the rest: the room each standing panel is drawn in, made on GraceUI's
// own thread, the present thread's drawing, and the way between the display's pixels and the panel's for the holder's
// pointer, its caret and its start.
//
// Threads: the mods' write a place and wait for nothing; the present thread draws, waits for nothing and allocates
// nothing (invariant 10); any thread asks where a panel was last drawn.
#pragma once

#include <cstdint>

#include "grace/abi/drawlist.h"
#include "grace/abi/panels.h"
#include "grace/draw/world.h"

namespace grace::host::standing {

// ---- Mods' threads (surfaces.cpp).
void place(std::uint32_t index, std::uint64_t panel, const grace::draw::WorldPlace& at, std::uint64_t frame) noexcept;
void lift(std::uint32_t index, std::uint64_t panel) noexcept;

// ---- Any thread.
// Whether `panel`, of slot `index`, stands in the world now, seen or not.
bool stands(std::uint32_t index, std::uint64_t panel) noexcept;
// Which size of letters its list is to be laid out in, as large as it was last drawn: one of grace-draw's kLetters
// (D544). A list of GraceUI's own hears of another by hooks::wake.
int letters(std::uint32_t index, std::uint64_t panel) noexcept;
// Whether it could be seen now, `width` by `height`, on a display of this size: its place is not stale, the person is
// before the camera, and the camera sees its face (request_input: a view that can't be seen holds no input). `kept_in`:
// as it slides into the picture once it is in use (D539).
bool can_be_seen(std::uint32_t index, std::uint64_t panel, float width, float height, float display_width,
                 float display_height, bool kept_in) noexcept;
// The panel's own point under one of the display's pixels, as it was last drawn; -1, -1 with false where it was not, or
// where the display's point lies past the screen's plane.
bool to_panel(std::uint32_t index, std::uint64_t panel, float display_x, float display_y, float& x, float& y) noexcept;
// And back. False, with nothing written, if it was not drawn or the point lies behind the camera.
bool to_display(std::uint32_t index, std::uint64_t panel, float x, float y, float& display_x,
                float& display_y) noexcept;

// ---- GraceUI's own thread: the room a panel's first place asked for.
void serve() noexcept;

// ---- The present thread (draw.cpp).
// Slot `index`'s panel as it stands in this frame, `seconds` after the last: false if nothing of it is to be drawn
// (stale, behind the camera, seen from behind, its room not yet made). Notes for the other threads what it answers.
bool stand(std::uint32_t index, const grace::abi::PanelView& view, float display_width, float display_height,
           float seconds, grace::draw::WorldScreen& screen) noexcept;
// Its list, given in its own pixels, on `screen`, in the display's: null if it is more than the room, said once in the
// log.
grace::abi::DrawListData* on_screen(std::uint32_t index, const grace::abi::DrawListData& flat,
                                    const grace::draw::WorldScreen& screen, float display_width,
                                    float display_height) noexcept;
// After a frame's panels: a holder whose panel stands and has not been seen for kUnseenMs ends (invariant 7's one
// routine), so that nobody is left holding the game's keys for a screen they can't see.
inline constexpr std::int64_t kUnseenMs = 2000;
void watch_holder() noexcept;

#if defined(GRACEUI_TEST_EXPORTS)
struct TestView {
  std::uint32_t stands = 0;
  std::uint32_t visible = 0;   // drawn in the last frame
  float alpha = 0;
  float angle = 0;             // between its face and the camera, in radians
  float drawn_at = 0;          // the display's pixels to one of its own
  std::uint32_t letters = 0;   // the size its list's letters are to be
  float corners[8] = {};       // the display's x and y of its top left, top right, bottom left and bottom right
  float width = 0;             // the panel's own size
  float height = 0;
};
bool test_view(std::uint32_t index, std::uint64_t panel, TestView& out) noexcept;
#endif

}  // namespace grace::host::standing
