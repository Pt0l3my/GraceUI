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

struct Cursor;

struct ListTab {
  std::string id;
  std::string label;
  std::optional<std::uint32_t> picture;  // its picture's number in the sheet (a grid's)
};

// Something said of a row in a grid's foot: "No. held", "0 / 40".
struct ListFact {
  std::string label;
  std::string value;
};

struct ListRow {
  std::string id;
  std::string label;
  std::string note;        // under it, muted
  std::string value;       // at the row's right end: a price
  std::string value_note;  // under that: "6 left"
  std::optional<protocol::Icon> icon;
  bool off = false;     // shown faint, and pressed for nothing
  std::string why;      // with off: the reason, in the note's place; with press false: beside the button
  bool press = true;    // false: looked at as any other, and not pressed (D541)
  std::string press_word;  // what pressing this one does, on the list's button while it is looked at; empty: the list's
  bool marked = false;  // the one being talked about: gold, wherever the focus is
  bool dear = false;    // its value is more than the player has: in red
  // Of a grid (D524): its picture's number in the sheet, and what its foot says of it beside its note.
  std::optional<std::uint32_t> picture;
  std::string kind;
  std::vector<ListFact> facts;
  bool apart = false;  // it begins a sort: a new line of pictures, a thin line over it (D547)
};

struct ListBody {
  std::string title;
  std::string note;  // at the title's right end: the player's money
  std::string text;  // over the rows, whole, and scrolling with them: what is asked
  std::vector<ListTab> tabs;
  std::string tab;  // the one open
  std::vector<ListRow> rows;
  std::string empty;  // said when there are none
  // Laid out as a grid of pictures, `columns` across, as a shop shows its goods (D524; G55), and not as rows.
  bool grid = false;
  std::uint32_t columns = 5;
  std::optional<std::uint32_t> picture;       // beside the title
  std::optional<std::uint32_t> note_picture;  // before the note, and before each value: what is paid with
  bool back = true;   // whether there is a step back: Escape and B, and their words at the foot
  bool choose = true; // whether a row can be pressed: Enter, A and a click, and their word at the foot (D529)
  // What pressing a row does, on a button at the foot (D541): a click on a row then only looks at it, and the button,
  // Enter, A or a second click on it presses. Empty: a click presses at once.
  std::string press;
};

inline constexpr std::size_t kListBytesMax = 65536;
inline constexpr std::size_t kListTextMax = 1000;  // characters
inline constexpr std::size_t kListTabsMax = 8;       // of a list of rows
inline constexpr std::size_t kListGridTabsMax = 24;  // of a grid, whose tabs move with the open one (D524)
inline constexpr std::size_t kListRowsMax = 200;
inline constexpr std::size_t kListFactsMax = 4;
inline constexpr float kListWidth = 460.0f;    // a list of rows', in design pixels
inline constexpr float kListMostHigh = 0.46f;  // and its share of the display's height
inline constexpr std::uint32_t kListColumnsMin = 3;
inline constexpr std::uint32_t kListColumnsMax = 8;

// The sheet a list's pictures lie in: equal cells, from the top left, row by row; and, to its right in the same texture,
// its copies at a half and a quarter of its size (D545), for pictures drawn smaller than the sheet has them.
struct ListPictures {
  std::uint64_t texture = 0;  // 0: none is there yet, and a cell shows its name
  std::uint32_t width = 0;    // the sheet's own
  std::uint32_t height = 0;
  std::uint32_t cell_width = 0;
  std::uint32_t cell_height = 0;
  std::uint32_t copies = 0;  // smaller ones beside it: 0, 1 or 2
  // The texture's width, with the copies beside the sheet; it is as high as the sheet.
  std::uint32_t texture_width() const noexcept { return copies > 0 ? width + (width + 1) / 2 : width; }
  // Where picture `number` lies in the texture, in fractions of it, half a texel in so that no neighbour shows at its
  // edge: in the sheet, or in its copy `copy`, 1 or 2.
  std::optional<Rect> uv(std::uint32_t number, std::uint32_t copy = 0) const noexcept;
  // Which of them to draw a picture from that is `across` of the display's pixels wide: the smallest that has some more
  // texels than that, which are what keeps it sharp.
  std::uint32_t copy_for(float across) const noexcept;
  friend bool operator==(const ListPictures&, const ListPictures&) = default;
};

