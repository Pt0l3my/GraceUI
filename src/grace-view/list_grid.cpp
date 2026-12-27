// SPDX-License-Identifier: MIT
// list_grid.cpp: a list as a grid of pictures (list_view.h, D524; G55): a merchant's goods, arranged as a shop's window
// has them. From the top: the title; the open tab's name and what there is to pay with; the tabs, by their pictures; the
// name of the one looked at; the goods, five across or as many as the mod says, each with how many are left at its
// picture's corner and its price under it; and at the foot what else there is to know of the one looked at. Every frame,
// ground and letter here is GraceUI's own; the pictures are the mod's sheet's.
#include <algorithm>
#include <cmath>
#include <optional>

#include "cursor.h"
#include "grace/view/list_view.h"
#include "list_text.h"

namespace grace::view {
namespace {

// Of a grid at a scale of 1, as many of the display's pixels at 1080 lines as the shop's own window takes there.
constexpr float kPad = 22.0f;
constexpr float kPitchX = 104.0f;     // from one picture to the next
constexpr float kPictureSide = 96.0f;
constexpr float kPriceHigh = 28.0f;   // the price's line under it
constexpr float kTabSide = 44.0f;
constexpr float kFootPicture = 104.0f;
constexpr std::size_t kNoteMost = 3;  // lines of the note at the foot
constexpr float kMostHigh = 0.82f;    // of the display's height
constexpr std::uint8_t kDim = 96;     // a picture of something that can't be had now

}  // namespace

std::optional<Rect> ListPictures::uv(std::uint32_t number) const noexcept {
  if (texture == 0 || cell_width == 0 || cell_height == 0 || width < cell_width || height < cell_height) {
    return std::nullopt;
  }
  const std::uint32_t across = width / cell_width;
  const std::uint32_t down = height / cell_height;
  if (number >= across * down) {
    return std::nullopt;
  }
  const auto w = static_cast<float>(width);
  const auto h = static_cast<float>(height);
  return Rect{(static_cast<float>(number % across * cell_width) + 0.5f) / w,
              (static_cast<float>(number / across * cell_height) + 0.5f) / h,
              (static_cast<float>(cell_width) - 1) / w, (static_cast<float>(cell_height) - 1) / h};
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
  const std::optional<Rect> uv = number ? pictures_.uv(*number) : std::nullopt;
  if (!uv) {
    return;
  }
  const auto cw = static_cast<float>(pictures_.cell_width);
  const auto ch = static_cast<float>(pictures_.cell_height);
  const float k = std::min(box.w / cw, box.h / ch);
  const float w = cw * k;
  const float h = ch * k;
  c.image(Rect{box.x + (box.w - w) / 2, box.y + (box.h - h) / 2, w, h}, pictures_.texture, *uv, alpha);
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

  // What the player looks at: the one in focus, the one under the pointer before any press, or the one talked about.
  std::size_t looked = npos;
  if (held_) {
    looked = over_ < body_.rows.size() ? over_ : focus_ < body_.rows.size() ? focus_ : npos;
  } else {
    const auto marked = std::find_if(body_.rows.begin(), body_.rows.end(), [](const ListRow& r) { return r.marked; });
    looked = marked != body_.rows.end() ? static_cast<std::size_t>(marked - body_.rows.begin()) : npos;
  }
  const ListRow* const at = looked != npos ? &body_.rows[looked] : nullptr;

  // The title, with its picture.
  float y = px(14);
  float x = pad;
  if (has_picture(body_.picture)) {
    const float side = px(34);
    picture(c, body_.picture, Rect{x, y, side, side});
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
      const float w = std::max(px(150), std::ceil(c.width(body_.note, TypeRole::prose)) + sign + px(34));
      const Rect box{width - pad - w, y, w, sum_h};
      c.fill(box, Colour::ground_well, px(tokens::radius::control));
      c.stroke(box, Colour::rule_strong, edge, px(tokens::radius::control));
      picture(c, body_.note_picture, Rect{box.x + px(9), box.y + std::round((box.h - sign) / 2), sign, sign});
      const float said = std::ceil(c.width(body_.note, TypeRole::prose));
      c.text(body_.note, TypeRole::prose, box.right() - px(9) - said, box.y + px(3), said + 1, Colour::ink_hi);
      name_w = std::max(1.0f, inner - w - px(12));
    }
    if (open != body_.tabs.end()) {
      c.text(open->label, TypeRole::prose, pad, y + px(3), name_w, Colour::gold_name);
    }
    y += sum_h + px(8);
  }

