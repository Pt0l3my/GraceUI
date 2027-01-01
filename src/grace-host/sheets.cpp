// sheets.cpp: the sheets of pictures the mods give for their lists (sheets.h).
#include "sheets.h"

#include <windows.h>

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

// A frame under way may still draw the list before the newest, and its pictures: they go this much later.
constexpr std::uint64_t kLetGoMs = 100;

struct Sheet {
  ListPictures made;
  std::vector<std::uint8_t> pixels;  // until it is offered
  std::uint64_t number = 0;  // counted up at each that is given
  bool whole = false;        // its copies are beside it, or never will be (D545)
  std::uint32_t serial = 0;  // of its offer to the present thread; 0 until then
  std::uint32_t side = 0;    // which of the mod's two texture slots
};

struct Mod {
  GraceUiConsumer consumer = 0;
  std::optional<Sheet> given;   // not yet offered
  std::optional<Sheet> coming;  // offered, on its way to the GPU
  std::optional<Sheet> drawn;
  std::array<std::uint64_t, 2> old{};  // since when a slot's sheet is to be let go, in ms; 0: it is not
};

struct All {
  std::mutex lock;  // the mods' threads and GraceUI's: never the present thread's
  std::array<Mod, kMods> mods;
  std::uint32_t serial = 0;
  std::uint64_t given = 0;
};

All& all() {
  static All* const a = new All();  // never freed: GraceUI never unloads
  return *a;
}

std::uint32_t slot_of(std::size_t mod, std::uint32_t side) noexcept {
  return draw::kSheetSlot + 2 * static_cast<std::uint32_t>(mod) + side;
}

void let_go(Mod& m, std::uint32_t side) noexcept { m.old[side] = GetTickCount64(); }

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
      if (m.drawn) {  // its pictures are another list's by now: names rather than the wrong ones
        let_go(m, m.drawn->side);
        m.drawn.reset();
      }
    }
  }
  if (!m.given || !m.given->whole || m.coming) {
    return;
  }
  // The slot that no list names, if there is one: a sheet taken away just now is still named for a moment.
  const std::uint32_t side = m.drawn ? 1 - m.drawn->side : m.old[0] != 0 && m.old[1] == 0 ? 1 : 0;
  if (m.old[side] != 0) {
    return;  // the lists may name what it holds still: a moment later (laid_out), which also spaces a mod's sheets out
  }
  const std::uint32_t slot = slot_of(index, side);
  std::uint32_t serial = a.serial + 1;
  serial = serial == 0 ? 1 : serial;
  draw::want_picture(slot, serial);
  if (!draw::offer_map(slot, m.given->pixels, m.given->made.texture_width(), m.given->made.height, serial)) {
    return;  // the slot's last offer is on its way still: at the next wake
  }
  a.serial = serial;
  m.given->serial = serial;
  m.given->side = side;
  m.coming = std::move(m.given);
  m.given.reset();
}

// The smaller copies of a sheet given since the last time (D545), made with nobody waiting for the lock: 16 MiB of it take
// tens of milliseconds.
void add_copies(All& a) {
  for (Mod& m : a.mods) {
    std::vector<std::uint8_t> pixels;
    ListPictures made;
    std::uint64_t number = 0;
    {
      const std::lock_guard<std::mutex> guard(a.lock);
      if (!m.given || m.given->whole) {
        continue;
      }
      pixels = std::move(m.given->pixels);
      made = m.given->made;
      number = m.given->number;
    }
    try {
      grace::view::add_copies(pixels, made);
    } catch (...) {
      log_line("no room for the smaller copies of a list's pictures: they are drawn from the sheet alone");
    }
    const std::lock_guard<std::mutex> guard(a.lock);
    if (m.given && m.given->number == number) {  // not taken away, nor another in its place, meanwhile
      m.given->pixels = std::move(pixels);
      m.given->made = made;
      m.given->whole = true;
    }
  }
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
      mine = mine == nullptr && m.consumer == 0 ? &m : mine;
    }
    if (mine == nullptr) {
      return GRACEUI_FULL;
    }
    mine->consumer = consumer;
    mine->given = Sheet{made, std::move(pixels), ++a.given, false, 0, 0};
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
  add_copies(a);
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

bool laid_out() noexcept {
  All& a = all();
  const std::lock_guard<std::mutex> guard(a.lock);
  bool waiting = false;
  for (std::size_t i = 0; i < a.mods.size(); ++i) {
    for (std::uint32_t side = 0; side < 2; ++side) {
      std::uint64_t& since = a.mods[i].old[side];
      if (since != 0 && GetTickCount64() - since >= kLetGoMs) {
        since = 0;
        draw::want_picture(slot_of(i, side), 0);
      }
      waiting = waiting || since != 0;
    }
    waiting = waiting || (a.mods[i].given && !a.mods[i].coming);  // its slot is free by then
  }
  return waiting;
}

}  // namespace grace::host::sheets
