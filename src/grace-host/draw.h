// The render path (draw.cpp), as hooks.cpp drives it from the detours. Each call runs on the thread of the detour that
// makes it (Present's: the game's present thread), never waits, and may throw (a failed Dear ImGui assertion, D121):
// hooks.cpp catches everything at the detour and turns the render path off for the session.
#pragma once

#include <windows.h>

#include <d3d12.h>
#include <dxgi1_4.h>

#include <cstdint>
#include <vector>

#include "grace/pictures/shown.h"
#include "grace/view/hdr.h"
#include "state.h"

namespace grace::host {

// What a failed Dear ImGui assertion throws (grace_imconfig.h, D121).
struct ImGuiAssertion {
  const char* expression;
  int line;
};

}  // namespace grace::host

namespace grace::host::draw {

// Binds the render path to a Direct3D 12 swap chain presenting to a window of this process. Takes over `device`'s
// reference; `swap_chain` is not owned: hooks.cpp unbinds before it ends (its tag, D118).
void bind(IDXGISwapChain3* swap_chain, ID3D12Device* device, const DXGI_SWAP_CHAIN_DESC1& desc, HWND window);

// The bound swap chain has ended: forget everything that pointed into it. The renderer itself stays, for the next.
void unbind() noexcept;

bool has_queue() noexcept;

// The device the bound swap chain's buffers name, borrowed (no reference), or null: to know its queue by, never to make
// anything with, which is the device the present queue names (D460).
ID3D12Device* device() noexcept;
// The device everything of GraceUI's is made with, its present queue's (D460), borrowed, or null before a frame has one.
// The presenting thread, within its frame.
ID3D12Device* own_device() noexcept;
struct Shown {
  ID3D12Device* device = nullptr;
  ID3D12CommandQueue* queue = nullptr;  // the one the game presents on, or null until it is found
  std::uint32_t width = 0;              // the back buffer's
  std::uint32_t height = 0;
};
void shown(Shown& out) noexcept;  // the presenting thread, after render()

// The bound swap chain's present queue, found as D116 says. Takes over `queue`'s reference.
void set_queue(ID3D12CommandQueue* queue, QueueMethod method) noexcept;

// ResizeBuffers or ResizeBuffers1 is about to replace the bound swap chain's buffers. Callable from any thread, before
// the original call: the render path then forgets every back buffer it knew (it holds no reference to any, D118) and
// reads the swap chain's new size, count and format before it draws again.
void mark_buffers_stale() noexcept;

// One frame, before the original Present: draws onto the current back buffer and executes it on the present queue if
// anything is to be drawn, and otherwise leaves the frame untouched.
void render();

// Turns the render path off for this session, with one log line; the game's frames pass through untouched from then,
// and so does every input, the menu key included (L4).
void turn_off(const char* why) noexcept;
// Whether the present thread composites GraceUI's frame in HDR now (D321), for the menu's backdrop (D26). Any thread.
bool hdr_now() noexcept;

// GraceUI's own thread, when woken: bakes the shared atlas if warm-up has asked for it (D117, D139 as amended).
void serve_bake() noexcept;

// GraceUI's own thread, when woken: tells the player, once each, of the mods whose on_present callbacks the present
// thread suspended (D259), and keeps their ids for the session.
void serve_present() noexcept;

// Whether this thread is inside a mod's on_present callback now (D259).
bool in_present_callback() noexcept;

// ---- GraceUI's map textures (D301, D304), handed over from GraceUI's own thread. A slot's texture id is
// kMapTextureBase plus its number, drawn once its offer has been copied, its earlier one until then.
inline constexpr std::uint32_t kMapTextures = 3;
inline constexpr std::uint64_t kMapTextureBase = 0x4D41500000000000ull;  // "MAP", far from mods' ids and the atlas's
// After the maps' slots, one more on the same path: the batch of a graph's pictures (G47, D371), its texture id
// kMapTextureBase plus kPictureSlot, its copies counted apart from the maps'.
inline constexpr std::uint32_t kPictureSlot = kMapTextures;
// Then the kept pictures mods show in their own panels (show_picture, D434), a slot for each mod that does, on the same
// path, each drawn only while it is the slot's wanted one (want_picture).
inline constexpr std::uint32_t kPanelSlot = kMapTextures + 1;
// Then the sheets of pictures of the mods' lists (sheets.h, D524), two slots for each mod that has one, drawn as the
// kept pictures are: only while wanted.
inline constexpr std::uint32_t kSheetSlot = kPanelSlot + grace::pictures::kShownSlots;
inline constexpr std::uint32_t kSheetSlots = 4;
inline constexpr std::uint32_t kTextureSlots = kSheetSlot + kSheetSlots;
// Hands slot `slot` a composed texture, RGBA8 `width` × `height`, taking `pixels` (left empty): false, with nothing
// taken, while the slot's last offer has not been copied and freed yet (offer it again later).
bool offer_map(std::uint32_t slot, std::vector<std::uint8_t>& pixels, std::uint32_t width, std::uint32_t height,
               std::uint32_t serial) noexcept;
// The serial of the offer slot `slot` draws now: 0 if none, or if its texture went with the device (compose again).
std::uint32_t map_drawable(std::uint32_t slot) noexcept;
// The serial of slot `slot`'s last offer that could not be made on the GPU, which is never drawn: 0 for none.
std::uint32_t map_failed(std::uint32_t slot) noexcept;
// A panel picture's slot (kPanelSlot and after) draws the offer of serial `serial` alone; 0, nothing: any other is let
// go of at the next frame. From any thread; the present thread reads it.
void want_picture(std::uint32_t slot, std::uint32_t serial) noexcept;
// GraceUI's own thread, when woken: makes and fills the textures of the offers the present thread has lent the game's
// device for (D525).
void make_maps() noexcept;
// Frees what is left of the offers the present thread is done with; GraceUI's thread calls it at each serve.
void reclaim_maps() noexcept;
// The map slots drawable now (the test build's), the picture batch's apart.
std::uint32_t maps_drawn() noexcept;
// The HDR path drawn now, the display's colour space, the game's picture's as the game says it, and the paper white
// composited at (D321, D463): for GraceUI › Compatibility (D472) and the test build.
struct HdrState {
  grace::view::HdrPath path;
  grace::view::DisplaySpace display;
  grace::view::GameSpace game;
  float paper_white;
};
HdrState hdr_state() noexcept;
// The bound swap chain's DXGI_FORMAT, 0 before a bind (the test build's, D322).
std::uint32_t buffer_format_now() noexcept;

#if defined(GRACEUI_TEST_EXPORTS)
// The render path turns itself off at the next frame, as a fault would turn it off (the harness's last checks).
void test_turn_off() noexcept;
#endif

}  // namespace grace::host::draw