// `pixels`, a sheet's RGBA8, with its copies beside it, and how many in `sheet`: two where its cells' sides can be halved
// twice, one where once, none (and `pixels` as they are) otherwise, for a copied cell has to end at a texel's edge. Each
// texel is the mean of its four by how solid they are, so that no colour of a clear one comes in; where all four are clear,
// their plain mean, for a clear texel's colour still shows at the edge of the solid one beside it. May throw
// std::bad_alloc, with both as they were.
void add_copies(std::vector<std::uint8_t>& pixels, ListPictures& sheet);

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
  void set_pictures(const ListPictures& pictures) noexcept { pictures_ = pictures; }
  const ListPictures& pictures() const noexcept { return pictures_; }
  // How large it is seen, for the pictures' copies: the display's pixels to one of its own, 1 for a list on the display.
  void set_seen_at(float pixels) noexcept { seen_at_ = pixels > 0 ? pixels : 1.0f; }
  // How wide it is laid out, and how much of the display's height it takes at the most, in design pixels and as a share.
  float design_width() const noexcept;
  float most_high() const noexcept;

  // Whether its panel holds the input: only then is there a focus to see, and the keys' words at its foot.
  void set_held(bool held) noexcept;
  bool held() const noexcept { return held_; }
  // Whether the pointer alone is its, while the keys and the pad are another panel's (D549): what lies under the pointer
  // is lit and can be clicked, and no key is named. It counts only while it holds no input.
  void set_pointed(bool pointed) noexcept;
  bool pointed() const noexcept { return pointed_ && !held_; }

  // Laid out `width` wide and `most` high at the most, both in the panel's pixels, `scale` the menu's; its own height
  // is height() then.
  void layout(float width, float most, float scale, const Fonts& fonts, DisplayList& out);
  float height() const noexcept { return height_; }

  // The time, in milliseconds of any clock that only goes on, before what comes at it: a list, an input or the pointer.
  void set_now(std::int64_t ms) noexcept { now_ = ms; }
  // An input or the pointer (in the panel's pixels), and what it asks of the mod.
  ListAnswer input(const Input& in);
  ListAnswer pointer(const Pointer& p);
  // Where the pointer still lies, though nobody moved it: another list may have come under it, or the list may have gone
  // from under it (`on` false). Nothing once the keys have led on from what it was on.
  void pointer_rests(bool on, float x, float y);

  // For the host and the tests.
  std::string_view focused() const noexcept;  // the row that is lit
  bool scrolls() const noexcept { return rows_high_ > area_.h + 0.5f; }
  float scroll() const noexcept { return scroll_; }
  // What the pointer has lit, and how far the rows are scrolled: with another of these it is to be laid out again.
  struct Under {
    std::size_t row = 0;
    std::size_t tab = 0;
    bool button = false;
    float scroll = 0;
    friend bool operator==(const Under&, const Under&) = default;
  };
  Under under() const noexcept { return {over_, over_tab_, over_button_, scroll_}; }
  std::optional<Rect> row_box(std::string_view id) const;  // as last laid out, where it can be seen
  std::optional<Rect> tab_box(std::string_view id) const;
  std::optional<Rect> button_box() const;  // the foot's button, while there is one (D541)

 private:
  struct Spot {  // of a grid's picture: each sort begins a line of its own (D547)
    std::uint32_t line = 0;
    std::uint32_t column = 0;
  };
  struct Placed {
    float y = 0;  // from the rows' top
    float h = 0;
    float x = 0;  // from the area's left; with w 0, the whole of it
    float w = 0;
  };
  void layout_grid(Cursor& c, float most);
  void draw_foot(Cursor& c, float pad);
  void close(DisplayList& out) const;
  void place_bar(Cursor& c, bool needed, float bar_w, float reach);
  void draw_bar(Cursor& c);
  void picture(Cursor& c, std::optional<std::uint32_t> number, Rect box, std::uint8_t alpha = 255) const;
  bool has_picture(std::optional<std::uint32_t> number) const noexcept;
  void move(int by);
  void find_spots();
  bool read_on(int by);
  void turn(int by, ListAnswer& out);
  void show_focus();
  void keep_scroll() noexcept;
  std::size_t row_at(float x, float y) const noexcept;  // the row's index, or npos
  std::size_t tab_at(float x, float y) const noexcept;
  std::size_t looked() const noexcept;  // the row the player looks at, which the button is about; or npos
  // The row drawn as the one in use: the focus while it holds the input; with the pointer alone the one under it, else
  // the one last clicked, where a button presses it; or npos.
  std::size_t lit() const noexcept;
  bool has_button() const noexcept { return body_.choose && !body_.press.empty(); }
  bool has_foot() const noexcept { return held_ || (pointed_ && has_button()); }
  // Whether there is room for the keys' words, said or not: goods always have it, and a list that had the keys once goes
  // on having it, so that nothing moves as another panel takes them and gives them back (D554).
  bool has_foot_room() const noexcept { return has_foot() || had_keys_ || (body_.grid && body_.choose); }
  void forget_pointer() noexcept;
  // Whether the focus has only just gone to another row by itself: a second press, meant for the row that is gone, is
  // then none for this one (D546).
  bool settling() const noexcept { return !body_.press.empty() && now_ < settled_; }
  bool may_press(std::size_t row) const noexcept;
  std::string_view press_word(std::size_t row) const noexcept;  // on the button while `row` is looked at; npos: none is
  ListAnswer press(std::size_t row) const;

  static constexpr std::size_t npos = static_cast<std::size_t>(-1);
  static constexpr std::int64_t kSettleMs = 500;  // a double click's time (D546)
  ListBody body_;
  ListPictures pictures_;
  float seen_at_ = 1.0f;
  bool held_ = false;
  bool pointed_ = false;
  bool had_keys_ = false;  // since this list came: one of another title or layout is another
  bool keys_lead_ = false;  // a key has gone on from what the pointer was on in a grid, and it has not moved since
  bool pad_ = false;      // the last device, for the keys' words
  std::size_t focus_ = 0;
  std::vector<Spot> spots_;      // of each row of a grid
  std::uint32_t lines_ = 0;      // how many lines they make
  // The column that going up or down keeps to, past lines too short for it, for as long as the focus is where that led.
  std::uint32_t column_ = 0;
  std::size_t column_for_ = npos;
  bool turned_ = false;   // the player turned to another tab, whose rows have yet to come
  std::size_t over_ = npos;      // the row under the pointer
  std::size_t over_tab_ = npos;
  std::size_t down_ = npos;      // the row pressed and not yet let go
  std::size_t down_tab_ = npos;
  std::string looked_at_;        // the row last clicked, which a second click presses (D541)
  bool over_button_ = false;     // the foot's
  bool down_button_ = false;
  std::string down_for_;         // the row it was pressed for, which alone its release presses
  std::int64_t now_ = 0;
  std::int64_t settled_ = 0;     // when the focus that went to another row by itself is the player's again
  bool dragging_ = false;        // the scroll bar's thumb
  float drag_from_ = 0;
  float scroll_ = 0;
  float line_high_ = 0;          // a grid's, which scrolls by whole lines; 0 for a list of rows
  float wheel_ = 0;              // of a line, for a wheel that turns by less than a notch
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
  Rect button_{};                // the foot's button, empty without one
};

}  // namespace grace::view
