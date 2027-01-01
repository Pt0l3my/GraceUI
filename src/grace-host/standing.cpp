// standing.cpp: the mods' panels that stand in the game's world (standing.h).
#include "standing.h"

#include <windows.h>

#include <atomic>
#include <memory>

#include "grace/draw/places.h"
#include "grace/draw/trail.h"
#include "grace/input/holder.h"
#include "hooks.h"
#include "input.h"
#include "log.h"
#include "session.h"

namespace grace::host::standing {
namespace {

using grace::abi::kMaxPanels;
using grace::draw::WorldScreen;

// The room for one standing panel's list on the display (EST): twice a mod's most vertices, since a triangle cut at a
// clip's edge brings corners of its own, and half as many indices again. Some 900 KB for each slot that ever stood.
constexpr std::size_t kRoomVertices = 2 * std::size_t{grace::abi::kDrawVerticesMax};
constexpr std::size_t kRoomIndices = std::size_t{grace::abi::kDrawIndicesMax} * 3 / 2;

struct Room {
  grace::abi::DrawListData list;
};

// Constant-initialised, as graceui.dll's objects are (D71); each room is made once and never freed, for GraceUI never
// unloads.
constinit grace::draw::Places<kMaxPanels> g_places;
constinit std::atomic<bool> g_wanted[kMaxPanels] = {};
constinit std::atomic<bool> g_any_wanted{false};
constinit std::atomic<Room*> g_rooms[kMaxPanels] = {};
// The size of letters each slot's list is to have (D544), from the present thread: with its panel, so that the slot's
// next one starts from the first.
constinit std::atomic<std::uint64_t> g_letters[kMaxPanels] = {};
constexpr std::uint64_t letters_word(std::uint64_t panel, int at) noexcept {
  return (panel << 4) | static_cast<std::uint64_t>(at);
}

// The present thread's own: what it keeps of each panel between frames, and the last places it read, between which it
// is drawn (D522), the newest of them standing in for one it met half written.
struct Kept {
  std::uint64_t panel = 0;
  grace::draw::WorldState state;
  grace::draw::Trail trail;
  std::int64_t stood_us = 0;  // the last frame it stood in
  int letters = 0;            // one of kLetters
};
constinit Kept g_kept[kMaxPanels] = {};
constinit bool g_too_large_said = false;
constinit std::uint32_t g_watched = 0;  // the holder watched, and when its screen was last seen
constinit std::int64_t g_watched_seen = 0;

std::int64_t now_us() noexcept {
  LARGE_INTEGER frequency{};
  LARGE_INTEGER now{};
  QueryPerformanceFrequency(&frequency);
  QueryPerformanceCounter(&now);
  return frequency.QuadPart > 0 ? static_cast<std::int64_t>(static_cast<double>(now.QuadPart) * 1.0e6 /
                                                            static_cast<double>(frequency.QuadPart))
                                : 0;
}

// The panel as it was last drawn, if it was in the last quarter of a second.
bool drawn_lately(std::uint32_t index, std::uint64_t panel, grace::draw::SeenPanel& out) noexcept {
  return stands(index, panel) && g_places.last_seen(index, panel, out) && out.screen.visible &&
         now_us() - out.at_us < grace::draw::kPlaceStaleUs;
}

}  // namespace

void place(std::uint32_t index, std::uint64_t panel, const grace::draw::WorldPlace& at, std::uint64_t frame) noexcept {
  if (index >= kMaxPanels) {
    return;
  }
  const bool first = !stands(index, panel);
  g_places.put(index, panel, at, frame, now_us());
  if (first) {
    hooks::wake();  // a list GraceUI draws there is drawn for it (lists.cpp)
  }
  if (g_rooms[index].load(std::memory_order_acquire) == nullptr &&
      !g_wanted[index].exchange(true, std::memory_order_acq_rel)) {
    g_any_wanted.store(true, std::memory_order_release);
    hooks::wake();
  }
}

void lift(std::uint32_t index, std::uint64_t panel) noexcept {
  if (stands(index, panel)) {
    g_places.lift(index, panel);
    hooks::wake();
  }
}

bool stands(std::uint32_t index, std::uint64_t panel) noexcept {
  return panel != 0 && g_places.standing(index) == panel;
}

int letters(std::uint32_t index, std::uint64_t panel) noexcept {
  const std::uint64_t word = index < kMaxPanels ? g_letters[index].load(std::memory_order_acquire) : 0;
  return word >> 4 == (panel << 4) >> 4 ? static_cast<int>(word & 0xF) : 0;
}

bool can_be_seen(std::uint32_t index, std::uint64_t panel, float width, float height, float display_width,
                 float display_height, bool kept_in) noexcept {
  grace::draw::PlacedPanel at;
  if (!g_places.read(index, panel, at) || now_us() - at.at_us >= grace::draw::kPlaceStaleUs) {
    return false;
  }
  grace::draw::WorldState state;
  state.shown = 1;
  state.kept_in = kept_in ? 1 : 0;  // as it will stand once it is in use (D539)
  return grace::draw::stand(at.place, width, height, display_width, display_height, 0, state, kept_in).visible;
}

bool to_panel(std::uint32_t index, std::uint64_t panel, float display_x, float display_y, float& x, float& y) noexcept {
  grace::draw::SeenPanel seen;
  if (drawn_lately(index, panel, seen) && grace::draw::from_display(seen.screen, display_x, display_y, x, y)) {
    return true;
  }
  x = -1;
  y = -1;
  return false;
}

bool to_display(std::uint32_t index, std::uint64_t panel, float x, float y, float& display_x,
                float& display_y) noexcept {
  grace::draw::SeenPanel seen;
  return drawn_lately(index, panel, seen) && grace::draw::to_display(seen.screen, x, y, display_x, display_y);
}

void serve() noexcept {
  if (!g_any_wanted.exchange(false, std::memory_order_acq_rel)) {
    return;
  }
  for (std::uint32_t i = 0; i < kMaxPanels; ++i) {
    if (!g_wanted[i].load(std::memory_order_acquire) || g_rooms[i].load(std::memory_order_relaxed) != nullptr) {
      continue;
    }
    try {
      auto room = std::make_unique<Room>();
      room->list.vertices.reserve(kRoomVertices);
      room->list.indices.reserve(kRoomIndices);
      room->list.commands.reserve(grace::abi::kDrawCommandsMax);
      g_rooms[i].store(room.release(), std::memory_order_release);
    } catch (...) {
      log_line("no room for a panel that stands in the world: it is not shown");
    }
  }
}

bool stand(std::uint32_t index, const grace::abi::PanelView& view, float display_width, float display_height,
           float seconds, WorldScreen& screen) noexcept {
  Kept& kept = g_kept[index];
  if (kept.panel != view.id) {
    kept = Kept{};
    kept.panel = view.id;
  }
  if (grace::draw::PlacedPanel newest; g_places.read(index, view.id, newest)) {
    kept.trail.take(newest);
  }
  const std::int64_t now = now_us();
  const bool fresh = kept.trail.panel() == view.id && now - kept.trail.heard_us() < grace::draw::kPlaceStaleUs;
  if (!fresh || now - kept.stood_us >= grace::draw::kPlaceStaleUs) {
    kept.state = grace::draw::WorldState{};  // hidden or paused since: it fades in anew, on the better side
  }
  kept.stood_us = now;
  grace::draw::WorldPlace place;
  if (!fresh || !kept.trail.at(now, place) || g_rooms[index].load(std::memory_order_acquire) == nullptr) {
    g_places.seen(index, view.id, WorldScreen{}, now);
    return false;
  }
  const grace::input::Holder holder = input::capture().holder();
  // With the mouse alone it stays where it stands: it may be up all the time somebody is near (D550).
  const bool in_use = holder.phase == grace::input::Phase::active && holder.kind != grace::input::Kind::menu &&
                      !holder.mouse_alone() && session::panel_of_holder(holder.generation) == view.id;
  screen = grace::draw::stand(place, view.desc.width, view.desc.height, display_width, display_height, seconds, kept.state,
                              in_use);
  g_places.seen(index, view.id, screen, now);
  // A list GraceUI draws there has its letters and lines at about the size they are seen at (D544): another is laid out on
  // GraceUI's own thread, and the one there is stays until it is ready.
  if (const int at = grace::draw::letters_for(grace::draw::drawn_at(screen), kept.letters);
      g_letters[index].load(std::memory_order_relaxed) != letters_word(view.id, at)) {
    kept.letters = at;
    g_letters[index].store(letters_word(view.id, at), std::memory_order_release);
    hooks::wake();
  }
  return screen.visible;
}

grace::abi::DrawListData* on_screen(std::uint32_t index, const grace::abi::DrawListData& flat, const WorldScreen& screen,
                                    float display_width, float display_height) noexcept {
  Room* const room = g_rooms[index].load(std::memory_order_acquire);
  if (room == nullptr) {
    return nullptr;
  }
  if (!grace::draw::place_list(flat, screen, display_width, display_height, room->list)) {
    if (!g_too_large_said) {
      g_too_large_said = true;
      log_line("a standing panel's list is more than GraceUI has room for in the world: it is not shown (logged once)");
    }
    return nullptr;
  }
  return room->list.commands.empty() ? nullptr : &room->list;
}

void watch_holder() noexcept {
  const grace::input::Holder holder = input::capture().holder();
  const std::uint32_t generation = holder.generation;
  const std::uint64_t panel =
      holder.holds() && holder.kind != grace::input::Kind::menu ? session::panel_of_holder(generation) : 0;
  if (panel == 0) {
    g_watched = 0;
    return;
  }
  const auto index = static_cast<std::uint32_t>((panel & 0xFFu) - 1);
  if (index >= kMaxPanels || !stands(index, panel)) {
    g_watched = 0;
    return;
  }
  const std::int64_t now = now_us();
  grace::draw::SeenPanel seen;
  if (g_watched != generation || (g_places.last_seen(index, panel, seen) && seen.screen.visible)) {
    g_watched = generation;
    g_watched_seen = now;
  } else if (now - g_watched_seen >= kUnseenMs * 1000) {
    g_watched = 0;
    log_line("the panel that holds input stands where it can't be seen: its input is let go");
    input::close_holder(grace::input::Closed::no_render, generation);
  }
}

#if defined(GRACEUI_TEST_EXPORTS)
bool test_view(std::uint32_t index, std::uint64_t panel, TestView& out) noexcept {
  out = TestView{};
  if (index >= kMaxPanels) {
    return false;
  }
  out.stands = stands(index, panel) ? 1 : 0;
  grace::draw::SeenPanel seen;
  if (!g_places.last_seen(index, panel, seen)) {
    return true;
  }
  out.visible = seen.screen.visible ? 1 : 0;
  out.alpha = seen.screen.alpha;
  out.angle = seen.screen.angle;
  out.drawn_at = grace::draw::drawn_at(seen.screen);
  out.letters = static_cast<std::uint32_t>(letters(index, panel));
  grace::abi::PanelView view;
  if (session::panels().view(index, view) && view.id == panel) {
    out.width = view.desc.width;
    out.height = view.desc.height;
    for (int corner = 0; corner < 4; ++corner) {
      grace::draw::to_display(seen.screen, (corner & 1) != 0 ? out.width : 0.0f, (corner & 2) != 0 ? out.height : 0.0f,
                              out.corners[2 * corner], out.corners[2 * corner + 1]);
    }
  }
  return true;
}
#endif

}  // namespace grace::host::standing
