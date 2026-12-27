// SPDX-License-Identifier: MIT
// list_view.h: a list that GraceUI draws on a mod's own panel (ABI 1.27, D520; G54 (a)): a title, tabs and rows given as
// JSON (graceui.h's set_panel_list), laid out in the menu's look and at its size, with the menu's keys, pad and mouse.
// What a person can offer, on a screen beside them, is the first of its uses; the panel may as well lie flat on the
// display. It knows nothing of what its rows mean: a press answers a row's or a tab's id, and the mod does the rest.
// Pure: no ImGui, no Win32.
#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "grace/protocol/messages.h"
#include "grace/view/display.h"
#include "grace/view/page_view.h"
#include "grace/view/text.h"

namespace grace::view {

struct ListTab {
  std::string id;
  std::string label;
};

struct ListRow {
  std::string id;
  std::string label;
  std::string note;        // under it, muted
  std::string value;       // at the row's right end: a price
  std::string value_note;  // under that: "6 left"
  std::optional<protocol::Icon> icon;
  bool off = false;     // shown faint, and pressed for nothing
  std::string why;      // with off: the reason, in the note's place
  bool marked = false;  // the one being talked about: gold, wherever the focus is
};

struct ListBody {
  std::string title;
  std::string note;  // at the title's right end: the player's money
  std::string text;  // over the rows, whole, and scrolling with them: what is asked
  std::vector<ListTab> tabs;
  std::string tab;  // the one open
  std::vector<ListRow> rows;
  std::string empty;  // said when there are none
  bool back = true;   // whether there is a step back: Escape and B, and their words at the foot
};

inline constexpr std::size_t kListBytesMax = 65536;
inline constexpr std::size_t kListTextMax = 1000;  // characters
inline constexpr std::size_t kListTabsMax = 8;
inline constexpr std::size_t kListRowsMax = 200;

// `json` as a list, or false with what is wrong with it and where ("rows[3].id: ..."), never a word of the mod's.
bool read_list(std::string_view json, ListBody& out, std::string& why);

struct ListAnswer {
  enum class Kind : std::uint8_t { none, row, tab, back };
  Kind kind = Kind::none;
  std::string id;  // the row's or the tab's
};

class ListView {
 public:
  // Another body: the focus stays on its row (by id, or else at its place), and so does the scroll.
  void set(ListBody body);
  const ListBody& body() const noexcept { return body_; }

  // Whether its panel holds the input: only then is there a focus to see, and the keys' words at its foot.
  void set_held(bool held) noexcept;
  bool held() const noexcept { return held_; }

  // Laid out `width` wide and `most` high at the most, both in the panel's pixels, `scale` the menu's; its own height
  // is height() then.
  void layout(float width, float most, float scale, const Fonts& fonts, DisplayList& out);
  float height() const noexcept { return height_; }

  // An input or the pointer (in the panel's pixels), and what it asks of the mod.
  ListAnswer input(const Input& in);
  ListAnswer pointer(const Pointer& p);

  // For the host and the tests.
  std::string_view focused() const noexcept;
  bool scrolls() const noexcept { return rows_high_ > area_.h + 0.5f; }
  float scroll() const noexcept { return scroll_; }
  std::optional<Rect> row_box(std::string_view id) const;  // as last laid out, where it can be seen
  std::optional<Rect> tab_box(std::string_view id) const;

 private:
  struct Placed {
    float y = 0;  // from the rows' top
    float h = 0;
  };
  void move(int by);
  void turn(int by, ListAnswer& out);
  void show_focus();
  void keep_scroll() noexcept;
  std::size_t row_at(float x, float y) const noexcept;  // the row's index, or npos
  std::size_t tab_at(float x, float y) const noexcept;
  ListAnswer press(std::size_t row) const;

  static constexpr std::size_t npos = static_cast<std::size_t>(-1);
  ListBody body_;
  bool held_ = false;
  bool pad_ = false;      // the last device, for the keys' words
  std::size_t focus_ = 0;
  bool turned_ = false;   // the player turned to another tab, whose rows have yet to come
  std::size_t over_ = npos;      // the row under the pointer
  std::size_t over_tab_ = npos;
  std::size_t down_ = npos;      // the row pressed and not yet let go
  std::size_t down_tab_ = npos;
  bool dragging_ = false;        // the scroll bar's thumb
  float drag_from_ = 0;
  float scroll_ = 0;
  bool follow_ = true;           // the focus is to be brought in sight at the next layout
  // As last laid out.
  float width_ = 0;
  float height_ = 0;
  float scale_ = 1;
  float rows_high_ = 0;
  Rect area_{};                  // the rows' window
  Rect bar_{};                   // the scroll bar's track, empty without one
  Rect thumb_{};
  std::vector<Placed> placed_;
  std::vector<Rect> tab_boxes_;
};

}  // namespace grace::view
