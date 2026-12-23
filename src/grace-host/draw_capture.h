// draw_capture.h: a mod's pictures (proposal 0021 §3, D369). A mod asks for a capture of the game's frame, or a crop of
// it; GraceUI's thread makes the objects it takes, the present thread records the copy, the scaling pass and the
// readback into a list of the capture's own before GraceUI's frame draws, so that no menu, panel or notice is in it,
// and GraceUI's thread reads the pixels back once its fence has passed, writes the JPEG and the thumbnail to
// Game\GraceUI\user\pictures\<mod id>\ and tells the mod. The present thread records commands and a fence value and
// waits for nothing (invariant 10); nothing is made on it, and nothing is held between captures.
#pragma once

#include <d3d12.h>
#include <dxgi1_4.h>

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "grace/pictures/image.h"
#include "grace/pictures/pictures.h"
#include "grace/pictures/shown.h"
#include "graceui.h"

namespace grace::host::capture {

// ---- A mod's threads (the ABI's slots).

// capture: GRACEUI_OK with a ticket; GRACEUI_BUSY (three of the mod's captures waiting, in flight or not yet told);
// GRACEUI_REFUSED (a key or a crop that is not valid, or the mod's store full). `owner` is the mod's number, `id` its
// id. Its end comes to the mod's poll as GRACEUI_EVENT_CAPTURED.
// `panel`: kept for the mod's own panels too (GRACEUI_CAPTURE_PANEL, ABI 1.23, D434).
GraceUiStatus ask(GraceUiConsumer consumer, std::uint32_t owner, const char* id, std::string_view key,
                  const grace::pictures::Crop* crop, bool panel, std::uint64_t& ticket) noexcept;
// capture with GRACEUI_CAPTURE_BYTES (ABI 1.18, D373): as ask, but no key, never kept or counted in the store, its
// longer side `side` (64 to 2,048); its JPEG held for take_bytes from its end, 10 s at most.
GraceUiStatus ask_bytes(GraceUiConsumer consumer, std::uint32_t owner, const char* id, std::uint32_t side,
                        const grace::pictures::Crop* crop, std::uint64_t& ticket) noexcept;
// take_capture: the bytes capture's JPEG into `buffer`, `length` its size, and let go (GRACEUI_OK); GRACEUI_FULL with
// `length` and kept, for a buffer too small; GRACEUI_REFUSED for a ticket not the mod's or not held. `id` the mod's.
GraceUiStatus take_bytes(GraceUiConsumer consumer, const char* id, std::uint64_t ticket, std::uint8_t* buffer,
                         std::uint64_t capacity, std::uint64_t& length) noexcept;
// The pictures the mod `id` has taken as bytes this session (the Mods page's count, D373).
std::uint64_t bytes_read(std::string_view id) noexcept;
// forget_pictures: the mod's pictures under `prefix` deleted, at once; its waiting captures under it dropped and told
// GRACEUI_CAPTURE_FAILED, and one in flight under it not kept.
GraceUiStatus forget(GraceUiConsumer consumer, std::uint32_t owner, const char* id, std::string_view prefix) noexcept;

struct Result {
  std::uint64_t ticket = 0;
  std::uint32_t status = 0;  // GRACEUI_CAPTURE_*
  std::uint32_t width = 0;
  std::uint32_t height = 0;
  std::uint64_t bytes = 0;   // a bytes capture's JPEG's length, held for take_bytes (ABI 1.18, D373)
};
// The mod's next capture's end, for its poll: false if none is waiting.
bool take(GraceUiConsumer consumer, std::uint32_t owner, Result& out) noexcept;
// ---- show_picture (ABI 1.23, D434): one of the mod's kept pictures, `side` pixels on its longer side at most, in the
// mod's texture slot, read and handed over by GraceUI's thread. An empty key shows none. GRACEUI_OK with the texture's
// id, the same for as long as the mod is connected (0 for a mod that shows none and never did); _REFUSED (a key that is
// not valid); _FULL (every slot is another mod's).
GraceUiStatus show(GraceUiConsumer consumer, const char* id, std::string_view key, std::uint32_t side,
                   std::uint64_t& texture) noexcept;
// The mod's slot's texture id, for its draw lists' check: 0 for none.
std::uint64_t shown_texture(GraceUiConsumer consumer) noexcept;
// What the mod is to be told of its picture next, for its poll: false for nothing.
bool take_shown(GraceUiConsumer consumer, grace::pictures::ShownEvent& out) noexcept;

// The mod has gone: its waiting captures are dropped, one in flight is not kept, and nothing is told.
void forget_mod(GraceUiConsumer consumer, std::uint32_t owner) noexcept;

// ---- The Pictures switch on the Mods page (§3.6): a mod whose pictures the player turned off is told
// GRACEUI_CAPTURE_OFF and its pictures are not shown, though kept. Kept between sessions in GraceUI's settings.

bool off(std::string_view id) noexcept;
bool set_off(std::string_view id, bool off) noexcept;  // false when the set is full (GRACEUI_MODS_MAX x 4 ids)
std::vector<std::string> off_ids();
std::size_t restore_off(const std::vector<std::string>& ids);
std::uint64_t off_revision() noexcept;
// Whether the mod `id` has asked for a capture this session: the Mods page shows its switch then, or while it is off.
bool asked(std::string_view id) noexcept;
// What the mod `id` keeps in GraceUI's store, as far as GraceUI has read it: its pictures and their bytes.
void kept(std::string_view id, std::uint64_t& count, std::uint64_t& bytes) noexcept;

// ---- The browser view's picture route (D370), on the server's worker: the JPEG the mod `id` keeps under `key`, at
// most 1 MiB, into `out`; false for none (no such picture, a bad name, or the player turned the mod's pictures off).
// Read with delete sharing, so that a forget or a new picture under the key meanwhile is never refused.
bool read_picture(std::string_view id, std::string_view key, std::string& out) noexcept;

// ---- The menu's batch of a graph's pictures (G47, D371), on GraceUI's thread. Each key's stamp as the mod `id`'s store
// holds it (0 for none, or every one while the player has turned its pictures off), its store read at its first use;
// a stamp moves at each new picture under its key, so that the batch is composed again only when one has changed.
std::vector<std::uint64_t> stamps(std::string_view id, const std::vector<std::string>& keys);
// The thumbnail the mod `id` keeps under `key`, read whole and checked: false for none (no such picture, a file not
// whole, or the mod's pictures turned off). Read with delete sharing, as read_picture reads.
bool read_thumb(std::string_view id, std::string_view key, grace::pictures::Image& out) noexcept;
// ---- The present thread: whether a capture waits on a frame (a cheap check, each frame); then, before GraceUI's frame
// is built, with the bound swap chain's current back buffer, its format and size, the present queue, and how its texels
// are read. Never waits; makes nothing.
bool wanted() noexcept;
void record(ID3D12Device* device, ID3D12CommandQueue* queue, ID3D12Resource* buffer, DXGI_FORMAT format,
            std::uint32_t width, std::uint32_t height, grace::pictures::Source source, float factor) noexcept;

// ---- GraceUI's thread.
void serve() noexcept;
// Whether a capture is under way: GraceUI's thread then wakes every 16 ms to follow it.
bool busy() noexcept;

#if defined(GRACEUI_TEST_EXPORTS)
// The test build's counts: captures taken (fence passed and written), missed (the frame changed), overlaid and failed.
struct Counts {
  std::uint32_t taken = 0;
  std::uint32_t missed = 0;
  std::uint32_t overlaid = 0;
  std::uint32_t failed = 0;
};
Counts counts() noexcept;
#endif

}  // namespace grace::host::capture
