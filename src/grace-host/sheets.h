// sheets.h: the sheets of pictures the mods give for their lists (ABI 1.28, D524; G55): a merchant's goods as pictures.
// One at a time for a mod, for as many mods as kMods. Two texture slots for each, in turn, on the path of the map's and
// the portrait's (draw.h): the sheet drawn stays until the next one is on the GPU and the lists are laid out with it, so
// that no cell ever shows a picture of the other. A sheet's pixels are kept in memory while it is shown, to be given to
// the GPU again after a device change, and nowhere else: never on the disk, in a log or in a report.
#pragma once

#include <cstdint>
#include <vector>

#include "grace/view/list_view.h"
#include "graceui.h"

namespace grace::host::sheets {

inline constexpr std::uint32_t kMods = 2;

// ---- Mods' threads. A sheet in place of the mod's last: GRACEUI_OK, or _FULL while kMods others have one. `pixels` are
// RGBA, width by height, checked by the caller.
GraceUiStatus give(GraceUiConsumer consumer, const grace::view::ListPictures& made, std::vector<std::uint8_t>&& pixels);
void take_away(GraceUiConsumer consumer) noexcept;

// ---- GraceUI's own thread: before the lists are laid out, and after.
void serve() noexcept;
grace::view::ListPictures shown(GraceUiConsumer consumer) noexcept;  // the sheet to draw now; its texture 0 for none
void laid_out() noexcept;

}  // namespace grace::host::sheets
