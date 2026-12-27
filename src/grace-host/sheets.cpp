// sheets.cpp: the sheets of pictures the mods give for their lists (sheets.h).
#include "sheets.h"

#include <array>
#include <cstddef>
#include <mutex>
#include <optional>
#include <utility>

#include "draw.h"
#include "hooks.h"
#include "lists.h"
#include "log.h"

namespace grace::host::sheets {
namespace {

using grace::view::ListPictures;

struct Sheet {
  ListPictures made;
  std::vector<std::uint8_t> pixels;
  std::uint32_t serial = 0;  // of its offer to the present thread; 0 until then
  std::uint32_t side = 0;    // which of the mod's two texture slots
};

struct Mod {
  GraceUiConsumer consumer = 0;
  std::optional<Sheet> given;   // not yet offered
  std::optional<Sheet> coming;  // offered, on its way to the GPU
  std::optional<Sheet> drawn;
  std::array<bool, 2> old{};    // a slot whose sheet no list is laid out with any more, once they have been laid out
};

struct All {
  std::mutex lock;  // the mods' threads and GraceUI's: never the present thread's
  std::array<Mod, kMods> mods;
  std::uint32_t serial = 0;
};

All& all() {
  static All* const a = new All();  // never freed: GraceUI never unloads
  return *a;
}

std::uint32_t slot_of(std::size_t mod, std::uint32_t side) noexcept {
  return draw::kSheetSlot + 2 * static_cast<std::uint32_t>(mod) + side;
}

void let_go(Mod& m, std::uint32_t side) noexcept { m.old[side] = true; }

void serve_one(All& a, std::size_t index) {
  Mod& m = a.mods[index];
  if (m.coming) {
    const std::uint32_t slot = slot_of(index, m.coming->side);
    if (draw::map_drawable(slot) == m.coming->serial) {
      if (m.drawn) {
        let_go(m, m.drawn->side);
      }
      m.coming->made.texture = draw::kMapTextureBase + slot;
      m.drawn = std::move(m.coming);
      m.coming.reset();
    } else if (draw::map_failed(slot) == m.coming->serial) {
      log_line("a list's sheet of pictures could not be made on the GPU: its cells show their names");
      let_go(m, m.coming->side);
      m.coming.reset();
    }
  } else if (m.drawn && draw::map_drawable(slot_of(index, m.drawn->side)) != m.drawn->serial && !m.given) {
    m.given = std::move(m.drawn);  // it went with the device: given to the next one
    m.given->serial = 0;
    m.drawn.reset();
  }
  if (!m.given || m.coming) {
    return;
  }
  const std::uint32_t side = m.drawn ? 1 - m.drawn->side : 0;
  const std::uint32_t slot = slot_of(index, side);
  std::vector<std::uint8_t> copy(m.given->pixels);
  std::uint32_t serial = a.serial + 1;
  serial = serial == 0 ? 1 : serial;
  draw::want_picture(slot, serial);
  if (!draw::offer_map(slot, copy, m.given->made.width, m.given->made.height, serial)) {
    return;  // the slot's last offer is on its way still: at the next wake
  }
  a.serial = serial;
  m.old[side] = false;
  m.given->serial = serial;
  m.given->side = side;
  m.coming = std::move(m.given);
  m.given.reset();
}

}  // namespace

GraceUiStatus give(GraceUiConsumer consumer, const ListPictures& made, std::vector<std::uint8_t>&& pixels) {
  All& a = all();
  {
    const std::lock_guard<std::mutex> guard(a.lock);
    Mod* mine = nullptr;
    for (Mod& m : a.mods) {
      if (m.consumer == consumer) {
        mine = &m;
        break;
      }
      mine = mine == nullptr && m.consumer == 0 && !m.old[0] && !m.old[1] ? &m : mine;
    }
    if (mine == nullptr) {
      return GRACEUI_FULL;
    }
    mine->consumer = consumer;
    mine->given = Sheet{made, std::move(pixels), 0, 0};
    mine->given->made.texture = 0;
  }
  lists::wanted();
  hooks::wake();
  return GRACEUI_OK;
}

void take_away(GraceUiConsumer consumer) noexcept {
  All& a = all();
  {
    const std::lock_guard<std::mutex> guard(a.lock);
    for (Mod& m : a.mods) {
      if (m.consumer != consumer) {
        continue;
      }
      for (const std::optional<Sheet>* one : {&m.coming, &m.drawn}) {
        if (*one) {
          let_go(m, (*one)->side);
        }
      }
      m.consumer = 0;
      m.given.reset();
      m.coming.reset();
      m.drawn.reset();
    }
  }
  hooks::wake();
}

void serve() noexcept {
  All& a = all();
  const std::lock_guard<std::mutex> guard(a.lock);
  bool any = false;
  for (const Mod& m : a.mods) {
    any = any || m.consumer != 0;
  }
  if (!any) {
    return;
  }
  draw::reclaim_maps();
  for (std::size_t i = 0; i < a.mods.size(); ++i) {
    try {
      serve_one(a, i);
    } catch (...) {
      a.mods[i].given.reset();  // no memory for it: its cells show their names
      log_line("no room for a list's sheet of pictures: its cells show their names");
    }
  }
}

ListPictures shown(GraceUiConsumer consumer) noexcept {
  All& a = all();
  const std::lock_guard<std::mutex> guard(a.lock);
  for (const Mod& m : a.mods) {
    if (m.consumer == consumer && consumer != 0 && m.drawn) {
      return m.drawn->made;
    }
  }
  return {};
}

void laid_out() noexcept {
  All& a = all();
  const std::lock_guard<std::mutex> guard(a.lock);
  for (std::size_t i = 0; i < a.mods.size(); ++i) {
    for (std::uint32_t side = 0; side < 2; ++side) {
      if (a.mods[i].old[side]) {
        a.mods[i].old[side] = false;
        draw::want_picture(slot_of(i, side), 0);
      }
    }
  }
}

}  // namespace grace::host::sheets
