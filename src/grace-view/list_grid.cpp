// SPDX-License-Identifier: MIT
// list_grid.cpp: a list as a grid of pictures (list_view.h, D524; G55): a merchant's goods, arranged as a shop's window
// has them. From the top: the title; the open tab's name and what there is to pay with; the tabs, by their pictures; the
// name of the one looked at; the goods, five across or as many as the mod says, each with how many are left at its
// picture's corner and its price under it; and at the foot what else there is to know of the one looked at. Every frame,
// ground and letter here is GraceUI's own; the pictures are the mod's sheet's.
#include <algorithm>
#include <cmath>
#include <optional>
#include <vector>

#include "cursor.h"
#include "grace/view/list_view.h"
#include "list_text.h"

namespace grace::view {
namespace {

// In design pixels: at the default Menu size (1.25) as large at 1080 lines as the goods are in a shop's window there,
// 105 of the display's pixels from one picture to the next and 130 from one line to the next.
constexpr float kPad = 20.0f;
constexpr float kPitchX = 84.0f;
constexpr float kPictureSide = 78.0f;
constexpr float kPriceHigh = 26.0f;   // the price's line under it
constexpr float kApartHigh = 6.0f;    // more between the lines where the goods stand in sorts, for the line over each
constexpr float kTabSide = 38.0f;
constexpr float kTabLeast = 44.0f;     // the least width of a tab: narrower, and the strip shows some of them alone
constexpr float kTabPitch = 70.0f;     // and then they are as far apart as in a shop's window
constexpr float kFootPicture = 82.0f;
constexpr std::size_t kNoteLeast = 3;  // lines of the note at the foot, whatever room there is
constexpr std::size_t kNameMost = 6;   // ... and of a name over the goods
constexpr std::size_t kGoodsLeast = 2;  // lines of goods in sight before a longer note takes more of the room
constexpr float kMostHigh = 0.80f;    // of the display's height
constexpr std::uint8_t kDim = 96;     // a picture of something that can't be had now
constexpr float kTexels = 1.25f;      // a picture's copy has this many texels to each of the display's pixels, or more

}  // namespace

std::optional<Rect> ListPictures::uv(std::uint32_t number, std::uint32_t copy) const noexcept {
  if (texture == 0 || cell_width == 0 || cell_height == 0 || width < cell_width || height < cell_height ||
      copy > copies) {
    return std::nullopt;
  }
  const std::uint32_t across = width / cell_width;
  const std::uint32_t down = height / cell_height;
  if (number >= across * down) {
    return std::nullopt;
  }
  const auto w = static_cast<float>(texture_width());
  const auto h = static_cast<float>(height);
  // The half beside the sheet at its top, the quarter under the half.
  const std::uint32_t left = copy > 0 ? width : 0;
  const std::uint32_t top = copy > 1 ? (height + 1) / 2 : 0;
  const std::uint32_t cw = cell_width >> copy;
  const std::uint32_t ch = cell_height >> copy;
  return Rect{(static_cast<float>(left + number % across * cw) + 0.5f) / w,
              (static_cast<float>(top + number / across * ch) + 0.5f) / h, (static_cast<float>(cw) - 1) / w,
              (static_cast<float>(ch) - 1) / h};
}

std::uint32_t ListPictures::copy_for(float across) const noexcept {
  std::uint32_t copy = 0;
  while (copy < copies && static_cast<float>(cell_width >> (copy + 1)) >= across * kTexels) {
    ++copy;
  }
  return copy;
}

void add_copies(std::vector<std::uint8_t>& pixels, ListPictures& sheet) {
  const std::uint32_t cw = sheet.cell_width;
  const std::uint32_t ch = sheet.cell_height;
  sheet.copies = 0;
  if (cw == 0 || ch == 0 || cw > sheet.width || ch > sheet.height || cw % 2 != 0 || ch % 2 != 0 ||
      pixels.size() != std::size_t{sheet.width} * sheet.height * 4) {
    return;
  }
  const std::uint32_t copies = cw % 4 == 0 && ch % 4 == 0 ? 2 : 1;
  ListPictures with = sheet;
  with.copies = copies;
  const std::size_t line = std::size_t{with.texture_width()} * 4;
  const std::size_t own = std::size_t{sheet.width} * 4;
  std::vector<std::uint8_t> out(line * sheet.height);
  for (std::uint32_t y = 0; y < sheet.height; ++y) {
    std::copy_n(pixels.data() + y * own, own, out.data() + y * line);
  }
  // Whole cells alone: what lies past the last one is no picture's.
  std::uint32_t wide = sheet.width / cw * cw;
  std::uint32_t high = sheet.height / ch * ch;
  const std::uint8_t* from = out.data();
  for (std::uint32_t copy = 1; copy <= copies; ++copy) {
    wide /= 2;
    high /= 2;
    std::uint8_t* const to = out.data() + (copy > 1 ? (sheet.height + 1) / 2 * line : 0) + own;
    for (std::uint32_t y = 0; y < high; ++y) {
      const std::uint8_t* const a = from + 2 * y * line;
      std::uint8_t* const t = to + y * line;
      for (std::uint32_t x = 0; x < wide; ++x) {
        const std::uint8_t* const four[4] = {a + 8 * x, a + 8 * x + 4, a + line + 8 * x, a + line + 8 * x + 4};
        std::uint32_t solid = 0;
        std::uint32_t sum[3] = {0, 0, 0};
        std::uint32_t plain[3] = {0, 0, 0};
        for (const std::uint8_t* const p : four) {
          solid += p[3];
          for (std::size_t c = 0; c < 3; ++c) {
            sum[c] += std::uint32_t{p[c]} * p[3];
            plain[c] += p[c];
          }
        }
        for (std::size_t c = 0; c < 3; ++c) {
          t[4 * x + c] = static_cast<std::uint8_t>(solid != 0 ? (sum[c] + solid / 2) / solid : (plain[c] + 2) / 4);
        }
        t[4 * x + 3] = static_cast<std::uint8_t>((solid + 2) / 4);
      }
    }
    from = to;
  }
  pixels = std::move(out);
  sheet.copies = copies;
}

float ListView::design_width() const noexcept {
  return body_.grid ? 2 * kPad + static_cast<float>(body_.columns) * kPitchX : kListWidth;
}

float ListView::most_high() const noexcept { return body_.grid ? kMostHigh : kListMostHigh; }

bool ListView::has_picture(std::optional<std::uint32_t> number) const noexcept {
  return number && pictures_.uv(*number).has_value();
}

// Picture `number` as large as fits in `box`, in its own proportions, in the middle of it.
void ListView::picture(Cursor& c, std::optional<std::uint32_t> number, Rect box, std::uint8_t alpha) const {
  if (!has_picture(number)) {
    return;
  }
  const auto cw = static_cast<float>(pictures_.cell_width);
  const auto ch = static_cast<float>(pictures_.cell_height);
  const float k = std::min(box.w / cw, box.h / ch);
  const float w = cw * k;
  const float h = ch * k;
  c.image(Rect{box.x + (box.w - w) / 2, box.y + (box.h - h) / 2, w, h}, pictures_.texture,
          *pictures_.uv(*number, pictures_.copy_for(w * seen_at_)), alpha);
}

void ListView::layout_grid(Cursor& c, float most) {
  const float s = c.s;
  const auto px = [s](float v) { return std::round(v * s); };
  const float width = width_;
  const float pad = px(kPad);
  const float inner = std::max(1.0f, width - 2 * pad);
  const float title_h = std::round(line_height(TypeRole::title, s));
  const float line = std::round(line_height(TypeRole::prose, s));
  const float small = std::round(line_height(TypeRole::ui_sm, s));
  const float edge = std::max(1.0f, px(tokens::kGrace.size.edge_width));

  // What the player looks at: the one in focus, the one under the pointer before any press, the one talked about, or the
  // one that was in focus while the list had the keys.
  std::size_t looked = held_ || pointed_ ? this->looked() : npos;
  if (!held_ && looked == npos) {
    const auto marked = std::find_if(body_.rows.begin(), body_.rows.end(), [](const ListRow& r) { return r.marked; });
    looked = marked != body_.rows.end() ? static_cast<std::size_t>(marked - body_.rows.begin())
             : had_keys_ && focus_ < body_.rows.size() ? focus_  // told of still, unlit, as the keys go elsewhere (D554)
                                                       : npos;
  }
  const ListRow* const at = looked != npos ? &body_.rows[looked] : nullptr;

  // A picture is drawn from another texture than the words and the frames, and each change between the two is a drawing
  // step of its own, of which a panel has few: so there are three layers in all, what lies under the pictures, all of
  // them together, and what lies over them (in_layers, at the end).
  struct Later {
    std::optional<std::uint32_t> number;
    Rect box;
    std::uint8_t alpha;
    std::uint16_t clip;
  };
  std::vector<Later> later;
  const auto put = [&](std::optional<std::uint32_t> number, Rect box, std::uint8_t alpha) {
    later.push_back({number, box, alpha, c.clip});
  };
  const auto draw_later = [&] {
    for (const Later& one : later) {
      c.clip = one.clip;
      picture(c, one.number, one.box, one.alpha);
    }
    c.clip = 0;
  };

  // The title, with its picture.
  float y = px(14);
  float x = pad;
  if (has_picture(body_.picture)) {
    const float side = px(30);
    put(body_.picture, Rect{x, y, side, side}, 255);
    c.text(body_.title, TypeRole::title, x + side + px(10), y + std::round((side - title_h) / 2), inner - side - px(10),
           Colour::ink_hi);
    y += side + px(8);
  } else {
    c.text(body_.title, TypeRole::title, x, y, inner, Colour::ink_hi);
    y += title_h + px(8);
  }

  // The open tab's name, and what there is to pay with in a box of its own at the right.
  const auto open = std::find_if(body_.tabs.begin(), body_.tabs.end(), [&](const ListTab& t) { return t.id == body_.tab; });
  const float sum_h = line + px(6);
  const float sign = std::round(line * 0.72f);
  if (open != body_.tabs.end() || !body_.note.empty()) {
    float name_w = inner;
    if (!body_.note.empty()) {
      // As wide as its words, as far as the panel goes, and with a third left for the open tab's name.
      const float most_w = open != body_.tabs.end() ? std::round(inner * 0.66f) : inner;
      const float w = std::min(most_w, std::max(px(150), std::ceil(c.width(body_.note, TypeRole::prose)) + sign + px(34)));
      const Rect box{width - pad - w, y, w, sum_h};
      c.fill(box, Colour::ground_well, px(tokens::radius::control));
      c.stroke(box, Colour::rule_strong, edge, px(tokens::radius::control));
      put(body_.note_picture, Rect{box.x + px(9), box.y + std::round((box.h - sign) / 2), sign, sign}, 255);
      const float said = std::max(1.0f, std::min(std::ceil(c.width(body_.note, TypeRole::prose)), w - sign - px(34)));
      c.text(body_.note, TypeRole::prose, box.right() - px(9) - said, box.y + px(3), said + 1, Colour::ink_hi);
      name_w = std::max(1.0f, inner - w - px(12));
    }
    if (open != body_.tabs.end()) {
      c.text(open->label, TypeRole::prose, pad, y + px(3), name_w, Colour::gold_name);
    }
    y += sum_h + px(8);
  }

  // The tabs, by their pictures, or by their names where there are none; the keys that turn them at both ends. Where they
  // don't all fit, as many as do, with the open one in their middle while there are more on both sides: the strip moves
  // as the player turns, and the last ones on a side past which there are more are fainter.
  tab_boxes_.assign(body_.tabs.size(), Rect{});
  if (!body_.tabs.empty()) {
    c.line(pad, y, inner, Colour::rule_strong);
    y += px(4);
    const float side = px(kTabSide);
    const float ends = has_foot_room() && body_.tabs.size() > 1 ? px(34) : 0.0f;  // room for the keys, said or not
    const std::size_t count = body_.tabs.size();
    const float along = std::max(1.0f, inner - 2 * ends);
    std::size_t in_strip = count;
    if (along / static_cast<float>(count) < px(kTabLeast)) {
      in_strip = std::min(count, std::max<std::size_t>(1, static_cast<std::size_t>(std::round(along / px(kTabPitch)))));
    }
    const auto open_at = open != body_.tabs.end() ? static_cast<std::size_t>(open - body_.tabs.begin()) : 0;
    const std::size_t first = std::min(open_at - std::min(open_at, in_strip / 2), count - in_strip);
    const float each = along / static_cast<float>(in_strip);
    const auto cap = [&](std::string_view key, float left) {
      const float w = std::max(px(kFootCap), std::ceil(c.width(key, TypeRole::ui_sm)) + 2 * px(6));
      const Rect box{left, y + std::round((side - px(kFootCap)) / 2), w, px(kFootCap)};
      c.stroke(box, Colour::edge, edge, px(tokens::radius::control));
      const float said = std::ceil(c.width(key, TypeRole::ui_sm));
      c.text(key, TypeRole::ui_sm, box.x + std::round((w - said) / 2), box.y + std::round((box.h - small) / 2), said + 1,
             Colour::ink_hi);
    };
    if (ends > 0 && held_) {
      cap(pad_ ? "LB" : "Q", pad);
      const std::string_view last = pad_ ? "RB" : "E";
      cap(last, width - pad - std::max(px(kFootCap), std::ceil(c.width(last, TypeRole::ui_sm)) + 2 * px(6)));
    }
    for (std::size_t i = first; i < first + in_strip; ++i) {
      const ListTab& tab = body_.tabs[i];
      const Rect box{pad + ends + each * static_cast<float>(i - first), y, each, side};
      tab_boxes_[i] = box;
      const bool mine = tab.id == body_.tab;
      const bool more = !mine && ((i == first && first > 0) || (i + 1 == first + in_strip && i + 1 < count));
      if (i == over_tab_) {
        c.fill(box, i == down_tab_ ? Colour::tint_press : Colour::tint_hover, px(tokens::radius::control));
      }
      if (has_picture(tab.picture)) {
        put(tab.picture, Rect{box.x, box.y + px(2), box.w, box.h - px(4)},
            mine || i == over_tab_ ? std::uint8_t{255} : more ? std::uint8_t{70} : std::uint8_t{140});
      } else {
        const float w = std::min(std::ceil(c.width(tab.label, TypeRole::ui_sm)), box.w);
        c.text(tab.label, TypeRole::ui_sm, box.x + std::round((box.w - w) / 2), box.y + std::round((box.h - small) / 2),
               w + 1, mine ? Colour::gold : Colour::ink_mute);
      }
      if (mine) {
        const float mark = std::min(box.w, px(34));
        c.fill(Rect{box.x + std::round((box.w - mark) / 2), box.bottom() + px(1), mark, px(2)}, Colour::gold);
      }
    }
    y += side + px(3);
    c.line(pad, y, inner, Colour::rule_strong);
    y += px(8);
  }

  const float pitch_x = std::floor(inner / static_cast<float>(body_.columns));
  const float cell = std::min(px(kPictureSide), pitch_x - px(6));
  const bool sorts = std::any_of(body_.rows.begin() + std::min<std::ptrdiff_t>(1, std::ssize(body_.rows)), body_.rows.end(),
                                 [](const ListRow& r) { return r.apart; });  // the first begins a line as it is
  const float gap = sorts ? px(kApartHigh) : 0.0f;  // the same over every line, so that they scroll as lines of one height
  const float pitch_y = gap + cell + px(kPriceHigh);
  const float foot_h = foot_high(s, has_foot_room(), has_button());

  // The name of the one looked at, over the goods: as many lines for each as the longest name needs, so that the goods
  // stay where they are, and no more than leave room for a line of them under it.
  std::size_t name_lines = 1;
  for (const ListRow& r : body_.rows) {
    name_lines = std::max(name_lines, wrapped(c, r.label, TypeRole::prose, inner, kNameMost).at.size());
  }
  while (name_lines > 1 && y + static_cast<float>(name_lines) * line + px(4) + pitch_y + foot_h > most) {
    --name_lines;
  }
  float name_y = y;
  for (const std::string& run : at != nullptr ? wrapped(c, at->label, TypeRole::prose, inner, name_lines).at
                                              : std::vector<std::string>()) {
    c.text(run, TypeRole::prose, pad, name_y, inner + 1, Colour::ink_hi);
    name_y += line;
  }
  y += static_cast<float>(name_lines) * line + px(4);

  // The foot: what else there is to know of it. As high for each of them as for the one that needs the most, so that
  // the goods stay where they are while the player looks from one to the next.
  const float foot_picture = px(kFootPicture);
  const bool pictured = std::any_of(body_.rows.begin(), body_.rows.end(), [&](const ListRow& r) { return has_picture(r.picture); });
  const float side_w = pictured ? foot_picture + px(16) : 0.0f;
  const float words_w = std::max(1.0f, inner - side_w);
  const auto note_of = [](const ListRow& r) -> const std::string& { return r.off && !r.why.empty() ? r.why : r.note; };
  const std::size_t lines = lines_;
  std::vector<std::size_t> note_lines;  // each note's whole
  std::size_t note_most = 0;
  for (const ListRow& r : body_.rows) {
    note_lines.push_back(wrapped(c, note_of(r), TypeRole::prose, words_w, std::string::npos).at.size());
    note_most = std::max(note_most, note_lines.back());
  }
  // The notes whole, where that leaves two lines of goods in sight, or all there are; else as much of them as does, and
  // three lines at the least (D536).
  const auto about_for = [&](std::size_t most_lines) {
    float high = 0;
    for (std::size_t i = 0; i < body_.rows.size(); ++i) {
      const ListRow& r = body_.rows[i];
      high = std::max(high, static_cast<float>((r.kind.empty() ? 0 : 1) + r.facts.size() +
                                               std::min(note_lines[i], most_lines)) * line);
    }
    return high > 0 ? std::max(high, pictured ? foot_picture : 0.0f) + px(16) : 0.0f;
  };
  const float goods_least = static_cast<float>(std::min(lines, kGoodsLeast)) * pitch_y;
  while (note_most > kNoteLeast && most - y - about_for(note_most) - foot_h < goods_least) {
    --note_most;
  }
  float about = about_for(note_most);

  // The goods.
  const Lines none = body_.rows.empty() ? wrapped(c, body_.empty.empty() ? std::string_view("Nothing here.") : std::string_view(body_.empty),
                                                  TypeRole::prose, inner, std::string::npos)
                                        : Lines{};
  rows_high_ = body_.rows.empty() ? static_cast<float>(none.at.size()) * line + px(8) : static_cast<float>(lines) * pitch_y;
  if (most - y - about - foot_h < pitch_y) {
    about = 0;  // a display too low for both: the goods before what there is to say of them
  }
  const bool told = about > 0;
  const float room = std::max(px(36), most - y - about - foot_h);
  const bool bar = rows_high_ > room + 0.5f;
  // Whole lines alone where they scroll, so that no picture is cut in two while nobody scrolls.
  const float seen = bar ? std::max(std::min(room, pitch_y), std::floor(room / pitch_y) * pitch_y) : rows_high_;
  area_ = Rect{pad, y, inner, seen};
  height_ = y + seen + about + foot_h;
  placed_.clear();
  for (const Spot& at_spot : spots_) {
    placed_.push_back(Placed{static_cast<float>(at_spot.line) * pitch_y, pitch_y,
                             static_cast<float>(at_spot.column) * pitch_x, pitch_x});
  }
  // The scroll is in whole lines, and stays so when a line has another height than at the last layout: another Menu size,
  // another display, other columns, or rows before.
  if (line_high_ > 0 && line_high_ != pitch_y) {
    scroll_ = scroll_ / line_high_ * pitch_y;
  }
  line_high_ = pitch_y;
  if (area_.h + 0.5f >= pitch_y) {
    scroll_ = std::round(scroll_ / pitch_y) * pitch_y;
  }
  keep_scroll();
  if (follow_) {
    show_focus();
    follow_ = false;
  }
  place_bar(c, bar, px(12), width + px(6));
  if (bar) {  // in the panel's own margin: the goods keep their places
    bar_.x = thumb_.x = width - pad + px(5);
    bar_.w = width - bar_.x;
  }

  // Lines are shown whole and scroll whole, so that nothing has to be cut at the goods' window; only on a display too low
  // for one line is there a cut.
  if (area_.h + 0.5f < pitch_y) {
    c.out.clips.push_back(Rect{0, area_.y, width, area_.h});  // not at its sides, as in a list of rows
    c.clip = static_cast<std::uint16_t>(c.out.clips.size() - 1);
  }
  float none_y = y + px(4);
  for (const std::string& run : none.at) {
    c.text(run, TypeRole::prose, pad, none_y, inner + 1, Colour::ink_mute);
    none_y += line;
  }
  const auto face_at = [&](std::uint32_t at_line, std::uint32_t column) {
    const float left = area_.x + static_cast<float>(column) * pitch_x;
    const float top = area_.y + static_cast<float>(at_line) * pitch_y + gap - std::round(scroll_);
    return Rect{left + std::round((pitch_x - cell) / 2), top + px(2), cell, cell - px(4)};
  };
  const auto face_of = [&](std::size_t i) { return face_at(spots_[i].line, spots_[i].column); };
  const auto in_sight = [&](const Rect& face) {
    return face.y - gap > area_.y - pitch_y + px(3) && face.y - gap < area_.bottom() - px(1);
  };
  const float pay = std::round(line * 0.66f);
  const auto price_w = [&](const ListRow& r) { return std::min(std::ceil(c.width(r.value, TypeRole::prose)), cell); };
  // Under the pictures: the grounds, the light behind the one in focus, and the names of those without a picture.
  for (std::uint32_t at_line = 0; at_line < lines_; ++at_line) {
    for (std::uint32_t column = 0; column < body_.columns; ++column) {  // a short line's empty places too
      if (const Rect face = face_at(at_line, column); in_sight(face)) {
        c.fill(face, Colour::ground_2, px(tokens::radius::control));
      }
    }
  }
  for (std::size_t i = 0; i < body_.rows.size(); ++i) {
    const Rect face = face_of(i);
    if (!in_sight(face)) {
      continue;
    }
    const ListRow& r = body_.rows[i];
    if (r.apart && spots_[i].line > 0) {
      c.line(pad, face.y - px(2) - std::round(gap / 2), inner, Colour::rule_strong);
    }
    const bool on = i == lit();
    if (on || r.marked) {
      c.fill(face, Colour::gold, px(tokens::radius::control), on ? std::uint8_t{92} : std::uint8_t{44});
    }
    if (i == over_ && !r.off) {
      c.fill(face, i == down_ ? Colour::tint_press : Colour::tint_hover, px(tokens::radius::control));
    }
    const std::uint8_t alpha = r.off ? kDim : std::uint8_t{255};
    if (has_picture(r.picture)) {
      const float in = px(3);
      put(r.picture, Rect{face.x + in, face.y + in, face.w - 2 * in, face.h - 2 * in}, alpha);
    } else {
      const float room_for = face.h - (r.value_note.empty() ? 0.0f : line - px(2));  // over how many are left
      const auto lines_for = static_cast<std::size_t>(std::clamp(std::floor((room_for - px(2)) / small), 1.0f, 4.0f));
      const Lines name = wrapped(c, r.label, TypeRole::ui_sm, face.w - 2 * px(5), lines_for);
      float ny = face.y + std::max(px(2), std::round((room_for - static_cast<float>(name.at.size()) * small) / 2));
      for (const std::string& run : name.at) {
        const float w = std::min(std::ceil(c.width(run, TypeRole::ui_sm)), face.w - 2 * px(5));
        c.text(run, TypeRole::ui_sm, face.x + std::round((face.w - w) / 2), ny, w + 1, r.off ? Colour::ink_off : Colour::ink_body);
        ny += small;
      }
    }
    if (const float left = face.right() - price_w(r) - px(7) - pay; !r.value.empty() && left >= face.x - px(4)) {
      put(body_.note_picture, Rect{left, face.bottom() + px(1) + std::round((line - pay) / 2), pay, pay}, alpha);
    }
  }
  const std::size_t over_from = c.out.items.size();
  // Over them: the focus's edge, how many are left, on a ground of its own so that it can be read on any picture, and
  // the prices.
  for (std::size_t i = 0; i < body_.rows.size(); ++i) {
    const Rect face = face_of(i);
    if (!in_sight(face)) {
      continue;
    }
    const ListRow& r = body_.rows[i];
    const bool on = i == lit();
    if (on || r.marked) {
      c.stroke(face, on ? Colour::gold_hi : Colour::gold, std::max(1.0f, px(on ? 2 : 1)), px(tokens::radius::control));
    }
    if (on) {
      c.focused(face);
    }
    if (!r.value_note.empty()) {
      const float w = std::min(std::ceil(c.width(r.value_note, TypeRole::prose)), face.w - 2 * px(4));
      const Rect behind{face.right() - w - px(7), face.bottom() - line + px(3), w + px(6), line - px(4)};
      c.fill(behind, Colour::ground_0, px(tokens::radius::control), 168);
      c.text(r.value_note, TypeRole::prose, face.right() - w - px(4), face.bottom() - line + px(1), w + 1,
             r.off ? Colour::ink_faint : Colour::ink_hi);
    }
    if (!r.value.empty()) {
      const float w = price_w(r);
      c.text(r.value, TypeRole::prose, face.right() - w - px(2), face.bottom() + px(1), w + 1,
             r.off ? Colour::ink_off : r.dear ? Colour::rot : Colour::ink_hi);
    }
  }
  const std::size_t over_to = c.out.items.size();
  c.clip = 0;
  draw_bar(c);  // in the margin, past the goods' own window

  if (told) {
    float ay = area_.bottom() + px(4);
    c.line(pad, ay, inner, Colour::rule);
    ay += px(8);
    if (at != nullptr) {
      if (pictured) {
        const Rect frame{width - pad - foot_picture, ay, foot_picture, foot_picture - px(4)};
        c.fill(frame, Colour::ground_2);
        c.stroke(frame, Colour::rule_strong, edge);
        c.stroke(Rect{frame.x + px(4), frame.y + px(4), frame.w - 2 * px(4), frame.h - 2 * px(4)}, Colour::rule, edge);
        put(at->picture, Rect{frame.x + px(8), frame.y + px(8), frame.w - 2 * px(8), frame.h - 2 * px(8)},
            at->off ? kDim : std::uint8_t{255});
      }
      if (!at->kind.empty()) {
        c.text(at->kind, TypeRole::prose, pad, ay, words_w, Colour::ink_mute);
        ay += line;
      }
      for (const ListFact& fact : at->facts) {
        c.text(fact.label, TypeRole::prose, pad, ay, words_w * 0.55f, Colour::ink_body);
        c.text(fact.value, TypeRole::prose, pad + std::round(words_w * 0.58f), ay, words_w * 0.42f, Colour::ink_hi);
        ay += line;
      }
      for (const std::string& run : wrapped(c, note_of(*at), TypeRole::prose, words_w, note_most).at) {
        c.text(run, TypeRole::prose, pad, ay, words_w + 1, at->off ? Colour::ink_mute : Colour::ink_body);
        ay += line;
      }
    }
  }
  draw_foot(c, pad);

  // In layers: what was drawn over the pictures goes after them, everything else before.
  std::vector<Item>& items = c.out.items;
  const std::vector<Item> over(items.begin() + static_cast<std::ptrdiff_t>(over_from),
                               items.begin() + static_cast<std::ptrdiff_t>(over_to));
  items.erase(items.begin() + static_cast<std::ptrdiff_t>(over_from), items.begin() + static_cast<std::ptrdiff_t>(over_to));
  draw_later();
  items.insert(items.end(), over.begin(), over.end());
}

}  // namespace grace::view
