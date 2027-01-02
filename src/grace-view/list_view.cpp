// SPDX-License-Identifier: MIT
// list_view.cpp: a list on a mod's own panel (list_view.h).
#include "grace/view/list_view.h"

#include <algorithm>
#include <cmath>
#include <utility>

#include "cursor.h"
#include "grace/view/text_field.h"
#include "list_text.h"

namespace grace::view {
namespace {

using protocol::Json;
namespace size = tokens::size;

std::size_t characters(std::string_view text) noexcept {
  return static_cast<std::size_t>(std::count_if(text.begin(), text.end(), [](char c) {
    return (static_cast<unsigned char>(c) & 0xC0u) != 0x80u;
  }));
}

bool list_id(std::string_view id) noexcept {
  return !id.empty() && id.size() <= 64 && std::all_of(id.begin(), id.end(), [](char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' || c == '_' ||
           c == '-' || c == ':';
  });
}

// One member's words: absent is empty; a line break or a tab in them is a space.
bool words(const Json& at, const char* name, std::size_t most, std::string& out, const std::string& where,
           std::string& why) {
  const auto found = at.find(name);
  if (found == at.end()) {
    return true;
  }
  if (!found->is_string()) {
    why = where + name + ": not text";
    return false;
  }
  out = found->get<std::string>();
  if (characters(out) > most) {
    why = where + name + ": longer than " + std::to_string(most) + " characters";
    return false;
  }
  for (char& c : out) {
    if (static_cast<unsigned char>(c) < 0x20 || c == 0x7F) {
      c = ' ';
    }
  }
  return true;
}

bool named(const Json& at, std::string& out, const std::string& where, std::string& why) {
  const auto found = at.find("id");
  if (found == at.end() || !found->is_string() || !list_id(found->get_ref<const std::string&>())) {
    why = where + "id: 1 to 64 letters, digits, '.', '_', '-' and ':'";
    return false;
  }
  out = found->get<std::string>();
  return true;
}

bool yes(const Json& at, const char* name, bool& out, const std::string& where, std::string& why) {
  const auto found = at.find(name);
  if (found == at.end()) {
    return true;
  }
  if (!found->is_boolean()) {
    why = where + name + ": not true or false";
    return false;
  }
  out = found->get<bool>();
  return true;
}

template <class T, class Read>
bool each(const Json& at, const char* name, std::size_t most, std::vector<T>& out, std::string& why, Read read) {
  const auto found = at.find(name);
  if (found == at.end()) {
    return true;
  }
  if (!found->is_array() || found->size() > most) {
    why = std::string(name) + ": not a list of " + std::to_string(most) + " at the most";
    return false;
  }
  for (std::size_t i = 0; i < found->size(); ++i) {
    const std::string where = std::string(name) + "[" + std::to_string(i) + "].";
    const Json& one = (*found)[i];
    if (!one.is_object()) {
      why = where.substr(0, where.size() - 1) + ": not an object";
      return false;
    }
    T made;
    if (!read(one, made, where)) {
      return false;
    }
    if (std::any_of(out.begin(), out.end(), [&](const T& other) { return other.id == made.id; })) {
      why = where + "id: another has it already";
      return false;
    }
    out.push_back(std::move(made));
  }
  return true;
}

}  // namespace

Lines wrapped(const Cursor& c, std::string_view text, TypeRole role, float w, std::size_t most) {
  Lines out;
  if (text.empty()) {
    return out;
  }
  if (c.width(text, role) <= w + 0.5f) {
    out.at.emplace_back(text);
    return out;
  }
  const TextField field(std::string(text), text.size() + 4);
  const auto measured = [&](std::string_view run) { return c.width(run, role); };
  std::vector<TextField::Line> lines = field.wrap(w, measured);
  keep_last_word_company(field.text(), lines, w, measured);
  for (const TextField::Line& line : lines) {
    const bool last = out.at.size() + 1 == most;
    std::string run = field.text().substr(line.begin, last ? std::string::npos : line.end - line.begin);
    run.erase(run.find_last_not_of(' ') + 1);
    out.at.push_back(std::move(run));
    if (last) {
      break;
    }
  }
  return out;
}

namespace {

// The number of a picture in the sheet; which there are, only the drawing knows.
bool numbered(const Json& at, const char* name, std::optional<std::uint32_t>& out, const std::string& where,
              std::string& why) {
  const auto found = at.find(name);
  if (found == at.end()) {
    return true;
  }
  if (!found->is_number_unsigned() || found->get<std::uint64_t>() > 0xFFFFu) {
    why = where + name + ": not a picture's number";
    return false;
  }
  out = found->get<std::uint32_t>();
  return true;
}

bool grid_of(const Json& at, ListBody& out, std::string& why) {
  if (const auto layout = at.find("layout"); layout != at.end()) {
    if (!layout->is_string() || (*layout != "rows" && *layout != "grid")) {
      why = "layout: not rows or grid";
      return false;
    }
    out.grid = *layout == "grid";
  }
  if (const auto columns = at.find("columns"); columns != at.end()) {
    if (!columns->is_number_unsigned() || columns->get<std::uint64_t>() < kListColumnsMin ||
        columns->get<std::uint64_t>() > kListColumnsMax) {
      why = "columns: not 3 to 8";
      return false;
    }
    out.columns = columns->get<std::uint32_t>();
  }
  return numbered(at, "picture", out.picture, "", why) && numbered(at, "note_picture", out.note_picture, "", why);
}

bool facts_of(const Json& at, std::vector<ListFact>& out, const std::string& where, std::string& why) {
  const auto found = at.find("facts");
  if (found == at.end()) {
    return true;
  }
  if (!found->is_array() || found->size() > kListFactsMax) {
    why = where + "facts: not a list of " + std::to_string(kListFactsMax) + " at the most";
    return false;
  }
  for (const Json& one : *found) {
    ListFact fact;
    if (!one.is_object()) {
      why = where + "facts: not objects";
      return false;
    }
    if (!words(one, "label", 40, fact.label, where + "facts.", why) ||
        !words(one, "value", 40, fact.value, where + "facts.", why)) {
      return false;
    }
    out.push_back(std::move(fact));
  }
  return true;
}

bool within(const Rect& r, float x, float y) noexcept {
  return r.w > 0 && r.h > 0 && x >= r.x && x < r.right() && y >= r.y && y < r.bottom();
}

}  // namespace

bool read_list(std::string_view json, ListBody& out, std::string& why) {
  if (json.size() > kListBytesMax) {
    why = "longer than " + std::to_string(kListBytesMax) + " bytes";
    return false;
  }
  const Json at = Json::parse(json, nullptr, false);
  if (at.is_discarded() || !at.is_object()) {
    why = "not a JSON object";
    return false;
  }
  ListBody made;
  const bool read =
      words(at, "title", 80, made.title, "", why) && words(at, "note", 40, made.note, "", why) &&
      words(at, "text", kListTextMax, made.text, "", why) && yes(at, "back", made.back, "", why) &&
      yes(at, "choose", made.choose, "", why) && words(at, "press", 24, made.press, "", why) &&
      grid_of(at, made, why) &&
      words(at, "tab", 64, made.tab, "", why) && words(at, "empty", 200, made.empty, "", why) &&
      each(at, "tabs", made.grid ? kListGridTabsMax : kListTabsMax, made.tabs, why,
           [&](const Json& one, ListTab& tab, const std::string& where) {
             return named(one, tab.id, where, why) && words(one, "label", 24, tab.label, where, why) &&
                    numbered(one, "picture", tab.picture, where, why);
           }) &&
      each(at, "rows", kListRowsMax, made.rows, why, [&](const Json& one, ListRow& row, const std::string& where) {
        if (!named(one, row.id, where, why) || !words(one, "label", 200, row.label, where, why) ||
            !words(one, "note", 400, row.note, where, why) || !words(one, "value", 24, row.value, where, why) ||
            !words(one, "value_note", 40, row.value_note, where, why) || !words(one, "why", 120, row.why, where, why) ||
            !yes(one, "off", row.off, where, why) || !yes(one, "marked", row.marked, where, why) ||
            !yes(one, "dear", row.dear, where, why) || !yes(one, "press", row.press, where, why) ||
            !words(one, "press_word", 24, row.press_word, where, why) || !yes(one, "apart", row.apart, where, why) ||
            !words(one, "kind", 60, row.kind, where, why) ||
            !numbered(one, "picture", row.picture, where, why) || !facts_of(one, row.facts, where, why)) {
          return false;
        }
        if (row.label.empty()) {
          why = where + "label: empty";
          return false;
        }
        if (const auto icon = one.find("icon"); icon != one.end()) {
          protocol::Icon which{};
          if (!icon->is_string() || !protocol::from_string(icon->get_ref<const std::string&>(), which)) {
            why = where + "icon: not one of GraceUI's";
            return false;
          }
          row.icon = which;
        }
        return true;
      });
  if (!read) {
    return false;
  }
  if (made.title.empty()) {
    why = "title: empty";
    return false;
  }
  if (made.grid && !made.text.empty()) {
    why = "text: a grid has none";
    return false;
  }
  if (!made.tabs.empty() && std::none_of(made.tabs.begin(), made.tabs.end(),
                                         [&](const ListTab& tab) { return tab.id == made.tab; })) {
    why = "tab: not one of tabs";
    return false;
  }
  out = std::move(made);
  return true;
}

void ListView::set(ListBody body) {
  const std::string kept = focus_ < body_.rows.size() ? body_.rows[focus_].id : std::string();
  const std::string pressed = down_ < body_.rows.size() ? body_.rows[down_].id : std::string();
  const std::string pressed_tab = down_tab_ < body_.tabs.size() ? body_.tabs[down_tab_].id : std::string();
  const std::string word(press_word(focus_));
  const std::string pressed_word(press_word(down_));
  const std::string under = over_ < body_.rows.size() ? body_.rows[over_].id : std::string();
  const std::string under_tab = over_tab_ < body_.tabs.size() ? body_.tabs[over_tab_].id : std::string();
  const bool first = body_.rows.empty() || body_.tab != body.tab || turned_;
  const bool said_anew = body_.text != body.text;
  const bool in_column = column_for_ == focus_;
  column_for_ = npos;
  const bool in_sight = focus_ < placed_.size() && placed_[focus_].y + 0.5f >= scroll_ &&
                        placed_[focus_].y + placed_[focus_].h <= scroll_ + area_.h + 0.5f;
  const auto same_ids = [](const auto& a, const auto& b) {
    return std::equal(a.begin(), a.end(), b.begin(), b.end(), [](const auto& x, const auto& y) { return x.id == y.id; });
  };
  // Where the rows and the tabs were drawn says nothing of others: until they are laid out, no press finds one.
  if (!same_ids(body_.rows, body.rows)) {
    placed_.clear();
  }
  if (!same_ids(body_.tabs, body.tabs)) {
    tab_boxes_.clear();
  }
  turned_ = false;
  had_keys_ = held_ || (had_keys_ && body_.grid == body.grid && body_.title == body.title);
  body_ = std::move(body);
  find_spots();
  const auto at = [](const auto& all, const std::string& id) {
    const auto found = std::find_if(all.begin(), all.end(), [&](const auto& one) { return one.id == id; });
    return id.empty() || found == all.end() ? npos : static_cast<std::size_t>(found - all.begin());
  };
  // What the pointer was on stays lit, though the host asks again where the pointer lies now (pointer_rests): a price or
  // a picture that comes must not make the light come and go under a hand that is still (D554).
  over_ = at(body_.rows, under);
  over_tab_ = at(body_.tabs, under_tab);
  if (at(body_.rows, looked_at_) == npos) {
    looked_at_.clear();
  }
  if (body_.press.empty()) {
    button_ = Rect{};
    over_button_ = down_button_ = false;
  }
  down_ = at(body_.rows, pressed);  // a press goes on over a new price, on its own row wherever that is now
  // ... but not over another word on the button: that was no press of what it says now (D556).
  if (down_ != npos && press_word(down_) != pressed_word) {
    down_ = npos;
  }
  if (const std::size_t same = at(body_.rows, kept); same != npos && press_word(same) != word) {
    down_button_ = false;
    settled_ = now_ + kSettleMs;
  }
  down_tab_ = at(body_.tabs, pressed_tab);
  dragging_ = dragging_ && !first;
  if (said_anew) {  // read from its first word, as far as the focus lets it
    scroll_ = 0;
    follow_ = true;
  }
  const auto marked = std::find_if(body_.rows.begin(), body_.rows.end(), [](const ListRow& r) { return r.marked; });
  if (!held_ && looked_at_.empty() && marked != body_.rows.end()) {
    // Nobody has moved a focus that nobody sees: it waits on the one talked about, which is kept in sight.
    const auto to = static_cast<std::size_t>(marked - body_.rows.begin());
    follow_ = follow_ || first || to != focus_ || marked->id != kept || body_.grid;
    scroll_ = first ? 0 : scroll_;
    focus_ = to;
    return;
  }
  if (const std::size_t same = at(body_.rows, kept); same != npos) {
    // Another tab has it elsewhere, or rows before it came or went: it stays in sight if it was, and a tab opens on it.
    scroll_ = first ? 0 : scroll_;
    // In a grid its place hangs on more than its number: a sort that comes moves it, or makes every line higher (D547).
    follow_ = follow_ || first || ((same != focus_ || body_.grid) && in_sight);
    focus_ = same;
    column_for_ = in_column ? same : npos;
    return;
  }
  // The row in focus is gone: what was pressed for it is not for the one that comes in its place (D546).
  down_button_ = false;
  if (!kept.empty()) {
    settled_ = now_ + kSettleMs;
  }
  // Another tab's, another question's, or the first of all: from its top, on the one talked about if there is one.
  if (first || said_anew) {
    scroll_ = 0;
    focus_ = marked != body_.rows.end() ? static_cast<std::size_t>(marked - body_.rows.begin()) : 0;
  } else {
    focus_ = body_.rows.empty() ? 0 : std::min(focus_, body_.rows.size() - 1);
  }
  follow_ = true;
}

void ListView::set_held(bool held) noexcept {
  if (held_ == held) {
    return;
  }
  if (!held && body_.grid && over_ < body_.rows.size()) {
    focus_ = over_;  // the one under the mouse was named and told of: it still is, and the keys go on from it
    column_for_ = npos;
  }
  held_ = held;
  had_keys_ = had_keys_ || held;
  keys_lead_ = false;
  follow_ = follow_ || held;
  forget_pointer();
}

void ListView::set_pointed(bool pointed) noexcept {
  if (pointed_ == pointed) {
    return;
  }
  pointed_ = pointed;
  if (!held_) {
    forget_pointer();
  }
}

// Whoever had the pointer: what was under it, or half pressed by it, is nothing to the next.
void ListView::forget_pointer() noexcept {
  over_ = down_ = npos;
  over_tab_ = down_tab_ = npos;
  over_button_ = down_button_ = dragging_ = false;
  button_ = Rect{};
  looked_at_.clear();
}

std::string_view ListView::focused() const noexcept {
  const std::size_t row = lit();
  return row != npos ? std::string_view(body_.rows[row].id) : std::string_view();
}

std::size_t ListView::lit() const noexcept {
  const auto here = [this](std::size_t row) { return row < body_.rows.size() ? row : npos; };
  if (held_) {
    return here(focus_);
  }
  if (!pointed_ || (!body_.choose && !body_.grid)) {
    return npos;  // rows that nothing presses and that tell nothing more when looked at (D529)
  }
  return over_ < body_.rows.size() ? over_ : looked_at_.empty() ? npos : here(focus_);
}

void ListView::keep_scroll() noexcept {
  scroll_ = std::clamp(scroll_, 0.0f, std::max(0.0f, rows_high_ - area_.h));
}

void ListView::show_focus() {
  if (focus_ >= placed_.size()) {
    return;
  }
  const Placed& p = placed_[focus_];
  if (p.h > area_.h + 0.5f && !body_.grid) {
    scroll_ = std::clamp(scroll_, p.y, p.y + p.h - area_.h);  // higher than the window: from the end it was come to
    keep_scroll();
    return;
  }
  scroll_ = std::min(scroll_, focus_ == 0 ? 0.0f : p.y);  // the first row brings the words over it along
  scroll_ = std::max(scroll_, p.y + p.h - area_.h);
  keep_scroll();
}

// Up or Down where the row in focus, or the question over the first one, goes on past the window: that is read first, and
// the focus stays (D536). False where there is nothing more of it that way.
bool ListView::read_on(int by) {
  if (body_.grid || focus_ >= placed_.size()) {
    return false;
  }
  const Placed& p = placed_[focus_];
  const float top = focus_ == 0 ? 0.0f : p.y;  // the question is the first row's
  const float end = p.y + p.h;
  const float step = std::max(1.0f, std::round(area_.h * 0.6f));
  if (by < 0 && scroll_ > top + 0.5f && end > scroll_) {
    scroll_ = std::max(top, scroll_ - step);
  } else if (by > 0 && end > scroll_ + area_.h + 0.5f && top < scroll_ + area_.h) {
    scroll_ = std::min(end - area_.h, scroll_ + step);
  } else {
    return false;
  }
  follow_ = false;
  keep_scroll();
  return true;
}

void ListView::move(int by) {
  if (body_.rows.empty() || read_on(by)) {
    return;
  }
  const auto last = static_cast<std::ptrdiff_t>(body_.rows.size()) - 1;
  std::ptrdiff_t to = static_cast<std::ptrdiff_t>(focus_) + by;
  if (const auto across = static_cast<std::ptrdiff_t>(body_.columns); body_.grid && by % across == 0) {
    // Lines up or down: in its own column for as many as there are, and to the last of a line that is too short for it.
    const Spot at = spots_[focus_];
    column_ = column_for_ == focus_ ? column_ : at.column;
    const auto line = static_cast<std::uint32_t>(
        std::clamp<std::ptrdiff_t>(static_cast<std::ptrdiff_t>(at.line) + by / across, 0, static_cast<std::ptrdiff_t>(lines_) - 1));
    const auto past = std::partition_point(spots_.begin(), spots_.end(), [&](const Spot& s) {
      return s.line < line || (s.line == line && s.column <= column_);
    });
    to = past - spots_.begin() - 1;  // one at the least: every line has a first
    column_for_ = static_cast<std::size_t>(to);
  } else {
    column_for_ = npos;
  }
  focus_ = static_cast<std::size_t>(std::clamp<std::ptrdiff_t>(to, 0, last));
  follow_ = true;
  show_focus();
}

// Where each picture of a grid stands: one after another across, and a sort's first on a line of its own.
void ListView::find_spots() {
  spots_.clear();
  lines_ = 0;
  if (!body_.grid) {
    return;
  }
  spots_.reserve(body_.rows.size());
  std::uint32_t column = body_.columns;
  for (const ListRow& r : body_.rows) {
    if (column >= body_.columns || r.apart) {
      ++lines_;
      column = 0;
    }
    spots_.push_back(Spot{lines_ - 1, column++});
  }
}

void ListView::turn(int by, ListAnswer& out) {
  if (body_.tabs.size() < 2) {
    return;
  }
  const auto open = std::find_if(body_.tabs.begin(), body_.tabs.end(),
                                 [&](const ListTab& tab) { return tab.id == body_.tab; });
  const auto count = static_cast<std::ptrdiff_t>(body_.tabs.size());
  const std::ptrdiff_t to = std::clamp<std::ptrdiff_t>((open - body_.tabs.begin()) + by, 0, count - 1);
  const std::string& id = body_.tabs[static_cast<std::size_t>(to)].id;
  if (id != body_.tab) {
    body_.tab = id;  // at once: the mod's rows for it follow
    turned_ = true;
    out = {ListAnswer::Kind::tab, id};
  }
}

bool ListView::may_press(std::size_t row) const noexcept {
  return row < body_.rows.size() && !body_.rows[row].off && body_.rows[row].press && body_.choose;
}

std::string_view ListView::press_word(std::size_t row) const noexcept {
  return row < body_.rows.size() && !body_.rows[row].press_word.empty() ? body_.rows[row].press_word : body_.press;
}

std::size_t ListView::looked() const noexcept {
  // In a grid the one under the mouse is named and told of under the goods, before any press.
  if (body_.grid && over_ < body_.rows.size()) {
    return over_;
  }
  if (!held_ && looked_at_.empty()) {
    return npos;  // with the pointer alone there is no focus to see before the first click
  }
  return focus_ < body_.rows.size() ? focus_ : npos;
}

ListAnswer ListView::press(std::size_t row) const {
  if (!may_press(row)) {
    return {};
  }
  return {ListAnswer::Kind::row, body_.rows[row].id};
}

ListAnswer ListView::input(const Input& in) {
  ListAnswer out;
  if (!held_) {
    return out;
  }
  pad_ = in.pad;
  if (body_.grid) {
    // The one under the mouse is the one named and told about, so a key goes on from it, and Enter chooses it; from then
    // on what the keys move to is looked at, not what a resting mouse lies on.
    const bool scrolls = in.key == Key::scroll_up || in.key == Key::scroll_down;
    if (over_ < body_.rows.size() && !scrolls && in.key != Key::back) {
      focus_ = over_;
    }
    over_ = npos;
    keys_lead_ = true;
  }
  // How many rows a page is: those that can be seen, less one to read on from.
  const auto seen = static_cast<int>(std::count_if(placed_.begin(), placed_.end(), [&](const Placed& p) {
    return p.y + 0.5f >= scroll_ && p.y + p.h <= scroll_ + area_.h + 0.5f;
  }));
  const int across = body_.grid ? static_cast<int>(body_.columns) : 1;
  const int lines_seen = !body_.grid ? seen : line_high_ > 0 ? static_cast<int>(area_.h / line_high_ + 0.5f) : 1;
  const int page = std::max(1, lines_seen - 1) * across;
  looked_at_.clear();  // the keys have the focus now: the mouse begins anew with a look
  if (in.key != Key::activate) {
    settled_ = now_;  // the player has looked
  }
  switch (in.key) {
    case Key::up: move(-across); break;
    case Key::down: move(across); break;
    case Key::previous: move(-1); break;
    case Key::next: move(1); break;
    case Key::previous_page: move(-page); break;
    case Key::next_page: move(page); break;
    case Key::left:
    case Key::right:
      if (body_.grid) {  // through the goods, from one line's end to the next one's start; the tabs have their own keys
        move(in.key == Key::left ? -1 : 1);
        break;
      }
      [[fallthrough]];
    case Key::previous_tab:
    case Key::next_tab:
      if (!in.repeat) {
        turn(in.key == Key::left || in.key == Key::previous_tab ? -1 : 1, out);
      }
      break;
    case Key::activate:
      if (in.repeat || settling()) {
        break;
      }
      if (!body_.grid && focus_ < placed_.size() &&
          (placed_[focus_].y + placed_[focus_].h <= scroll_ || placed_[focus_].y >= scroll_ + area_.h)) {
        show_focus();  // out of sight, by the wheel or for the question's beginning: seen first, then chosen (D536)
        break;
      }
      out = press(focus_);
      break;
    case Key::back:
      if (!in.repeat && body_.back) {
        out.kind = ListAnswer::Kind::back;
      }
      break;
    case Key::scroll_up:
    case Key::scroll_down:
      scroll_ += (in.key == Key::scroll_up ? -1.0f : 1.0f) * (line_high_ > 0 ? line_high_ : std::round(32 * scale_));
      follow_ = false;
      keep_scroll();
      break;
    default: break;
  }
  return out;
}

std::size_t ListView::row_at(float x, float y) const noexcept {
  if (!within(area_, x, y) || within(bar_, x, y)) {  // the bar's part of it is the bar's
    return npos;
  }
  const float at = y - area_.y + scroll_;
  for (std::size_t i = 0; i < placed_.size(); ++i) {
    const Placed& p = placed_[i];
    if (at >= p.y && at < p.y + p.h && (p.w <= 0 || (x >= area_.x + p.x && x < area_.x + p.x + p.w))) {
      return i;
    }
  }
  return npos;
}

std::size_t ListView::tab_at(float x, float y) const noexcept {
  for (std::size_t i = 0; i < tab_boxes_.size(); ++i) {
    if (within(tab_boxes_[i], x, y)) {
      return i;
    }
  }
  return npos;
}

void ListView::pointer_rests(bool on, float x, float y) {
  if (!keys_lead_) {
    pointer(on ? Pointer{Pointer::Kind::move, x, y} : Pointer{Pointer::Kind::leave});
  }
}

ListAnswer ListView::pointer(const Pointer& p) {
  ListAnswer out;
  if (!held_ && !pointed_) {
    return out;
  }
  keys_lead_ = false;
  const float room = std::max(0.0f, rows_high_ - area_.h);
  switch (p.kind) {
    case Pointer::Kind::leave:
      over_ = over_tab_ = npos;
      over_button_ = false;
      break;
    case Pointer::Kind::move:
      if (dragging_) {
        const float way = std::max(1.0f, bar_.h - thumb_.h);
        scroll_ = (p.y - drag_from_ - bar_.y) / way * room;
        scroll_ = line_high_ > 0 ? std::round(scroll_ / line_high_) * line_high_ : scroll_;
        follow_ = false;
        keep_scroll();
        break;
      }
      over_ = row_at(p.x, p.y);
      over_tab_ = tab_at(p.x, p.y);
      over_button_ = within(button_, p.x, p.y);
      break;
    case Pointer::Kind::wheel:
      if (line_high_ > 0) {
        wheel_ += p.wheel;
        const float lines = std::trunc(wheel_);
        wheel_ -= lines;
        scroll_ -= lines * line_high_;
      } else {
        scroll_ -= p.wheel * std::round(3 * 24 * scale_);
      }
      follow_ = false;
      keep_scroll();
      over_ = row_at(p.x, p.y);
      break;
    case Pointer::Kind::press:
      if (p.button != kButtonLeft) {
        break;
      }
      if (within(bar_, p.x, p.y)) {
        dragging_ = true;
        drag_from_ = p.y >= thumb_.y && p.y < thumb_.bottom() ? p.y - thumb_.y : thumb_.h / 2;
        return pointer(Pointer{Pointer::Kind::move, p.x, p.y});
      }
      over_button_ = within(button_, p.x, p.y);
      down_button_ = over_button_ && !settling() && focus_ < body_.rows.size() && (held_ || !looked_at_.empty());
      down_for_ = down_button_ ? body_.rows[focus_].id : std::string();
      over_ = down_ = row_at(p.x, p.y);
      over_tab_ = down_tab_ = tab_at(p.x, p.y);
      if (down_ != npos) {
        focus_ = down_;
        column_for_ = npos;  // its own column from here on
      }
      break;
    case Pointer::Kind::release:
      if (p.button != kButtonLeft) {
        break;
      }
      if (!dragging_ && down_button_ && within(button_, p.x, p.y)) {
        if (focus_ < body_.rows.size() && body_.rows[focus_].id == down_for_) {
          out = press(focus_);
        }
        looked_at_.clear();
      } else if (!dragging_ && down_ != npos && down_ == row_at(p.x, p.y)) {
        // With a button the first click is a look, and the second on the same row its press (D541).
        const bool looks = !body_.press.empty() && body_.rows[down_].id != looked_at_;
        if (looks) {
          looked_at_ = body_.rows[down_].id;
        } else {
          out = press(down_);
          looked_at_.clear();
        }
      } else if (!dragging_ && down_tab_ < body_.tabs.size() && down_tab_ == tab_at(p.x, p.y) &&
                 body_.tabs[down_tab_].id != body_.tab) {
        body_.tab = body_.tabs[down_tab_].id;
        turned_ = true;
        out = {ListAnswer::Kind::tab, body_.tab};
      }
      dragging_ = false;
      down_button_ = false;
      down_ = down_tab_ = npos;
      break;
  }
  return out;
}

std::optional<Rect> ListView::row_box(std::string_view id) const {
  for (std::size_t i = 0; i < placed_.size() && i < body_.rows.size(); ++i) {
    if (body_.rows[i].id == id) {
      const float top = std::max(area_.y, area_.y + placed_[i].y - scroll_);
      const float bottom = std::min(area_.bottom(), area_.y + placed_[i].y + placed_[i].h - scroll_);
      const Placed& p = placed_[i];
      const Rect box = p.w > 0 ? Rect{area_.x + p.x, top, p.w, bottom - top}
                               : Rect{area_.x, top, area_.w - thumb_.w, bottom - top};
      return bottom > top ? std::optional<Rect>(box) : std::nullopt;
    }
  }
  return std::nullopt;
}

std::optional<Rect> ListView::button_box() const {
  return button_.w > 0 ? std::optional<Rect>(button_) : std::nullopt;
}

std::optional<Rect> ListView::tab_box(std::string_view id) const {
  for (std::size_t i = 0; i < tab_boxes_.size() && i < body_.tabs.size(); ++i) {
    if (body_.tabs[i].id == id) {
      return tab_boxes_[i].w > 0 ? std::optional<Rect>(tab_boxes_[i]) : std::nullopt;  // none past a strip's end
    }
  }
  return std::nullopt;
}

void ListView::layout(float width, float most, float scale, const Fonts& fonts, DisplayList& out) {
  out.clear();
  out.generation = fonts.generation;
  width_ = width;
  scale_ = scale;
  const float s = scale;
  const auto px = [s](float v) { return std::round(v * s); };
  out.clips.push_back(Rect{0, 0, width, std::max(most, 1.0f)});
  Cursor c{out, fonts, s};
  const float pad = px(20);
  const float gap = px(8);
  const float edge = std::max(1.0f, px(tokens::kGrace.size.edge_width));
  const float inner = std::max(1.0f, width - 2 * pad);
  const float line = std::round(line_height(TypeRole::ui, s));
  const float small = std::round(line_height(TypeRole::ui_sm, s));

  // The ground and its edge go under everything, once the height is known (close).
  c.fill(Rect{}, Colour::ground_1);
  c.stroke(Rect{}, Colour::rule_strong, edge);
  if (body_.grid) {
    layout_grid(c, most);
    close(out);
    return;
  }
  line_high_ = 0;

  // Its title, and the note at the end of the line.
  float y = px(16);
  const float title_h = std::round(line_height(TypeRole::display_md, s));
  const float note_w = body_.note.empty() ? 0.0f : std::ceil(c.width(body_.note, TypeRole::ui));
  c.text(body_.title, TypeRole::display_md, pad, y, inner - (note_w > 0 ? note_w + px(16) : 0.0f), Colour::ink_hi);
  if (note_w > 0) {
    c.text(body_.note, TypeRole::ui, width - pad - note_w, y + std::round((title_h - line) / 2), note_w + 1, Colour::gold);
  }
  y += title_h + px(6);

  // Its tabs, on a second line where one can't hold them.
  tab_boxes_.assign(body_.tabs.size(), Rect{});
  if (!body_.tabs.empty()) {
    const float tab_h = px(32);
    float x = pad;
    for (std::size_t i = 0; i < body_.tabs.size(); ++i) {
      const ListTab& tab = body_.tabs[i];
      const float w = std::min(std::ceil(c.width(tab.label, TypeRole::tab)), inner);
      if (x > pad && x + w > width - pad + 0.5f) {
        x = pad;
        y += tab_h;
      }
      const bool open = tab.id == body_.tab;
      const bool over = i == over_tab_;
      const Rect box{x - gap, y, w + 2 * gap, tab_h};
      tab_boxes_[i] = box;
      if (over) {
        c.fill(box, i == down_tab_ ? Colour::tint_press : Colour::tint_hover, px(tokens::radius::control));
      }
      c.text(tab.label, TypeRole::tab, x, y + std::round((tab_h - line_height(TypeRole::tab, s)) / 2), w + 1,
             open ? Colour::gold : over ? Colour::ink_hi : Colour::ink_mute);
      if (open) {
        c.fill(Rect{x, y + tab_h - px(2), w, px(2)}, Colour::gold);
      }
      x += w + px(24);
    }
    y += tab_h;
  }
  c.line(pad, y, inner, Colour::rule);
  y += px(6);

  // The keys' words, while it holds the input, or the room for them.
  const float foot_h = foot_high(s, has_foot_room(), has_button());

  // Its rows: measured first, so that its own height is known, then drawn in their window.
  const bool icons = std::any_of(body_.rows.begin(), body_.rows.end(), [](const ListRow& r) { return r.icon.has_value(); });
  const float icon = px(20);
  const float row_pad = px(12);
  const float words_x = pad - row_pad + row_pad + (icons ? icon + px(12) : 0.0f);
  float values_w = 0;
  for (const ListRow& r : body_.rows) {
    values_w = std::max({values_w, std::ceil(c.width(r.value, TypeRole::num)), std::ceil(c.width(r.value_note, TypeRole::ui_sm))});
  }
  values_w = std::min(values_w, inner / 2);
  struct Drawn {
    Lines label;
    Lines note;
  };
  // What is asked goes over the rows and scrolls with them, so that no word of it is ever cut.
  Lines said;
  Lines none;
  const auto measure_rows = [&](float words_w, float whole_w, std::vector<Drawn>& drawn) {
    drawn.clear();
    placed_.clear();
    said = wrapped(c, body_.text, TypeRole::ui, whole_w, std::string::npos);
    none = body_.rows.empty() && (said.at.empty() || !body_.empty.empty())
               ? wrapped(c, body_.empty.empty() ? std::string_view("Nothing here.") : std::string_view(body_.empty),
                         TypeRole::ui, whole_w, std::string::npos)
               : Lines{};
    float at = (said.at.empty() ? 0.0f : static_cast<float>(said.at.size()) * line + 2 * px(7)) +
               (none.at.empty() ? 0.0f : static_cast<float>(none.at.size()) * line + 2 * px(7));
    for (const ListRow& r : body_.rows) {
      Drawn d;
      d.label = wrapped(c, r.label, TypeRole::ui, words_w, std::string::npos);  // whole, as everything in it (D536)
      d.note = wrapped(c, r.off && !r.why.empty() ? r.why : r.note, TypeRole::ui_sm, words_w, std::string::npos);
      const float left = static_cast<float>(d.label.at.size()) * line + static_cast<float>(d.note.at.size()) * small;
      const float right = (r.value.empty() ? 0.0f : line) + (r.value_note.empty() ? 0.0f : small);
      const float h = std::max(px(size::row_compact), std::max(left, right) + 2 * px(7));
      placed_.push_back(Placed{at, h});
      at += h;
      drawn.push_back(std::move(d));
    }
    return at;
  };
  const float value_gap = values_w > 0 ? values_w + px(16) : 0.0f;
  std::vector<Drawn> drawn;
  rows_high_ = measure_rows(inner - (words_x - pad) - value_gap, inner, drawn);
  const float room = std::max(px(size::row_compact), most - y - foot_h);
  const bool bar = rows_high_ > room + 0.5f;
  const float bar_w = bar ? px(14) : 0.0f;
  if (bar) {
    rows_high_ = measure_rows(inner - (words_x - pad) - value_gap - bar_w, inner - bar_w, drawn);
  }
  area_ = Rect{pad - row_pad, y, inner + 2 * row_pad, std::min(rows_high_, room)};
  height_ = y + area_.h + foot_h;
  keep_scroll();
  if (follow_) {
    show_focus();
    follow_ = false;
  }
  place_bar(c, bar, bar_w, width);
  out.clips.push_back(Rect{0, area_.y, width, area_.h});  // not at its sides, where the lit row's soft edge is (D544)
  c.clip = 1;
  float over_rows = area_.y - std::round(scroll_);
  for (const auto& [lines, ink] : {std::pair(&said, Colour::ink_body), std::pair(&none, Colour::ink_mute)}) {
    if (lines->at.empty()) {
      continue;
    }
    over_rows += px(7);
    for (const std::string& run : lines->at) {
      if (over_rows + line > area_.y && over_rows < area_.bottom()) {
        c.text(run, TypeRole::ui, pad, over_rows, inner - bar_w + 1, ink);
      }
      over_rows += line;
    }
    over_rows += px(7);
  }
  for (std::size_t i = 0; i < body_.rows.size(); ++i) {
    const ListRow& r = body_.rows[i];
    const Rect box{area_.x, area_.y + placed_[i].y - std::round(scroll_), area_.w - bar_w, placed_[i].h};
    if (box.bottom() <= area_.y || box.y >= area_.bottom()) {
      continue;
    }
    const bool on = i == lit();
    const bool pressed = !r.off && i == down_ && i == over_;
    if (pressed) {
      c.fill(box, Colour::tint_press);
    } else if (on) {
      c.fill(box, Colour::tint_select);
    } else if (i == over_ && !r.off) {
      c.fill(box, Colour::tint_hover);
    }
    if (on) {
      c.fill(Rect{box.x, box.y, px(3), box.h}, Colour::gold);
      c.focused(box);
    }
    if (i > 0 || !said.at.empty()) {
      c.line(box.x + row_pad, box.y, box.w - 2 * row_pad, Colour::rule);
    }
    const Colour ink = r.off ? Colour::ink_off : r.marked ? Colour::gold : on || i == over_ ? Colour::ink_hi : Colour::ink_body;
    const Colour under = r.off ? Colour::ink_faint : Colour::ink_mute;
    float ty = box.y + px(7);
    if (r.icon) {
      c.icon(*r.icon, pad, ty + std::round((line - icon) / 2), icon, r.off ? Colour::ink_off : r.marked ? Colour::gold : Colour::ink_mute);
    }
    const float words_w = inner - (words_x - pad) - value_gap - bar_w;
    for (const std::string& run : drawn[i].label.at) {
      c.text(run, TypeRole::ui, words_x, ty, words_w + 1, ink);
      ty += line;
    }
    for (const std::string& run : drawn[i].note.at) {
      c.text(run, TypeRole::ui_sm, words_x, ty, words_w + 1, under);
      ty += small;
    }
    const float end = width - pad - bar_w;
    float vy = box.y + px(7);
    if (!r.value.empty()) {
      const float w = std::min(std::ceil(c.width(r.value, TypeRole::num)), values_w);
      c.text(r.value, TypeRole::num, end - w, vy + std::round((line - line_height(TypeRole::num, s)) / 2), w + 1,
             r.off ? Colour::ink_off : r.dear ? Colour::rot : Colour::ink_hi);
      vy += line;
    }
    if (!r.value_note.empty()) {
      const float w = std::min(std::ceil(c.width(r.value_note, TypeRole::ui_sm)), values_w);
      c.text(r.value_note, TypeRole::ui_sm, end - w, vy, w + 1, under);
    }
  }
  draw_bar(c);
  c.clip = 0;
  draw_foot(c, pad);
  close(out);
}

// The scroll bar in the area's right end, pressed as far as `reach`, the panel's edge, where the hand goes.
void ListView::place_bar(Cursor& c, bool needed, float bar_w, float reach) {
  const float s = c.s;
  bar_ = needed ? Rect{area_.right() - bar_w, area_.y, reach - area_.right() + bar_w, area_.h} : Rect{};
  thumb_ = Rect{};
  if (needed) {
    const float h = std::max(std::round(28 * s), std::round(bar_.h * area_.h / rows_high_));
    const float way = std::max(1.0f, rows_high_ - area_.h);
    thumb_ = Rect{bar_.x, bar_.y + std::round((bar_.h - h) * scroll_ / way), bar_w, h};
  }
}

void ListView::draw_bar(Cursor& c) {
  if (thumb_.h > 0) {
    const float w = std::round(6 * c.s);
    c.fill(Rect{thumb_.right() - w, thumb_.y, w, thumb_.h}, dragging_ ? Colour::gold : Colour::edge, w / 2);
  }
}

// The ground and its edge, the first two items, now that the height is known; and nothing past it.
void ListView::close(DisplayList& out) const {
  for (std::size_t i = 0; i < 2; ++i) {
    out.items[i].rect = Rect{0, 0, width_, height_};
    out.items[i].radius = std::round(tokens::radius::card * scale_);
  }
  out.clips[0].h = height_;
}

// The keys' words at the foot, while it holds the input, and the button that presses the row in focus (D541).
void ListView::draw_foot(Cursor& c, float pad) {
  button_ = Rect{};
  if (!has_foot()) {
    return;
  }
  const auto px = [&](float v) { return std::round(v * c.s); };
  const float gap = px(8);
  const float edge = std::max(1.0f, px(tokens::kGrace.size.edge_width));
  const float small = std::round(line_height(TypeRole::ui_sm, c.s));
  const float cap_h = px(kFootCap);
  float x = pad;
  const float foot = has_button() ? px(kFootButton) : cap_h;
  const float foot_top = height_ - px(12) - foot;
  const float top = foot_top + std::round((foot - cap_h) / 2);
  const auto cap = [&](std::string_view key, std::string_view what) {
    const float key_w = std::ceil(c.width(key, TypeRole::ui_sm));
    const float w = std::max(cap_h, key_w + 2 * px(7));
    const float said = std::ceil(c.width(what, TypeRole::ui_sm));
    if (x + w + gap + said > width_ - pad + 0.5f) {
      return;  // no room for it: the keys are the menu's all the same
    }
    const float ky = top + std::round((cap_h - small) / 2);
    c.stroke(Rect{x, top, w, cap_h}, Colour::edge, edge, px(tokens::radius::control));
    c.text(key, TypeRole::ui_sm, x + std::round((w - key_w) / 2), ky, key_w + 1, Colour::ink_hi);
    c.text(what, TypeRole::ui_sm, x + w + gap, ky, said + 1, Colour::ink_mute);
    x += w + gap + said + px(20);
  };
  const auto cap_w = [&](std::string_view key, std::string_view what) {
    return std::max(cap_h, std::ceil(c.width(key, TypeRole::ui_sm)) + 2 * px(7)) + gap +
           std::ceil(c.width(what, TypeRole::ui_sm)) + px(20);
  };
  if (has_button()) {
    // The key's cap, then the menu's own gold button (page_view.cpp), at half while the row looked at can't be pressed.
    if (held_) {
      const std::string_view key = pad_ ? "A" : "Enter";
      const float key_w = std::ceil(c.width(key, TypeRole::ui_sm));
      const float w = std::max(cap_h, key_w + 2 * px(7));
      c.stroke(Rect{x, top, w, cap_h}, Colour::edge, edge, px(tokens::radius::control));
      c.text(key, TypeRole::ui_sm, x + std::round((w - key_w) / 2), top + std::round((cap_h - small) / 2), key_w + 1,
             Colour::ink_hi);
      x += w + gap;
    }
    const std::size_t on = looked();  // the one told of above it
    const bool live = may_press(on);
    const float back_w = held_ && body_.back ? cap_w(pad_ ? "B" : "Esc", "Back") : 0.0f;
    const float tab_w = held_ && body_.tabs.size() > 1 && !body_.grid ? cap_w(pad_ ? "LB RB" : "Q E", "Tab") : 0.0f;
    // As wide for each row as for the longest word among them, so that it stays where it is as the player looks about.
    const std::string_view word = press_word(on);
    float longest = std::ceil(c.width(body_.press, TypeRole::ui));
    for (const ListRow& r : body_.rows) {
      if (!r.press_word.empty()) {
        longest = std::max(longest, std::ceil(c.width(r.press_word, TypeRole::ui)));
      }
    }
    const float said = std::ceil(c.width(word, TypeRole::ui));
    const float most = std::max(px(40), width_ - pad - x);
    const Rect box{x, foot_top, std::min(most, longest + 2 * px(16)), foot};
    const std::uint8_t alpha = live ? 255 : 128;
    c.fill(box, live && down_button_ && over_button_ ? Colour::gold_press
                : live && over_button_               ? Colour::gold_hi
                                                     : Colour::gold,
           px(tokens::radius::control), alpha);
    const float ui = std::round(line_height(TypeRole::ui, c.s));
    const float words_w = std::min(said, box.w - 2 * px(6));
    c.text(word, TypeRole::ui, box.x + std::round((box.w - words_w) / 2), box.y + std::round((box.h - ui) / 2),
           words_w + 1, Colour::on_gold, alpha);
    button_ = box;
    x = box.right() + px(14);
    // Why it can't be, in the room there is before the keys' words; one that is off says so where its note would be.
    if (on != npos && !body_.rows[on].press && !body_.rows[on].off && !body_.rows[on].why.empty()) {
      const float room = width_ - pad - x - back_w - tab_w;
      const float whole = std::ceil(c.width(body_.rows[on].why, TypeRole::ui_sm));
      const float why_w = std::min(room, whole);
      if (why_w >= std::min(px(40), whole)) {  // a word as short as "Worn" too, and never a scrap of a longer one
        c.text(body_.rows[on].why, TypeRole::ui_sm, x, foot_top + std::round((foot - small) / 2), why_w + 1,
               Colour::rot);
        x += why_w + px(20);
      }
    }
  } else if (body_.choose) {
    cap(pad_ ? "A" : "Enter", "Choose");
  }
  if (!held_) {
    return;  // the keys are another panel's (D549)
  }
  if (body_.tabs.size() > 1 && !body_.grid) {  // a grid has them at its tabs' ends
    cap(pad_ ? "LB RB" : "Q E", "Tab");
  }
  if (body_.back) {
    cap(pad_ ? "B" : "Esc", "Back");
  }
}

}  // namespace grace::view
