// taps.h: the taps for the game's own list (ABI 1.29, G56, D530), the host's side of grace-input's taps.h: which mods the
// player has allowed it, what a mod's ask is answered, the tap in DirectInput's reads and its end told to its mod and
// the log. Off for every mod until the player allows it on GraceUI's Installed mods page.
#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "grace/input/taps.h"
#include "graceui.h"

namespace grace::host::taps {

// tap_list and hold_back_player, their arguments checked. Any of the mod's threads; they never wait. `goods`: on a page
// of goods, which needs a yes of its own and the player's own press (G58 (c), D556).
grace::input::TapAnswer ask(std::uint32_t owner, grace::input::Tap tap, grace::input::Key key, bool goods,
                            std::uint32_t& serial) noexcept;
// The player pressed the button of a list of `consumer`'s, or a row of it that the button is for, under the holder
// `generation`: GraceUI's thread, as it answers that press. Nothing where the holder has ended since.
void goods_pressed(GraceUiConsumer consumer, std::uint32_t generation) noexcept;
grace::input::TapAnswer hold_back(std::uint32_t owner) noexcept;
bool take(std::uint32_t owner, grace::input::EndedTap& out) noexcept;  // the mod's poll: its newest tap's end, once

// The detour of DirectInput's GetDeviceState, after GraceUI's filter: the keys the game gets, with the tap in them.
void read(std::uint8_t (&keys)[256], std::int64_t now_ms) noexcept;
void tick(std::int64_t now_ms) noexcept;  // with the holder's tick
void stop() noexcept;                     // danger, a load, the game's window left, input off: any tap and hold-back ends
void drop(std::uint32_t owner) noexcept;  // a mod disconnected

// The mods the player allowed (ids alone, kept with GraceUI's settings), as the pictures' switch has them. One switch a
// mod: for the keys it names to GraceUI. Talk came later (D542), so what the player has said yes to is kept apart: a mod
// that asks for it too is allowed nothing by a yes that did not name it, until the player says so again.
// A page of goods has a switch of its own, on a list of its own (D556).
enum class Grant : std::uint8_t { lists = 0, talk = 1, goods = 2 };
bool wants_talk(std::string_view caps) noexcept;   // the mod named the cap "tap-talk"
bool wants_goods(std::string_view caps) noexcept;  // ... "tap-goods"
bool allowed(std::string_view id, std::string_view caps) noexcept;
bool goods_allowed(std::string_view id) noexcept;
bool goods_listed(std::string_view id, std::string_view caps) noexcept;
void goods_off(std::uint32_t owner) noexcept;  // the switch turned off: nothing more goes by an earlier press
bool set_allowed(std::string_view id, std::string_view caps, bool on) noexcept;  // false when the set is full
bool set_granted(Grant grant, std::string_view id, bool on) noexcept;            // one of the three, as the file has it
std::vector<std::string> granted_ids(Grant grant);
std::size_t restore_granted(Grant grant, const std::vector<std::string>& ids);
std::uint64_t allowed_revision() noexcept;
// Whether the Installed mods page lists the mod: it named the cap, asked this session, or is allowed.
bool listed(std::uint32_t owner, std::string_view id, std::string_view caps) noexcept;

}  // namespace grace::host::taps