  // The tabs, by their pictures, or by their names where there are none; the keys that turn them at both ends.
  tab_boxes_.assign(body_.tabs.size(), Rect{});
  if (!body_.tabs.empty()) {
    c.line(pad, y, inner, Colour::rule_strong);
    y += px(4);
    const float side = px(kTabSide);
    const float ends = held_ && body_.tabs.size() > 1 ? px(34) : 0.0f;
    const float each = (inner - 2 * ends) / static_cast<float>(body_.tabs.size());
    const auto cap = [&](std::string_view key, float left) {
      const float w = std::max(px(kFootCap), std::ceil(c.width(key, TypeRole::ui_sm)) + 2 * px(6));
      const Rect box{left, y + std::round((side - px(kFootCap)) / 2), w, px(kFootCap)};
      c.stroke(box, Colour::edge, edge, px(tokens::radius::control));
      const float said = std::ceil(c.width(key, TypeRole::ui_sm));
      c.text(key, TypeRole::ui_sm, box.x + std::round((w - said) / 2), box.y + std::round((box.h - small) / 2), said + 1,
             Colour::ink_hi);
    };
    if (ends > 0) {
      cap(pad_ ? "LB" : "Q", pad);
      const std::string_view last = pad_ ? "RB" : "E";
      cap(last, width - pad - std::max(px(kFootCap), std::ceil(c.width(last, TypeRole::ui_sm)) + 2 * px(6)));
    }
    for (std::size_t i = 0; i < body_.tabs.size(); ++i) {
      const ListTab& tab = body_.tabs[i];
      const Rect box{pad + ends + each * static_cast<float>(i), y, each, side};
      tab_boxes_[i] = box;
      const bool mine = tab.id == body_.tab;
      if (i == over_tab_) {
        c.fill(box, i == down_tab_ ? Colour::tint_press : Colour::tint_hover, px(tokens::radius::control));
      }
      if (has_picture(tab.picture)) {
        picture(c, tab.picture, Rect{box.x, box.y + px(2), box.w, box.h - px(4)}, mine || i == over_tab_ ? 255 : 140);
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

  // The name of the one looked at, over the goods.
  c.text(at != nullptr ? std::string_view(at->label) : std::string_view(), TypeRole::prose, pad, y, inner, Colour::ink_hi);
  y += line + px(4);

  // The foot: what else there is to know of it. As high for each of them as for the one that needs the most, so that
  // the goods stay where they are while the player looks from one to the next.
  const float foot_picture = px(kFootPicture);
  const bool pictured = std::any_of(body_.rows.begin(), body_.rows.end(), [&](const ListRow& r) { return has_picture(r.picture); });
  const float side_w = pictured ? foot_picture + px(16) : 0.0f;
  const float words_w = std::max(1.0f, inner - side_w);
  const auto note_of = [](const ListRow& r) -> const std::string& { return r.off && !r.why.empty() ? r.why : r.note; };
  float about = 0;
  for (const ListRow& r : body_.rows) {
    about = std::max(about, (r.kind.empty() ? 0.0f : line) + static_cast<float>(r.facts.size()) * line +
                                static_cast<float>(wrapped(c, note_of(r), TypeRole::prose, words_w, kNoteMost).at.size()) * line);
  }
  const bool told = about > 0;
  about = told ? std::max(about, pictured ? foot_picture : 0.0f) + 2 * px(10) : 0.0f;

  // The goods.
  const float pitch_x = std::floor(inner / static_cast<float>(body_.columns));
  const float cell = std::min(px(kPictureSide), pitch_x - px(6));
  const float pitch_y = cell + px(kPriceHigh);
  const float foot_h = foot_high(s, held_);
  const auto lines = static_cast<std::size_t>((body_.rows.size() + body_.columns - 1) / body_.columns);
  const Lines none = body_.rows.empty() ? wrapped(c, body_.empty.empty() ? std::string_view("Nothing here.") : std::string_view(body_.empty),
                                                  TypeRole::prose, inner, std::string::npos)
                                        : Lines{};
  rows_high_ = body_.rows.empty() ? static_cast<float>(none.at.size()) * line + px(8) : static_cast<float>(lines) * pitch_y;
  const float room = std::max(pitch_y, most - y - about - foot_h);
  const bool bar = rows_high_ > room + 0.5f;
  // Whole lines alone where they scroll, so that no picture is cut in two while nobody scrolls.
  const float seen = bar ? std::max(1.0f, std::floor(room / pitch_y)) * pitch_y : rows_high_;
  area_ = Rect{pad, y, inner, seen};
  height_ = y + seen + about + foot_h;
  placed_.clear();
  for (std::size_t i = 0; i < body_.rows.size(); ++i) {
    placed_.push_back(Placed{static_cast<float>(i / body_.columns) * pitch_y, pitch_y,
                             static_cast<float>(i % body_.columns) * pitch_x, pitch_x});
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

  c.out.clips.push_back(area_);
  c.clip = static_cast<std::uint16_t>(c.out.clips.size() - 1);
  float none_y = y + px(4);
  for (const std::string& run : none.at) {
    c.text(run, TypeRole::prose, pad, none_y, inner + 1, Colour::ink_mute);
    none_y += line;
  }
  const auto cells = lines * body_.columns;
  for (std::size_t i = 0; i < cells; ++i) {
    const float left = area_.x + static_cast<float>(i % body_.columns) * pitch_x;
    const float top = area_.y + static_cast<float>(i / body_.columns) * pitch_y - std::round(scroll_);
    if (top + pitch_y <= area_.y || top >= area_.bottom()) {
      continue;
    }
    const Rect face{left + std::round((pitch_x - cell) / 2), top + px(2), cell, cell - px(4)};
    c.fill(face, Colour::ground_2, px(tokens::radius::control));  // the last line's empty places too
    if (i >= body_.rows.size()) {
      continue;
    }
    const ListRow& r = body_.rows[i];
    const bool on = held_ && i == focus_;
    if (on || r.marked) {
      // A light behind it, as from the thing itself, and a gold edge.
      c.fill(face, Colour::gold, px(tokens::radius::control), on ? std::uint8_t{92} : std::uint8_t{44});
    }
    if (i == over_ && !r.off) {
      c.fill(face, i == down_ ? Colour::tint_press : Colour::tint_hover, px(tokens::radius::control));
    }
    const float in = px(3);
    if (has_picture(r.picture)) {
      picture(c, r.picture, Rect{face.x + in, face.y + in, face.w - 2 * in, face.h - 2 * in}, r.off ? kDim : std::uint8_t{255});
    } else {
      const Lines name = wrapped(c, r.label, TypeRole::ui_sm, face.w - 2 * px(6), 4);
      float ny = face.y + std::max(px(4), std::round((face.h - static_cast<float>(name.at.size()) * small) / 2));
      for (const std::string& run : name.at) {
        const float w = std::min(std::ceil(c.width(run, TypeRole::ui_sm)), face.w - 2 * px(6));
        c.text(run, TypeRole::ui_sm, face.x + std::round((face.w - w) / 2), ny, w + 1, r.off ? Colour::ink_off : Colour::ink_body);
        ny += small;
      }
    }
    if (on || r.marked) {
      c.stroke(face, on ? Colour::gold_hi : Colour::gold, std::max(1.0f, px(on ? 2 : 1)), px(tokens::radius::control));
    }
    if (on) {
      c.focused(face);
    }
    // How many are left, at the picture's corner, on a ground of its own so that it can be read on any picture.
    if (!r.value_note.empty()) {
      const float w = std::min(std::ceil(c.width(r.value_note, TypeRole::prose)), face.w - 2 * px(4));
      const Rect behind{face.right() - w - px(8), face.bottom() - line + px(2), w + px(8), line - px(2)};
      c.fill(behind, Colour::ground_0, px(tokens::radius::control), 168);
      c.text(r.value_note, TypeRole::prose, face.right() - w - px(4), face.bottom() - line, w + 1,
             r.off ? Colour::ink_faint : Colour::ink_hi);
    }
    if (!r.value.empty()) {
      const float w = std::min(std::ceil(c.width(r.value, TypeRole::prose)), face.w);
      const float vy = face.bottom() + px(2);
      const Colour ink = r.off ? Colour::ink_off : r.dear ? Colour::rot : Colour::ink_hi;
      c.text(r.value, TypeRole::prose, face.right() - w - px(2), vy, w + 1, ink);
      const float pay = std::round(line * 0.66f);
      const float px_left = face.right() - w - px(2) - px(6) - pay;
      if (px_left >= face.x - px(4)) {
        picture(c, body_.note_picture, Rect{px_left, vy + std::round((line - pay) / 2), pay, pay}, r.off ? kDim : std::uint8_t{255});
      }
    }
  }
  draw_bar(c);
  c.clip = 0;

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
        picture(c, at->picture, Rect{frame.x + px(8), frame.y + px(8), frame.w - 2 * px(8), frame.h - 2 * px(8)},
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
      for (const std::string& run : wrapped(c, note_of(*at), TypeRole::prose, words_w, kNoteMost).at) {
        c.text(run, TypeRole::prose, pad, ay, words_w + 1, at->off ? Colour::ink_mute : Colour::ink_body);
        ay += line;
      }
    }
  }
  draw_foot(c, pad);
}

}  // namespace grace::view
