// SPDX-License-Identifier: MIT
// page_view.h: one space's menu in game (§2.5, §3.16, §4.2, §4.7, §5.3, §5.4, §5.7; D162): its page data, settings
// description and values loaded into a view of the frame (rail, top bar, page, key hints) and one page, laid out with the
// Grace tokens into a display list, and the keyboard's and pad's navigation turned into the protocol's commands. Pure: no
// ImGui, no Win32; the host maps keys and buttons to Input (§5.3, §5.4) and sends the commands to the space.
#pragma once

#include <cstdint>
#include <deque>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include "grace/protocol/messages.h"
#include "grace/view/display.h"
#include "grace/view/document.h"
#include "grace/view/editor.h"
#include "grace/view/filter.h"
#include "grace/view/graph_scene.h"
#include "grace/view/map_overlay.h"
#include "grace/view/map_relief.h"
#include "grace/view/map_sprites.h"
#include "grace/view/text.h"
#include "grace/view/text_field.h"

namespace grace::view {

struct Viewport {
  float width = 1920;
  float height = 1080;
  float scale = 1;  // ui.scale (§3.13)
};

// What the host makes of a key or a button (§5.3, §5.4): ↑ ↓ and the d-pad; ← →; Tab and Shift+Tab; Enter, Space and A;
// Esc and B; Q, E, LB and RB; Page Up, Page Down, LT and RT; R and X; `/`, Ctrl+F and Y, search (§4.3); the right stick,
// a step of the page's scroll; View, the key hints shown or hidden (D242). `shift` is Shift held (a slider's ten steps);
// `pad`, the input came from a pad, so that the key hints follow the last device used (§3.8); `repeat`, it is a held
// direction's repeat (a held arrow key's, the d-pad's or the left stick's, D270), which moves focus along the list it is
// in and steps a number, and does nothing else (repeat_acts).
enum class Key : std::uint8_t {
  up, down, left, right, next, previous, activate, back, previous_tab, next_tab, previous_page, next_page, reset, search,
  scroll_up, scroll_down, toggle_hints,
  quick,  // the pad's Start (§5.4): the space's Quick switches, from anywhere in the menu (D252)
  find,   // F, or the right stick's press: a moving map's item nearest its middle, the focus walk (D312)
  leave,  // the keyboard's Esc: the menu closes, but for what lies over the page, which goes first (D557)
};

struct Input {
  Key key = Key::down;
  bool shift = false;
  bool pad = false;
  bool repeat = false;
};

enum class Scope : std::uint8_t { rail, top, page };

// The mouse's buttons, as a Pointer's press and release name them: the left; the right, which turns a map (D305) and moves
// a graph (D362); and the wheel held, which moves either (D509). The right and the wheel do nothing else in the menu.
inline constexpr std::uint8_t kButtonLeft = 0;
inline constexpr std::uint8_t kButtonRight = 1;
inline constexpr std::uint8_t kButtonWheel = 2;

// The mouse (§5.5), in the display's pixels as the last layout drew them.
struct Pointer {
  enum class Kind : std::uint8_t { move, press, release, wheel, leave };
  Kind kind = Kind::move;
  float x = 0;
  float y = 0;
  float wheel = 0;  // with wheel: notches, positive away from the player (the page moves down)
  std::uint8_t button = kButtonLeft;  // with press and release
};

struct Action {
  enum class Kind : std::uint8_t {
    none,
    command,      // `command` is ready to send to the space (its id 0: the host numbers it)
    opened_page,  // the view moved to `page`
    close,        // back from the rail: the menu closes (the host runs its close routine)
    switch_space, // a link on the rail to another space's page: the host opens `page` of `space` (D79, D171)
    sheet_closed, // the sheet's Close (G9): the host ends what it showed (a pairing code)
    open_browser, // Open in browser, in the top bar (D492): the host opens the browser view's own address
  };
  Kind kind = Kind::none;
  protocol::Cmd command{};
  std::string page;
  std::string space;  // with switch_space
  std::string key;    // with switch_space from a search hit: the setting whose row the host then reveals (D219)
  std::string row;    // ... or the row of the page's list it then chooses (D508)
};

// A link on the rail to a page of another space (D79, D171): drawn as a category row (or a page row, indented), and
// activated, it answers switch_space.
struct RailLink {
  std::string label;
  std::string space;
  std::string page;
  bool category = true;
  bool foot = false;  // a category of the space's own foot (D248): GraceUI's rail keeps it at its foot too
  std::optional<protocol::Icon> icon{};  // a category's line icon, as its space gave it (D277)
};

// The other spaces around this one on the rail (D79, D171): the content space's wordmark, its categories before
// GraceUI's own when GraceUI's page is open (those of its foot at the foot, D248), GraceUI's at the rail's foot when a
// content space's is, after the space's own foot, and from two
// content spaces a switcher under the wordmark, whose ← and → open the previous and next one. Empty: this space alone.
struct RailContext {
  std::string title;     // the wordmark; empty, this space's own name
  std::vector<RailLink> head;
  std::vector<RailLink> foot;  // pinned to the rail's bottom, under a rule
  std::string switcher;  // its label ("Lanterns, 1 of 2"); empty, no switcher
  RailLink previous;     // what ← on the switcher opens
  RailLink next;         // what → (or Enter) on the switcher opens
};

struct SearchHit {
  std::string key;   // a setting's; empty for a page (D388) or a thing of the space's own (D508)
  std::string page;  // the page, or the setting's home
  std::string label;
  std::string where;       // a setting's home page's name; a page's category's, unless they are one row (D387)
  std::string space;       // another space's id (D219); empty for the view's own space
  std::string space_name;  // that space's name
  int rank = 0;  // the browser's: 0 a page's name, 1 a thing's label (D508), 2 a setting's label, 3 a thing's other
                 // words, 4 a setting's synonyms or key, 5 its help or a page's description
  std::string thing;  // a thing's id (D508); empty for a page or a setting
  std::string row;    // the row of the page's list that is it, if there is one
};

class PageView {
 public:
  // The space's pages and settings, which the page lint has checked; false with `why` if they disagree all the same.
  bool load(const protocol::SpacePages& pages, const protocol::SettingsDescription& settings, std::string& why);
  // The settings topic's values (an object of key to value); a key not in it shows its default. One the player has
  // changed, whose answer is on its way (change_sent), stays as they chose it.
  void set_values(const protocol::Json& values);
  // A change of a setting given to a space that answers later: its value stays the player's until accepted() or
  // refused() by the setting's key, once for each change sent (D440).
  void change_sent(std::string_view key);
  // The keys the space says are changed from their defaults (the settings body's `changed`, D198): the lozenge follows
  // them. Until a space has said, a row is changed when its value differs from its default.
  void set_changed(const std::vector<std::string>& keys);
  // What each inherit tri-state on inherit resolves to (the settings body's `inherited`, D163), shown faint beside it.
  void set_inherited(const std::vector<protocol::InheritedValue>& inherited);
  // The increment the space runs ("0.2", as its registration names it): a page of a later increment is absent, from the
  // rail, Page Up and Page Down, search, related links and shortcuts, until that increment (§4.2.2, D173). Empty, the
  // default: every page is present.
  void set_increment(std::string_view increment);
  void leave_absent_page();  // the open page gone (a later increment, its setting off): the first present one
  // Whether a page is present: in the space's increment, not the browser's alone, and its shown_with switch on (D173,
  // D258). The rail, Page Up and Page Down, search, Related and shortcuts all ask this one rule.
  bool present(std::string_view page_id) const;
  // Whether the space's page data has a page of that id, present or not; and every page's id, in its order.
  bool has_page(std::string_view page_id) const;
  std::vector<std::string> page_ids() const;
  // The space's page data as loaded.
  const protocol::SpacePages& space_pages() const noexcept { return *pages_; }
  // Opens a page (its first tab; a flow's, the step its space publishes), focus on its first control; false for no such
  // page, or one absent.
  bool open(std::string_view page_id);
  // ---- Flows (D278). A page with a flow is outside the rail: its tabs are its steps, drawn as a strip of numbered
  // names that takes no focus, and the step shown is the one its state topic names (`step`; the first while none or an
  // unknown one is published), each in `done` checked, `blocked` the space's words beside Next, which waits for them.
  // Under the step's sections: Back (not on the first step), Skip (on an optional step), and Next, or Done on the last,
  // named "flow:back", "flow:skip", "flow:next" and "flow:done"; each sends the flow's command with {step, go} and
  // takes no press until its answer (accepted() or refused(), by that name) or a new step. Done, answered, opens the
  // flow's `then`, or the space's first page. Every present flow's state topic is watched with every page of its space.
  // The flow whose state says `start` (a present one, the first in the page data), or empty: the host lands on it once
  // a session, at an opening the player has not yet moved in.
  std::string flow_to_land() const;

  // The frame and the open page at `viewport`, drawn with `fonts`' faces, into `out` (cleared first). It keeps the
  // focused control in view, scrolling the page as it must.
  void layout(const Viewport& viewport, const Fonts& fonts, DisplayList& out);

  // A key or a button: what it did (§5.3, §5.4, §5.7).
  Action input(const Input& input);
  // The held key's repeats do nothing from here until a new press (D270): the host calls it when another space's view
  // starts taking the keys.
  void stop_repeats() noexcept { repeat_stays_ = false; }
  // The mouse (§5.5): a press focuses what it is on and does what Enter does there, or on a control what a click on its
  // part does (a switch turns, a choice's segment is chosen, a slider takes the value under the pointer); a slider's
  // moves while its button is held set it, and the release ends that; the wheel scrolls the page, which then stays
  // where the wheel left it until a key moves focus; a move changes only what is hovered. Hover tints are drawn only
  // while the pointer is over the menu.
  Action pointer(const Pointer& pointer);
  // A command the space refused: the reason, in words, under its control, focus back on it (§5.7), or nothing where the
  // page it was pressed on has been left (of_page).
  void refused(std::string_view where, std::string_view reason);

  // ---- Capture (G37, D209). A row action that captures (protocol 1.4), or a key's setting (hotkeys.menu), opens a
  // small modal over the page. A key capture waits for the next key press, which the host gives by its name with its
  // modifiers ("Ctrl+K"), never as a key of the menu's own; Escape (Key::back) cancels, and on a row's capture
  // Backspace leaves it with no key. A chord capture has two pickers, the button held first and the one pressed then,
  // moved with ↑ ↓ and changed with ← →; Enter uses them, R leaves no chord. The command it makes is answered through
  // capture_answered: done, it closes; `confirm_required` shows the space's words and Enter sends it again with
  // "confirm"; any other refusal shows its words and waits again. A window to choose from (protocol 1.41, D502) is the
  // third kind: one of a topic's choices, by a press or ↑ ↓, taken by OK or Enter; Cancel, Escape and B close it.
  bool capture_open() const noexcept { return capture_.kind != CaptureKind::none; }

  // ---- A sheet (G9): a modal of the host's own words over the page, such as Pair a device's code. The host sets it,
  // and sets it again whenever its words change (a countdown). Enter, Escape, A, B or a press on its Close closes it and
  // answers sheet_closed, which the host takes as the end of what it showed; close_sheet, the host's own close (the
  // menu's close routine), answers nothing. While it is open the page under it takes no key, character or pointer.
  struct Sheet {
    std::string title;
    std::string figure;              // drawn large and centred, such as a code; empty for none
    std::vector<std::string> lines;  // each wrapped to the card
    bool operator==(const Sheet&) const = default;
  };
  void show_sheet(Sheet sheet);
  void close_sheet() noexcept;
  bool sheet_open() const noexcept { return sheet_open_; }
  bool awaiting_key() const noexcept { return capture_.kind == CaptureKind::key && capture_.stage == CaptureStage::waiting; }
  Action captured(std::string_view key);

  // ---- Two numbers moved on the screen (protocol 1.42, D506). An action with `place` puts the menu out of the way: all
  // that is drawn is a small card in the middle, with X and Y and an arrow for each direction. A tap of an arrow, by the
  // keys, the pad or the mouse, moves by one step, and held it goes faster and faster (place.h). Enter, A or Done keeps
  // the place and goes back to the page; Escape, B or Put back gives back what was there; R, X or Usual place takes the
  // two defaults. The page under it takes nothing.
  bool placing() const noexcept { return place_.open; }
  // The next change to send, if there is one now: the newest value alone, at most one every 33 ms and none while the last
  // is unanswered, so that a held arrow never fills the space's queue. Each says `moving`, but the last of each number,
  // sent as it ends, by which its space knows what to store. The host asks each wake until it answers false.
  bool take_place(protocol::Cmd& out);
  // The end of it, whoever ends it: what was moved is kept, or put back. The host keeps it when the menu closes.
  void end_placing(bool keep);
  // False if no window waits for an answer, as after Escape: the words of a refusal go where the action is then (D528).
  bool capture_answered(bool ok, bool confirm_required, std::string_view words);
  // A setting's value as the space last gave it, after a refusal: `value`, or its default if null (D171).
  void restore(std::string_view key, const protocol::Json& value);
  // The rail's other spaces (D79, D171): the host sets them whenever the spaces or the open one change.
  void set_rail(RailContext context);
  // A component's topic body, as the host has it (D181). A table whose topic body the view has is drawn in game: one row
  // a row, its first column's words, the others' after them, and a switch column's switch, which ↵, A, ← and → turn
  // (the column's command, with the row's key and "on"). Any other component, or a table without its body, is shown in
  // the browser view. Focus stays on the row it was on.
  void set_topic(std::string_view topic, const protocol::Json& body);
  // ---- The top bar (G45, D252). After search come Live updates, on a page that says it is live, and Quick switches,
  // where the space has some: ← → move between them, Enter acts, ↓ goes to the page. Live updates is the view's state
  // for the session: Live; Every 5 s, which applies the page's topics at most once every five seconds; or Paused, which
  // applies none until Live comes back, its words counting what came meanwhile ("Paused · 3 new"). A settings value,
  // a topic's first body and whatever comes in the 3 s after the player sends a command are never held, and leaving the
  // page applies what it held; the Quick switches menu shows a session switch's newest state, held or not. Quick switches (Enter on it, or Start from anywhere) opens a menu of the space's switches: ↑ ↓
  // choose, Enter or → flips a switch or steps a choice forward, ← back, Esc or Start closes. A setting's switch sends
  // settings.set as its row does; a session switch sends its command with {"on": ...} once its state has come, and shows
  // what the space publishes (invariant 1).
  enum class LiveMode : std::uint8_t { live, every_5s, paused };
  LiveMode live_mode() const noexcept { return live_mode_; }
  void set_live_mode(LiveMode mode);
  // The time, in milliseconds: the host gives it before each wake's topics; true if it applied held bodies.
  bool tick(std::int64_t now_ms);
  // ---- What a button answers the player (§3.9, D501): under the pointer, pressed, its command at work, taken or
  // refused. A host that says when each command is answered turns the last three on; without one (a picture of a page, a
  // test of something else) a button shows the pointer and the press alone, and takes every press.
  enum class Answer : std::uint8_t { taken, refused, unsaid };  // unsaid: the space asks something first, say
  void set_answers(bool on) noexcept { answers_ = on; }
  // The button whose press sent the command just given, to be named with its answer; empty for a control that shows its
  // answer itself (a setting, a table's switch).
  std::string acting() const;  // the element whose press an action is: the focused one, or the one that opened the window
  std::string take_sender() { return std::exchange(last_sender_, std::string()); }
  void answered(const std::string& sender, Answer answer);
  // Whether bodies are held (the host keeps a timer while Every 5 s has some), and how many came while held.
  bool holding() const noexcept { return !pending_.empty(); }
  // Something drawn for a while that tick() ends (a report's "Copied", D263), or a confirmation that waits before its
  // second press counts (D274), drawn live once it does: the host wakes at next_due() for it.
  // So with a page's scope, its list or its tabs' and sections' topics on their way, waited for a moment (D431, D432,
  // D443).
  bool timed() const noexcept {
    return !copied_until_.empty() || (!confirming_.empty() && confirm_waiting_) || tint_due() != 0 || tabs_due_ != 0 ||
           answer_due() != 0 ||
           sections_due_ != 0 || scope_due_ != 0 || list_due_ != 0 || address_until_ != 0 ||
           std::any_of(unsaid_.begin(), unsaid_.end(), [&](const auto& t) {
             return t.second != 0 && topics_.find(t.first) == topics_.end();
           }) ||
           std::any_of(changes_.begin(), changes_.end(), [](const auto& c) { return c.second.waiting == 0; });  // (D440)
  }
  // When the first of them ends, on tick()'s clock: so that the host wakes then (D274); 0 with none.
  std::int64_t next_due() const noexcept;
  std::size_t held_new() const noexcept { return held_new_; }
  bool quick_open() const noexcept { return quick_open_; }
  // ---- A space's scope, and rows read a page at a time (G45, D254). A scoped page follows the scope in view (the
  // top bar's chooser, after Live updates; Enter steps through the space's choices, the current one again at each
  // open): a block or master list bound to a family draws <family>/<scope> (a master page's detail family still the
  // chosen row's), and a choice marked read_only greys the page's writing controls. A table or master list with a page
  // source asks its space for its rows: take_page_requests() gives the host each command to send (the first page when
  // the page opens, or its filters, sort, search or scope change; the next one on Show more; the first again when its
  // changes topic moves), and page_answer() takes each answer by where it was sent from. While a page is asked for,
  // "Loading…"; a refusal's words stand in for its rows; nothing a page answered is kept past leaving the page.
  struct PageRequest {
    std::string where;  // "page:<key>#<serial>", for page_answer
    protocol::Cmd command;
  };
  std::vector<PageRequest> take_page_requests();
  void page_answer(std::string_view where, const protocol::Result& result);
  std::string scope_id() const;  // the scope in view: the chosen one if the space still lists it, else its current
  // The state topics of the open page's components that the view draws in game (a table, a key-value list, a check
  // list, stat tiles, a computed sentence; D184): what the host watches while the page is open.
  std::vector<std::string> component_topics() const;
  // Focus on the rail, as a link from another space's rail leaves it: on the switcher, or on the open page's entry, as
  // opening a category leaves it (D171).
  void focus_rail(bool switcher);

  // The menu's close routine (§5.1): a destructive action waiting for its second press asks again at the next open; the
  // page, tab and focused row stay for the next open in the session.
  // An edit ends as Escape ends it (G38 (2)).
  void cancel_confirmation() noexcept;

  // Settings whose label, synonyms or key hold `query`, without case (§4.3's settings part).
  std::vector<SearchHit> search(std::string_view query) const;
  // Search across spaces (D219): the other spaces the menu shows, whose settings the search field finds too, each hit
  // named by its space; opening one answers switch_space with the hit's page and key. The host keeps them current, and
  // each view outlives its use here (it is relinked whenever the spaces change).
  struct SearchOther {
    std::string id;
    std::string name;
    const PageView* view = nullptr;
  };
  void set_search_others(std::vector<SearchOther> others);
  // ---- Things of the space's own in the search (protocol 1.43, D508): the rows of the topic its page data names in
  // `finds`. The host watches it while the search is open on any space's view, gives each body to its own space's view,
  // and has the open one search again. A thing on a page that is not present is not found.
  const std::string* finds_topic() const noexcept { return pages_->finds ? &pages_->finds->topic : nullptr; }
  void set_finds(const protocol::Json& body);
  void forget_finds() { finds_.clear(); }  // the search closed: what it held is a moment's
  bool searching() const noexcept { return edit_.kind == EditKind::search; }
  void search_again();
  // A page with a row of its list chosen, once the list has it; false for no such page, or one absent.
  bool open_row(std::string_view page_id, const std::string& row);
  // This space's hits, then every other space's, sorted by label and then by space; at most `limit`.
  std::vector<SearchHit> search_all(std::string_view query, std::size_t limit) const;
  // A setting's row focused on its home page, its tab chosen and its section and Advanced opened (a search hit from
  // another space, once the host has switched to it).
  void reveal(std::string_view key);

  // ---- Text entry (§5.6, D57, G38 (a)): GraceUI's own field, for a text setting with no choices, a secret setting
  // (masked, write-only: it starts empty, and is sent and forgotten), a form's fields (D195), a table's row secret
  // (D194, masked likewise) and search (§4.3, this space's settings). Enter, A or a click starts editing the focused
  // one; while it edits, the host gives it characters (typed()), its editing keys (edit()) and the clipboard's text
  // (pasted()), and every other key is the field's. Enter keeps the text (a setting's is sent, a form field's moves on
  // to the next field, a row secret's is sent, search opens the chosen setting's row); Tab keeps it and moves on;
  // Escape leaves (a setting's and a secret's edit is dropped, a form field keeps its text, search empties). The
  // menu's close routine ends an edit as Escape does, a form's fields staying for the next open (G38 (2)). `leave` is
  // the keyboard's Esc: as `escape`, and the menu closes with it where nothing was typed (D557).
  enum class EditKey : std::uint8_t {
    left, right, up, down, home, end, backspace, erase, enter, escape, tab, select_all, copy, cut, leave,
  };
  struct EditInput {
    EditKey key = EditKey::enter;
    bool shift = false;
    bool ctrl = false;  // by word (← → Backspace Delete)
  };
  bool editing() const noexcept { return edit_.kind != EditKind::none; }
  Action edit(const EditInput& in);
  Action typed(char32_t code_point);
  Action pasted(std::string_view utf8);
  // The text Ctrl+C or Ctrl+X put aside for the clipboard, taken once; never a masked field's.
  bool take_clipboard(std::string& out);
  // A press outside a field being typed in sends what was typed, and answers with that command alone: the press itself is
  // kept, for the host to give again once the page is laid out without the field (D481). A switch pressed right after an
  // address was typed turns, as it does in the browser.
  bool press_left() const noexcept { return press_left_.has_value(); }
  // Taken once, after that layout: at the element the press was made on, wherever it stands by now, for a refusal come or
  // gone moves what is under it (D490). False if there was none, or that element has gone: another is never pressed.
  bool take_press(Pointer& out);
  // The edited field's caret as the last layout drew it (the IME's place, §5.6); empty while nothing is edited.
  Rect caret() const noexcept { return caret_rect_; }
  // The edited field's box as the last layout drew it: where Steam's floating keyboard opens on a pad (§5.6, D275);
  // empty while nothing is edited. And each edit's own number, a new one at each start, so that the host tells one
  // field's edit from the next even when one press ends the first and begins the second.
  Rect edit_box() const noexcept { return edit_box_; }
  std::uint64_t edit_serial() const noexcept { return edit_serial_; }
  // Whether the edit is a slider's typed entry (D266): Steam's keyboard opens for it in its numeric mode (D326).
  bool edit_number() const noexcept;
  // Whether a pad can type here, the host's word: Steam's floating keyboard can be shown (D326). A pad's A on a
  // slider then opens its typed entry, and its footer says so; else a pad has its arrows alone.
  void set_pad_keyboard(bool on) noexcept { pad_keyboard_ = on; }
  // A command the space took, by where its refusal's words would have gone: a form's fields empty again (D195), a
  // report's Save its words under it (D263); a flow's button takes presses again, Done opening the flow's next page,
  // and an action that opens a page opens it if the page that sent it is still open (D278).
  void accepted(std::string_view where, std::string_view words = {});
  // `where` with the page it was pressed on: a header's, a section's and a form's button, whose names another page of
  // the space may use too (D438). Without a page, accepted() and refused() take the open one.
  static std::string of_page(std::string_view id, std::string_view page);
  // A form field's text as the view holds it (tests).
  std::string form_value(std::string_view field) const;

  // ---- Master and detail (D215, D36). A page with a master list draws its rows at the left, each by its first
  // column's words and its second's, and its tabs and sections at the right as their detail: a block bound to the
  // master's family draws the chosen row's member (<family>/<key>), which the host watches as one of the page's
  // component topics. Focus on a row chooses it; ↑ ↓ move along the list, → or Enter go into the detail, and ← or Esc
  // in the detail come back to the chosen row. The first row is chosen as soon as the list has one, and a page keeps its
  // chosen row for the session. Nothing of the row's key goes into a log or an address (§3.6 of proposal 0010).
  std::string chosen() const;  // the open page's chosen row's key, or empty

  // ---- Slow commands (D216). A command the space names slow (a model's draft) may take up to 90 s: the control that
  // sent it reads "Working…" and takes no press until the host says its answer came (finished(), with the command's
  // name, whatever the answer was), the oldest of its name first.
  void finished(std::string_view command);
  bool running(std::string_view element) const;  // an element, named as focused() names it, waits for its answer

  // ---- The map in game (D301, D303). The host composes each map's texture (MapImage) and hands it here; the view draws
  // it and moves and zooms it. A map shows nothing until its revision topic is published (invariant 2).
  struct MapWant {
    std::string map;        // the map's id, in the space's page data
    std::uint32_t rev = 0;  // the revision its topic gives
    bool operator==(const MapWant&) const = default;
  };
  // The maps the open page draws, each once, with the rev its published revision topic gives.
  std::vector<MapWant> map_wants() const;
  enum class MapPicture : std::uint8_t { drawing, ready, unavailable };
  struct MapTexture {
    MapPicture picture = MapPicture::drawing;
    std::uint64_t texture = 0;  // with ready: the host's texture, drawn on the relief (D304, D305)
    std::uint32_t width = 0;    // its size, in pixels
    std::uint32_t height = 0;
    std::uint32_t rev = 0;      // the revision it was composed at
    std::shared_ptr<const ReliefField> relief;  // with ready: the land it is drawn on (MapImage::relief)
  };
  void set_map_texture(std::string_view map, const MapTexture& texture);
  // ---- A graph's pictures in game (G47, proposal 0021 §3.5, D371). When a page with a graph whose nodes name pictures
  // opens, the host composes the thumbnails of the newest 210 of them into one texture of its own and hands it here
  // with each picture's part of it: a node whose picture is in it wears it as its face, cut to a disc inside its rim,
  // and its step in a row as a small rounded square. The rest keep their bodies (invariant 2: nothing in their place).
  struct GraphPictureWant {
    std::string graph;              // the graph's id, in the space's page data
    std::string topic;              // the topic its body was read from: a scope's member on a scoped page (D365)
    std::vector<std::string> keys;  // the pictures its nodes name, newest first by time, each once, at most 210
    bool operator==(const GraphPictureWant&) const = default;
  };
  // The open page's graphs whose bodies are whole (their topic and every part named published) and that name a
  // picture, in the page's order; none while graphs are drawn plain (D362).
  std::vector<GraphPictureWant> graph_picture_wants() const;
  struct GraphPictures {
    std::uint64_t texture = 0;                       // the host's texture; 0, none: every node keeps its body
    std::map<std::string, Rect, std::less<>> cells;  // each picture's part of it, in its fractions
  };
  void set_graph_pictures(std::string_view graph, GraphPictures pictures);
  // The faces and the rows' pictures the last layout drew (the test build's and the tests').
  std::size_t graph_faces_drawn() const noexcept { return graph_faces_drawn_; }
  // The map whose moving has begun (Enter on it), or empty.
  const std::string& moving_map() const noexcept { return moving_map_; }
  // The graph being explored (Enter on it, D362), or empty; and a graph's status line: its focused node in words, or
  // how its view faces.
  const std::string& exploring_graph() const noexcept { return moving_graph_; }
  std::string graph_status(std::string_view graph) const;
  // Its camera, and where the last layout drew it: nowhere on a page without it (the tests' and the test build's).
  GraphOrbit graph_view(std::string_view graph) const;
  Rect graph_frame(std::string_view graph) const;
  // A map's view (D305): its orbit camera, the home view until it is first drawn; and its zoom against the whole map.
  Orbit map_view(std::string_view map) const;
  float map_zoom(std::string_view map) const;
  // After an open by a page key (D306): focus on the page's first map, now or once its revision is published, until a
  // key or a press moves focus; the page's other blocks are a key away, as a flow's are (D278).
  void focus_map_on_open();
  // ---- A map's layers in game (D312). Each published layer's items are drawn over the relief, its legend entry under
  // the status line (Enter shows or hides it for the moment; the space is not told), and where items carry times a
  // timeline (← → step it, a twentieth of its span a press, from the earliest time to now). While the map moves, F (the
  // right stick's press) walks its items: the one nearest the middle first, the arrows to the next the way they point,
  // Enter to show its detail (its layer's detail family's member, drawn by the page's blocks bound to that family, as a
  // master's chosen row is, D215) and Esc back to moving. New things wear a ring until the map is first moved.
  // The items the map's layers drew in the last layout, "<layer>/<item>" in the order they were drawn.
  std::vector<std::string> map_items_drawn(std::string_view map) const;
  // The walk's item, "<layer>/<item>", or empty while there is none.
  std::string map_walk_item(std::string_view map) const;
  // The map page's chosen item, "<layer>/<item>", or empty.
  std::string map_chosen_item() const;

  // ---- The editor block (D217, proposal 0010 §3.3 and §7). Its document is its topic's body; the player's edits over
  // it are kept in the view for the session (G38 (2)), whatever page is open and whether the menu is open or not, by the
  // document's topic. Its focus stops are named "editor:<section>/<n>/<part>": save, check, reset, restore, reload,
  // notes, draft, use_all; f/<field> a field; i/<field>/<n> a list's item; add/<field>; use/<field> and keep/<field> a
  // draft's proposal. Enter on a text field or an item edits it in GraceUI's own field (one paragraph; a prose field
  // wraps, ↑ ↓ moving by line), ← → change a choice, a pick, a number or a switch, and an item's choice; Shift+↑ ↓ move an
  // item; R undoes a field's edit, or leaves a field that may be unset to the space ("not set here"), or removes an item.
  // A command's answer comes back through editor_answer(), by the element that sent it: a check's messages, a save's
  // (or its conflict), a draft's proposals. A save's answer may name the row the page's master list should choose
  // (`chosen`, D218), taken once the list has it.
  void editor_answer(std::string_view where, const protocol::Result& result);
  // An editor's state, by its document's topic (tests).
  const EditorState* editor_state(std::string_view topic) const;

  std::string_view page() const noexcept;
  // The id of the tab shown, or empty: a page without tabs, or one none of whose tabs has anything to show now (D432);
  // and whether the page's tab of that id is there now.
  std::string_view tab() const noexcept;
  bool tab_there(std::string_view id) const;
  Scope scope() const noexcept { return scope_; }
  // The focused element, as "rail:<page or category>", "search", "action:<id>", "tab:<id>", "section:<id>",
  // "advanced:<section>", "setting:<key>", "shortcut:<key>", "related:<page>" or "cell:<topic>/<row's key>".
  std::string focused() const;
  float scroll() const noexcept { return scroll_; }  // how far down the page is, in its own pixels: a walk's (D383)
  // Whether the focus ring is drawn (G42): set by a key or the pad (input), cleared by the mouse (pointer), and given
  // by the host, whose menu opens with it cleared. A view starts with it set, as a keyboard player sees it (grace-dev's
  // dumps); the browser view's own rule is the browser's :focus-visible.
  void set_focus_shown(bool shown) noexcept { focus_shown_ = shown; }
  bool focus_shown() const noexcept { return focus_shown_; }
  // Pad mode (§5.4, D242): the key hints drawn as the pad's buttons, in our own glyphs. Set by an input from a pad,
  // cleared by a key or the mouse, and given by the host, which keeps the last device for the whole menu. A view starts
  // without it, as a keyboard player sees it (grace-dev's dumps).
  void set_pad_mode(bool on) noexcept { pad_mode_ = on; }
  bool pad_mode() const noexcept { return pad_mode_; }
  // ui.menu.table_rows is compact (§3.6, D290): a table's rows 36 px tall, but in pad mode, which keeps them as they are.
  void set_compact_rows(bool on) noexcept { compact_rows_ = on; }
  // The menu's own key by its name, as the player set it ("F5"), said beside Close at the top's end; left out in pad
  // mode, whose Close the key hints say (D406).
  void set_close_key(std::string_view name) {
    if (close_key_ != name) {
      close_key_ = std::string(name);
    }
  }
  // The browser view's address ("127.0.0.1:8642") while it is served, for the top bar (D492): Open in browser after the
  // search, and the address beside it, blurred until the player shows it; shown, it blurs again after kAddressMs, at a
  // second press, or when the host says so (the menu closed). Blurred, nothing of it is in what is drawn or listed: the
  // blur is of words of its own. Empty: neither. A bar with no room for both has the button alone, or neither.
  static constexpr std::int64_t kAddressMs = 60000;
  void set_browser(std::string_view address) {
    if (browser_address_ != address) {
      browser_address_ = std::string(address);
      address_until_ = 0;
    }
  }
  void hide_address() noexcept { address_until_ = 0; }
  bool address_shown() const noexcept { return address_until_ != 0; }
  // ui.menu.graphs is plain (D361, D362): every space's graphs drawn as flat discs and lines, for a weaker PC.
  void set_plain_graphs(bool on) noexcept { plain_graphs_ = on; }
  // Reduce motion (§3.10): a live feed's new rows are drawn untinted (D325).
  void set_reduce_motion(bool on) noexcept { reduce_motion_ = on; }
  // The menu opened: the rows its live feeds hold are not new (D325).
  void forget_feeds() noexcept { feeds_.clear(); }
  // ui.menu.backdrop as the host resolves it (D26, D321): the game beside the menu hidden rather than dimmed.
  void set_opaque_backdrop(bool on) noexcept { opaque_backdrop_ = on; }
  // The last layout's rail: collapsed to its marks under 1100 px of menu width (§3.13, D294).
  bool rail_collapsed() const noexcept { return rail_collapsed_; }
  // Whether the key hints are drawn (View on a pad turns them off and on, D242), and the footer's words as the last
  // layout drew them: the keys' names and labels, or in pad mode the buttons' ("A  Toggle    B  Back").
  void set_hints_shown(bool shown) noexcept { hints_shown_ = shown; }
  bool hints_shown() const noexcept { return hints_shown_; }
  const std::string& footer() const noexcept { return footer_; }
  // Where the last layout drew an element, named as focused() names it: its row (within the page's clip) and its control
  // (a setting's or a cell's; else the row). Both empty if it was not drawn. For tests and the pointer's host.
  struct Bounds {
    Rect row;
    Rect control;
    Rect reach;  // where a press beside it still takes it: the row grown to §3.12's 32 px targets (D288)
  };
  Bounds bounds_of(std::string_view name) const;
  // Every element the last layout drew, by name, in drawing order.
  std::vector<std::pair<std::string, Bounds>> all_bounds() const;
  // A setting's value as the view shows it: its value, or its default.
  const protocol::Json& value(std::string_view key) const;
  // A value as the view writes it ("2.5 s", "1.00×", "On", a choice's label).
  std::string format(std::string_view key, const protocol::Json& value) const;
  // A row's availability badge in §4.7's words, or empty: none for live, and "later" replaces the control instead.
  std::string availability_badge(const protocol::Setting& setting) const;
  // A setting's effect timing as the row writes it faint (§4.7): empty for one that takes effect at once, and for one
  // with no effect in this version, whose badge says so (D379).
  static std::string_view effect_words(const protocol::Setting& setting) noexcept;

  // The structure both views must show (§9.3, U6, D333): what the parity golden holds, one element a line. An element
  // is named as focused() names it, or for the frame "rail:category:<id>", "rail:page:<id>", "search", "top:live",
  // "top:scope" and "top:quick"; its label is its words as drawn; its value what it shows (a setting's value as
  // formatted, a header switch's On or Off, a section's chip, a filter's choice); its state, words from a closed set:
  // "selected" (the tab or rail page open), "open" (the rail's open category), "closed" (a section or Advanced folded),
  // "unknown" (a header switch before its state), and on a setting's row "changed", "locked", "badge: <words>",
  // "nothing to choose" (a picker with no choices yet), "effect: <words>" and "lives in: <page>".
  struct Element {
    std::string name;
    std::string label;
    std::string value;
    std::vector<std::string> state;
  };
  // The open page's focus stops, in focus order, as the last rebuild left them.
  std::vector<Element> structure() const;
  // The frame: the open space's categories on the rail, in order, the open one's pages under it, then the top bar's
  // stops in focus order. Other spaces' links and the switcher are each view's own (§3.13) and are left out.
  std::vector<Element> frame() const;

 private:
  enum class FocusKind : std::uint8_t { action, tab, section, advanced, setting, shortcut, related, cell, row_action,
                                        section_action, form_field, form_submit, row_secret, master_row, editor,
                                        filter,  // a filter bar's control (G43, D250)
                                        link,    // a document's link (G44, D251)
                                        part,    // a report preview's optional part's switch (D251)
                                        paging,  // Show more, or "New rows · Show", of rows read a page at a time (D254)
                                        drawer,    // a table's row, its drawer opened with Enter (D256)
                                        share,     // a report preview's Copy or Save (D263)
                                        flow,      // a flow's Back, Skip, Next or Done (D278)
                                        map,       // a map block (D303): Enter begins moving it
                                        map_layer, // a map's legend entry (D312): Enter shows or hides its layer
                                        map_time,  // a map's timeline (D312): ← → step it
                                        graph,       // a graph block (D362): Enter begins exploring it
                                        graph_kind,  // a graph's legend entry: Enter shows or hides its kind
                                        graph_from,  // a graph's play-time range, its start: ← → step it
                                        graph_to,    // and its end
                                        graph_chain,  // a chain's row (1.30): ← → its steps, Enter frames, opens
                                        greyed };  // a greyed page's link to the setting behind it (D389)
  struct Focus {
    FocusKind kind;
    std::string id;     // an action's, tab's or section's id, a setting's key, a related page, a cell's topic/key, a
                        // row action's topic/key/action
    std::size_t index;  // into page().actions, tabs, sections; a setting's index; a cell's or a row action's row
    const protocol::PageBlock* block = nullptr;  // a row action's table (D192), an editor's block (D217)
    std::size_t sub = 0;                         // a row action's index in its table's row_actions; a list's item
    std::uint8_t part = 0;                       // an editor's element (EditorPart)
  };
  struct RailEntry {
    enum class Kind : std::uint8_t { category, page, head, foot, switcher };
    Kind kind;
    std::size_t index;  // into categories, pages, or the context's head or foot links
    // A category's only page, of the category's own name: one row for the two (D387), the page's, drawn as a category's.
    bool alone = false;
    std::size_t of = 0;  // its category then
    bool category() const noexcept { return kind == Kind::category; }
    bool own_page() const noexcept { return kind == Kind::page; }
    bool nested() const noexcept { return own_page() && !alone; }     // a page's row under its category's
    bool top() const noexcept { return category() || alone; }         // a row of the categories'
    std::size_t in() const noexcept { return alone ? of : index; }    // a top row's category
  };
  Action follow(const RailLink& link) const;

  const protocol::Page& current() const { return pages_->pages[page_]; }
  const std::vector<protocol::PageSection>& sections() const;
  const protocol::Setting* setting(std::string_view key) const;
  void rebuild();  // the rail's entries and the page's focus order, after a page, tab or disclosure changes
  void build_stops();
  // A press is aimed at what the last layout drew (D405): before the rail or the focus order changes under it, what each
  // hit is on is kept by name, and after it each is on the same element wherever it now is, or on nothing.
  void keep_aim();
  void aim_again();
  // A row's document, or a master list's detail, no longer shown is let go of (D215, D400): its next opening waits for
  // its newest body.
  void forget_members();
  Action change(const protocol::Setting& setting, int direction, bool shift);
  Action set(const protocol::Setting& setting, protocol::Json value);
  Action open_index(std::size_t index, Scope scope);
  // A table component's body, if the view has its topic's and it has columns and rows; and its switch column, if any.
  const protocol::Json* table_of(const protocol::PageBlock& block) const;
  // A filter bar (G43, D250): its key (the table's topic, or "master:" and the master's), its description, and the
  // rows it filters; none where the block or the page has no bar or no rows.
  struct Bar {
    std::string key;
    const protocol::FilterBar* bar = nullptr;
    const protocol::Json* rows = nullptr;
    explicit operator bool() const noexcept { return bar != nullptr && rows != nullptr; }
  };
  Bar bar_of_table(const protocol::PageBlock& block) const;
  Bar bar_of_master() const;
  Bar bar_of(const Focus& focus) const;
  // A filter's choices, each its value and its words: the values its rows hold, or on rows read a page at a time its
  // own list or a state topic's (D254).
  std::vector<std::pair<std::string, std::string>> bar_choices(const Bar& bar, std::size_t filter) const;
  // A table's rows that show, by index into its rows, in the order they show: every row where it has no bar.
  std::vector<std::size_t> shown_rows(const protocol::PageBlock& block, const protocol::Json& rows) const;
  // A bar's controls, in the focus order: "f0" to "f3", "sort", "dir", "search", and "clear" while it hides every row.
  std::vector<std::string> bar_parts(const Bar& bar) const;
  void push_bar(const Bar& bar, const protocol::PageBlock* block);
  Action filter_input(const Focus& focus, Key key);
  void refocus(const std::string& id);
  // A document's links (D251): each to a document the page's list holds; and a report preview's switches.
  bool listed(const std::string& key) const;
  bool leads(const DocSpan& span) const;
  void push_doc_links(const protocol::PageBlock& block);
  void push_parts(const protocol::PageBlock& block);
  Action follow_link(const Focus& focus);
  Action flip_part(const Focus& focus) const;
  // A report preview's shareable text (D263): its body's share while it holds a text of at most 256 KiB and a file
  // name GraceUI takes, else null, with the space's blocked words if it gave some.
  const protocol::Json* shared(const protocol::PageBlock& block, std::string& blocked) const;
  Action press_share(const Focus& focus);
  static bool drawn_in_game(protocol::Component component);
  // A component's body (D185: its topic's body, or the member props.field names), and whether its topic has
  // published anything yet (D186: the block's own empty words only then).
  struct Drawn {
    const protocol::Json* body = nullptr;
    bool published = false;
  };
  Drawn drawn(const protocol::PageBlock& block) const;
  std::string empty_words(const protocol::PageBlock& block, bool published) const;
  // A table's cells' ids: its topic, and its field after '#' (D185).
  static std::string cell_base(const protocol::PageBlock& block);
  // A row action's focus id: its table's cell base, the row's key (or its index) and the action's id (D192).
  static std::string row_action_id(const protocol::PageBlock& block, const protocol::Json& row, std::size_t r,
                                   const protocol::RowAction& action);
  Action row_action(const Focus& f);
  Action section_action(const Focus& f);
  bool waits_for_row(const protocol::PageAction& a) const;  // it is about the chosen row (D503), and none is
  bool opens_choice(const protocol::PageAction& a, const std::string& refusal);  // it asks for a choice first (D502)
  protocol::Json action_args(const protocol::PageAction& a) const;
  // A section's live status (D202): its word and tone (moss, ember, glint or rot), or both empty while unpublished.
  std::pair<std::string, std::string> section_status(const protocol::PageSection& section) const;
  // A text setting's choices from its topic (D193): each {value, label} it publishes, at most 256; `published` once
  // the topic has a state.
  std::vector<protocol::Choice> live_choices(const protocol::Setting& s, bool& published) const;
  std::string nothing_to_choose(const protocol::Setting& s);  // a picker's words with none (D445); empty with some
  // A page greyed by its space (D188): the space's words for it, or empty if it is usable.
  std::string greyed_words(std::string_view page_id) const;
  // Whether a block's controls are inert: its page is greyed, but for a page greyed by its scope alone, read only, and
  // a block of a family the chosen row alone names, which is no scope's (D430).
  bool block_greyed(const protocol::PageBlock* block) const;
  bool greyed(const protocol::Setting& setting) const;
  // The setting its space names behind a page it has greyed (D389), or null: none named, none of the space's own, one
  // homed on that page itself, or on a page of a later increment.
  const protocol::Setting* greyed_setting(std::string_view page_id) const;
  Action toggle_cell(const Focus& focus) const;
  // Where the pointer acts (§5.5): each focusable element as the last layout drew it, the page's within its clip.
  struct Hit {
    Rect rect;            // where it takes the pointer
    Rect control;         // a setting's or a cell's control within it; empty, the whole rect acts
    Rect track;           // a slider's track
    Scope scope = Scope::page;
    std::size_t index = 0;     // into rail_ or focus_ (top: 0)
    std::size_t segments = 0;  // a choice's, and where the first of them is in segment_rects_
    std::size_t segment_first = 0;
    Rect value;                // a slider's value: a press there types one (D266)
    Rect reach;                // the rect grown about its centre to §3.12's 32 by 32 px, clipped as it is (D288); a
                               // link in running text keeps its own
  };
  const Hit* hit_at(float x, float y) const;
  std::string name_of(Scope scope, std::size_t index) const;
  std::vector<std::string> names_of(Scope scope) const;
  Action slide(float x);
  std::size_t rail_index_of_page() const;
  struct LinkTo {
    const protocol::Page* page = nullptr;
    std::string_view space;  // empty for this space's own
  };
  LinkTo link_to(std::string_view link) const;  // a Related link's page (D497)
  void focus_first_control();
  bool tabbed() const;                                       // its tabs shown: two or more, on no flow (D423)
  bool folds(const protocol::PageSection& section) const;    // a section with a mark to fold it by (D422)
  bool relates() const;                                      // its Related card drawn (D422)
  void await_picture();
  bool read_on(int way, bool followed);
  bool focus_unseen() const;

  // A form block's id (D195): its section's and its place among the section's blocks ("hire/0", "hire/a0" in Advanced).
  static std::string form_id(const protocol::PageSection& section, std::size_t index, bool advanced);
  std::string form_of(const protocol::PageBlock& block, const protocol::PageSection& section, std::size_t index,
                      bool advanced) const;
  // A table's row secret's id (D194): its cell base and the row's key, or the row's index.
  static std::string secret_id(const protocol::PageBlock& block, const protocol::Json& row, std::size_t r);

  enum class EditKind : std::uint8_t { none, setting, form_field, row_secret, search, editor_text, editor_notes,
                                       filter_search, choice, words };
  struct Edit {
    EditKind kind = EditKind::none;
    std::string id;                              // a setting's key, a form field's or a row secret's focus id
    TextField field;
    bool masked = false;                         // a secret: drawn as discs, never copied, never kept
    std::size_t offset = 0;                      // the first byte drawn, so that the caret stays in view
    const protocol::PageBlock* block = nullptr;  // a form's or a row secret's
    protocol::Json row_key;                      // a row secret's row
    std::string page;                            // the page it began on
    std::string topic;                           // an editor's document's topic
    std::string editor_field;                    // an editor's field
    std::size_t item = static_cast<std::size_t>(-1);  // a list's item, or none
    bool prose = false;                          // wraps; ↑ ↓ move by line
    std::string was;                             // its text as the edit began
  };
  Edit edit_;
  // Whether Esc goes to what lies over the page, or to what was typed, before it closes the menu (D557).
  bool takes_escape() const;
  void start_edit(EditKind kind, std::string id, std::string_view text, std::size_t max, bool masked,
                  const protocol::PageBlock* block = nullptr, protocol::Json row_key = {});
  Action finish_edit(bool keep, int move_on);  // move_on: +1 Enter (a form's next field), 0 Tab (G41) or neither
  void end_edit();  // the field gone, a masked one's text overwritten first
  void edited();    // after a change: a form field's or an editor's text kept, search's hits found again
  void editor_store();  // the edited editor text into its document's edits (or the draft's notes)
  std::map<std::string, std::string, std::less<>> form_values_;  // a form field's, by page and focus id
  std::map<std::string, FilterState, std::less<>> filters_;      // each filter bar's choices, by its key (D250)
  struct DocLink {
    std::string doc;
    std::string heading;
    std::string text;  // its words, as drawn (U6)
    std::string page;  // another page, whose list's row `doc` is (1.34, D409), or none
  };
  std::vector<DocLink> doc_links_;  // the document's links, by their focus stops' index (D251)
  std::string doc_heading_;         // a followed link's heading, scrolled to once its document is laid out
  // A document's code blocks wrapped to their width (D332), in the document's order, kept while their text, the width,
  // the scale and the fonts stay, so that a 16 KiB block is not wrapped again at every layout; by the document's topic,
  // those the last layout drew.
  struct CodeWrap {
    struct Line {
      std::size_t begin = 0;
      std::size_t end = 0;
      bool continued = false;  // the rest of the line before it, drawn indented
    };
    std::size_t hash = 0;
    float width = 0;
    float scale = 0;
    std::uint32_t generation = 0;
    std::string text;  // the block's text, its tabs as four spaces and controls as spaces (TextField's)
    std::vector<Line> lines;
  };
  std::map<std::string, std::vector<CodeWrap>> code_wraps_;
  std::string search_query_;
  std::vector<SearchHit> search_hits_;
  std::vector<SearchOther> search_others_;
  struct Find {
    std::string id;
    std::string label;
    std::string note;
    std::vector<std::string> also;
    std::string page;
    std::string row;
  };
  std::vector<Find> finds_;             // the things of the space's own, as last published while the search is open (D508)
  std::string_view search_hint() const;  // the empty search's words: the space's own, another's, or GraceUI's
  std::size_t search_pick_ = 0;
  Action open_hit(const SearchHit& hit);
  // A setting's row focused on the open page: its tab chosen, its section opened, its Advanced disclosure open.
  void focus_setting(std::string_view key);

  // Master and detail (D215).
  const protocol::PageMaster* master() const;
  // The master's rows that name a member: each row's key and the row, in the list's order.
  std::vector<std::pair<std::string, const protocol::Json*>> master_rows() const;
  // The topic a block draws: its own, or for a block bound to the master's family the chosen row's member (empty if none).
  std::string topic_of(const protocol::PageBlock& block) const;
  std::string topic_here(const std::string& topic) const;  // the same of a topic by its name (D429)
  bool by_scope(const std::string& topic) const;
  // After a key or the pointer: focus on a row chooses it; a list with rows and none chosen chooses its first.
  void follow_master();
  void choose(const std::string& key);
  void focus_master_on_open();  // after an open: focus on the chosen row, or the first, or once the list has one
  Action input_body(const Input& in);
  Action pointer_body(const Pointer& in);
  std::map<std::string, std::string, std::less<>> chosen_;  // a page's chosen row's key, by the page's id
  bool master_focus_pending_ = false;  // a master page opened before its list had rows: focus goes to the first one
  // Opened by a page key (D306), or starting with a picture (D381): focus to its first map or graph once there is one.
  bool map_focus_pending_ = false;
  // A row a save's answer named (D218), by the page's id: chosen once the page's list has it, unless the player chooses
  // a row by hand first.
  std::map<std::string, std::string, std::less<>> expected_;
  // The element focus was on when a new row's choice took it away, until the new member's state draws it again (and no
  // key or press has moved focus since): so that Save, say, keeps focus across a save's choice (D218).
  std::string refocus_name_;
  void settle_expected();
  bool on_master_row() const;
  std::map<std::string, std::vector<std::string>, std::less<>> running_;  // a slow command's senders, oldest first
  void note_running(const Action& action, const std::string& sender);
  std::string sender_name(std::string_view element) const;  // with its page, where another page may use the name (D438)
  std::pair<std::string_view, std::string_view> page_of(std::string_view where) const;  // the name, and its page

  // The editor block (D217).
  enum class EditorPart : std::uint8_t { save, check, reset, restore, reload, notes, draft, use_all, field, item, add,
                                         use, keep };
  std::map<std::string, EditorState, std::less<>> editors_;      // by the document's topic
  // The maps (D303): what the host has of each, each one's camera, the one moving and the one the mouse drags, and where
  // each was last drawn.
  // A map's camera (D305): its orbit, set to the home view once the map is first drawn in a frame.
  struct MapCamera {
    Orbit orbit;
    bool placed = false;
  };
  std::map<std::string, MapTexture, std::less<>> map_textures_;
  std::map<std::string, MapCamera, std::less<>> map_cameras_;
  std::map<std::string, Rect, std::less<>> map_frames_;
  std::string moving_map_;
  std::string dragging_map_;
  bool turning_map_ = false;  // the drag is the right button's: it turns and tilts
  std::uint8_t drag_button_ = kButtonLeft;  // the button that began a map's or a graph's drag, which alone ends it
  float drag_x_ = 0;
  float drag_y_ = 0;
  float drag_ground_x_ = 0;   // the ground point the drag took hold of, kept under the pointer
  float drag_ground_z_ = 0;
  // A map's layers (D312): what the last layout drew of them and where, the legend's choices for the moment, the
  // walk's item, the timeline's time and whether new things still wear their ring, by the map's id.
  struct MapLayerState {
    std::vector<MapLayerDrawn> drawn;
    MapPlacement placement;
    std::set<std::string, std::less<>> hidden;
    std::set<std::string, std::less<>> opened;  // the layers whose `shown` setting has been read, once each
    bool walking = false;
    std::string walk;     // the walk's item, "<layer>/<item>"
    double time = -1;     // the timeline's time; below 0, now
    double first = 0;     // the timeline's span, as the last layout found it
    double last = 0;
    bool timed = false;
    bool fresh = true;    // new things wear their ring until the map is first moved
  };
  std::map<std::string, MapLayerState, std::less<>> map_layer_state_;
  // A map page's chosen item (D312): its layer's detail family, its member's key and "<layer>/<item>", by the page's
  // id.
  struct MapChoice {
    std::string family;
    std::string key;
    std::string item;
    std::string scope;  // the scope in view when it was chosen: another scope's page lets it go (D365)
  };
  std::map<std::string, MapChoice, std::less<>> map_chosen_;
  const MapChoice* map_choice() const;  // the open page's chosen item, if it belongs to the scope in view
  // A graph block in game (D362), by the graph's id: its body read and laid out once a publish, its camera, the kinds
  // the player has hidden and the play-time range for the moment, the node focused, its card, and the node whose links
  // ↑ and ↓ walk with the place reached on them; and what the last frame drew, kept for the pointer and the next frame.
  struct GraphState {
    std::string topic;  // the topic it was read from: on a scoped page, the scope's member (D365)
    std::uint64_t serial = ~std::uint64_t{0};
    std::vector<std::uint64_t> part_serials;  // each member its parts name, 0 while unpublished (D364)
    GraphBody body;
    GraphLayout layout;
    std::vector<std::size_t> node_of;  // the layout's node → its body's
    std::vector<std::size_t> kind_of;  // the layout's node → its kind's place in the graph's declaration
    std::vector<GraphLinkAt> links;    // between the layout's nodes
    std::vector<std::vector<std::size_t>> neighbours;  // each once, in order, as the browser's
    std::vector<std::vector<std::size_t>> steps;       // each chain's steps, its strand's order (1.30)
    std::vector<std::string> picture_keys;  // the pictures its nodes name, newest first, at most 210 (G47, D371)
    std::string framed;  // the chain the player framed (proposal 0021 §2.5): the others fall back; empty for none
    struct StepHit {
      Rect r;
      int node = -1;
      std::size_t chain = 0;
    };
    std::vector<StepHit> step_hits;  // where the rows drew their steps, for a click
    GraphOrbit orbit;
    bool placed = false;
    std::set<std::string, std::less<>> hidden;
    bool hidden_set = false;  // the kinds declared `shown: false` hidden once, at the first read
    double from = -1;         // the range; below 0, the axis's own ends
    double to = -1;
    int focus = -1;
    int card = -1;
    int anchor = -1;
    int anchor_at = -1;
    std::string said;  // the status line's words for the focus, as the browser's
    std::vector<GraphOnScreen> at;
    std::vector<bool> shown;
    GraphPlan plan;
    std::vector<GraphLabel> labels;
    std::vector<float> widths;
    Rect frame{};
  };
  static bool holds_kind(const GraphState& st, std::string_view kind);  // a node of it, whenever (D423)
  std::map<std::string, GraphState, std::less<>> graph_state_;
  std::vector<std::string_view> graph_keys_;  // a graph's part keys, reused each frame (D364)
  std::string graph_member_;                  // <family>/<key>, reused likewise
  std::map<std::string, GraphPictures, std::less<>> graph_pictures_;  // by graph id (G47, D371)
  std::size_t graph_faces_drawn_ = 0;
  std::string moving_graph_;
  std::string dragging_graph_;
  bool panning_graph_ = false;  // the drag is the right button's or the held wheel's: it moves the graph (D509)
  const protocol::GraphInfo* graph_info(std::string_view graph) const;
  static std::string graph_said(const protocol::GraphInfo& info, const GraphState& st, int node);
  // The graph's state with its body read again if its topic has been published since; null without its declaration.
  GraphState* graph_read(const std::string& graph, const protocol::PageBlock& block);
  void graph_shown(const protocol::GraphInfo& info, GraphState& st) const;
  void graph_focus_on(const protocol::GraphInfo& info, GraphState& st, int node, bool keep_anchor);
  void graph_open(const std::string& graph, const protocol::GraphInfo& info, GraphState& st, int node);
  // A chain framed (proposal 0021 §2.5): its shown steps fill the view at once, its first lit unless one of its steps
  // is; empty lets the framing go.
  void graph_frame(const protocol::GraphInfo& info, GraphState& st, const std::string& chain);
  static GraphOrbit graph_whole(const GraphState& st);  // the view that holds every thing shown (D509)
  static std::vector<std::size_t> graph_row(const GraphState& st, std::size_t chain);  // a chain's shown steps
  bool graph_key(const Input& in);
  bool graph_pointer(const Pointer& in);
  std::string_view mouse_hints() const;
  // A layer topic's items as last read, kept while its body is unchanged (by the serial set_topic gives it).
  struct MapBodyRead {
    std::uint64_t serial = 0;
    MapLayerBody body;
  };
  mutable std::map<std::string, MapBodyRead, std::less<>> map_bodies_;
  std::map<std::string, std::uint64_t, std::less<>> topic_serials_;
  std::uint64_t topic_serial_ = 0;
  float press_x_ = 0;  // where the left button went down on a map: a release near it chooses the item there
  float press_y_ = 0;
  const protocol::MapInfo* map_info(std::string_view map) const;
  const MapLayerBody& map_body(const std::string& topic, const MapLayerRules& rules, bool own) const;
  // A map's published layers, read: each shown or hidden, its items in its parts' order then its own.
  std::vector<MapLayerDrawn> map_layers_of(const protocol::MapInfo& info, MapLayerState& state);
  // The families the open page's maps' layers name for their items' detail (D312).
  std::vector<std::string> map_detail_families() const;
  // A section of blocks bound to those families alone, while no item of theirs is chosen: not drawn, no stop (D312).
  bool map_detail_waiting(const protocol::PageSection& section) const;
  bool says_nothing(const protocol::PageSection& section) const;  // a sentence alone, and none now (D419)
  std::vector<int> sides_of(const std::vector<protocol::PageSection>& list) const;  // D426
  bool map_walk_key(const Input& in, const std::string& map, MapLayerState& st);
  void map_choose(const std::string& map, const MapLayerState& st, int index);
  const protocol::PageBlock* map_block(std::string_view map) const;
  bool map_key(const Input& in);
  bool map_pointer(const Pointer& in);
  // The map's camera with its land and frame, or null where it is not drawn yet.
  MapCamera* map_camera(std::string_view map, const ReliefField*& field, Rect& frame);
  void zoom_map(std::string_view map, float factor, float at_x, float at_y);
  struct EditorSent {
    std::string topic;  // the document's
    std::string page;   // the page its editor is on
  };
  std::map<std::string, EditorSent, std::less<>> editor_sent_;  // a command's sender: what it was for
  struct EditorAt {
    const protocol::PageBlock* block = nullptr;
    std::string topic;
    EditorDocument doc;
    EditorState* state = nullptr;
    std::string eid;
  };
  // The editor a focus stop belongs to: its block, its document's topic, its document and its state; false if its topic
  // has published no document.
  bool editor_of(const Focus& f, EditorAt& out);
  Action editor_input(const Focus& f, const Input& in, bool& handled);
  Action editor_command(EditorAt& at, EditorPart part, const std::string& sender);
  void editor_set(EditorAt& at, const EditorField& field, protocol::Json value);
  static std::string editor_part_name(EditorPart part);
  std::string editor_hints(const Focus& f);  // the focused editor element's keys
  // An edit of an editor's text: a field, a list's item (item) or the draft's notes (an empty field), capped in
  // characters (0: none) as well as bytes.
  void start_editor_edit(EditKind kind, std::string id, std::string_view text, std::size_t chars,
                         const EditorAt& at, std::string field, std::size_t item, bool prose);
  std::vector<std::tuple<std::size_t, float, float>> prose_stops_;  // the edited prose's boundaries: offset, x, line top
  float prose_line_ = 0;                                            // its lines' height
  Rect caret_rect_{};
  Rect edit_box_{};                                         // the edited field, as the last layout drew it
  std::uint64_t edit_serial_ = 0;                           // the edits begun so far (D275)
  std::vector<std::pair<std::size_t, float>> edit_stops_;   // its drawn boundaries: a byte offset and its x
  std::string clipboard_;
  bool has_clipboard_ = false;
  // A report preview's Copy and Save (D263): "Copied" until its time, a Save awaiting its answer, and the words the
  // space answered a Save with, by "<topic>/copy" or "<topic>/save".
  std::map<std::string, std::int64_t, std::less<>> copied_until_;
  std::set<std::string, std::less<>> share_busy_;
  std::map<std::string, std::string, std::less<>> share_said_;
  std::map<std::string, std::string, std::less<>> share_refused_;  // a Save's refusal, kept across a republish

  // Shared by a view's copies, never changed: the focus stops and an open field point into it, and a copy's must
  // outlive the view it was made from (D469).
  std::shared_ptr<const protocol::SpacePages> pages_ = std::make_shared<const protocol::SpacePages>();
  std::vector<protocol::Setting> settings_;
  std::map<std::string, std::size_t, std::less<>> by_key_;
  protocol::Json values_ = protocol::Json::object();
  // The settings the player has changed whose space has not answered yet, or a moment ago (D440): how many answers are
  // on their way, the space's own value as it came meanwhile, and until when it is waited for once all are here.
  struct Chosen {
    int waiting = 0;
    std::optional<protocol::Json> stored;
    std::int64_t until = 0;
  };
  static constexpr std::int64_t kChosenMs = 1000;
  std::map<std::string, Chosen, std::less<>> changes_;
  void change_answered(std::string_view key, bool ok);
  void follow_values();  // the pages shown with a setting, as the values stand now
  std::map<std::string, std::string, std::less<>> refusals_;
  std::size_t prose_first_ = 0;  // the first line in sight of a field that its window can't hold whole (D536)
  std::map<std::string, std::string, std::less<>> acted_row_;  // the chosen row an action's last press was about (D535)
  void acted_on(const std::string& id, const protocol::PageAction& a);
  const std::string* refusal_of(const std::string& id) const;
  std::set<std::string, std::less<>> visit_refusals_;  // those of a form or a section, gone with the visit (D438)
  std::set<std::string, std::less<>> changed_;  // the space's own changed keys (D198)
  bool changed_known_ = false;
  std::map<std::string, protocol::InheritedValue, std::less<>> inherited_;
  std::map<std::string, protocol::Json, std::less<>> topics_;  // components' topic bodies (D181)
  std::map<std::string, std::string, std::less<>> greyed_;    // space.state's greyed pages and their words (D188)
  std::string inactive_;                                        // space.state's words for every page not named
  std::map<std::string, std::string, std::less<>> greyed_by_;  // and the setting behind a page's words (D389)
  std::set<std::string, std::less<>> collapsed_;
  std::set<std::string, std::less<>> advanced_open_;
  std::size_t page_ = 0;
  std::size_t tab_ = 0;         // the tab shown; past the last while none is (D432)
  std::size_t tab_wanted_ = 0;  // the one the player chose, or the first: shown whenever it has something (D432)
  // Which of the open page's tabs are there: each, but for one shown with a topic that holds nothing for it (D432).
  // What a newly chosen row draws comes a frame or two after it, once its mod has heard: until then, or kWithinMs at
  // most, the tabs are as they were for the row before, so that nothing jumps; and while it is not known whether the one
  // to be shown is there, none is drawn rather than the wrong one.
  static constexpr std::int64_t kWithinMs = 250;
  static constexpr std::int64_t kFromNextTick = -1;  // a wait begun before the host first gave the time
  std::vector<bool> tab_there_;
  std::map<std::string, bool, std::less<>> tabs_were_;  // by id, as last known on the page tabs_page_
  std::string tabs_page_;
  std::string tabs_wait_;       // the topics waited for
  std::int64_t tabs_due_ = 0;   // until when; 0: not waiting
  // Which of the shown tab's, or the page's, sections are there, as its tabs are (D443).
  std::vector<bool> section_there_;
  std::map<std::string, bool, std::less<>> sections_were_;  // by "page/tab/section", as last known on the open page
  std::string sections_at_;         // the page and tab they are of
  std::string sections_wait_;       // and the topics waited for
  std::int64_t sections_due_ = 0;   // until when; 0: not waiting
  bool sections_unknown_ = false;   // one of them is not known of yet: the page ends above it meanwhile
  bool section_went_ = false;       // one that was there is not since the stops were last built
  std::int64_t scope_due_ = 0;  // until when a scoped page's scope is waited for, before its plain list (D431)
  std::int64_t list_due_ = 0;   // until when a list on its way is waited for, before anything is said of it (D431)
  // The topics drawn on the open page before they were published, each until when nothing is said of it; 0 once said.
  std::map<std::string, std::int64_t, std::less<>> unsaid_;
  bool unsaid(const std::string& topic);
  void follow_edits();
  std::string list_wait_;       // its page and topic
  std::optional<bool> has_something(const protocol::TabShownWith& with, const std::string& topic, std::int64_t due) const;
  void settle_tabs();
  void settle_sections();
  bool section_there(const protocol::PageSection& section) const;
  bool draws(const protocol::PageSection& section) const;
  std::int64_t wait_from_now() const noexcept { return now_ms_ != 0 ? now_ms_ + kWithinMs : kFromNextTick; }
  bool tab_shows(std::size_t t) const { return t < tab_there_.size() && tab_there_[t]; }
  std::size_t tabs_shown() const;
  void show_tab(std::size_t t);         // the player's, or a reveal's
  bool focus_tab();  // focus on the tab shown, once the one it was in is gone; false if nothing better than the page's
                     // first control was there to stand on
  bool stands_ill_ = false;  // so it was: it is stood anew as more of the page comes
  // Focus kept on the element named `was` as the page is built again, or put where the player would look for it.
  void keep_focus(const std::string& was, std::size_t tab_was, bool scope_moved);
  void settle_waited();
  bool in_detail(const Focus& f) const;  // a stop of the shown tab's own: past the header, the list and the strip
  void go_into_tab();                    // the tab the player's focus is in is the one they chose
  void let_edit_go();                    // the field being typed in is drawn no longer
  bool drop_empty_item();                // a list's new item left empty, dropped; false if the edit is none
  void await_tab();
  bool tab_known() const;      // whether the tab to show is there, or the page has none to wait for
  bool opens_settled() const;  // whether the page's first control is known by now
  bool tab_focus_pending_ = false;       // the page opened with no tab to show yet, and no key has moved focus since
  // A flow (D278): a button's press waiting for its answer, which one; an action that opens a page, by where its answer
  // goes ("action:<id>", or a section action's "<section>/<id>"): the page that sent it and the page it opens.
  // A flow's presses not yet answered, oldest first (D278): the page and step each was sent from, and its go.
  struct FlowPress {
    std::string page;
    std::string step;
    std::string go;
  };
  std::deque<FlowPress> flow_sent_;
  bool flow_waiting() const;                    // the newest press was on the step shown, and waits for its answer
  std::optional<FlowPress> flow_answered(std::string_view where);  // the press an answer is for, by its button
  void arrive();  // a page just opened: its flow's step, and what stayed with the last visit gone
  struct Opening {
    std::string from;
    std::string to;
  };
  std::map<std::string, Opening, std::less<>> opens_;
  std::size_t flow_step() const;                 // the open flow's step the space publishes, or its first
  bool flow_optional(std::size_t step) const;    // a step the flow may skip (never its last)
  std::string flow_blocked() const;              // the space's words for what Next waits for, or empty
  bool flow_follow(std::string_view topic);      // a flow's state came: its step shown; whether it moved
  Action flow_press(const Focus& f);
  void flow_done();                              // Done answered: the flow's `then`, or the space's first page
  std::vector<RailEntry> rail_;
  RailContext context_;
  std::vector<Focus> focus_;
  Scope scope_ = Scope::page;
  std::size_t rail_focus_ = 0;
  std::size_t page_focus_ = 0;
  std::string confirming_;  // a destructive action's id, waiting for its second press
  std::optional<std::string> confirming_row_;  // the chosen row it was asked about, where it is about one (D535)
  // Its second press counts from then (D274: confirm_after_ms, up to 3000): 0, at once.
  std::int64_t confirm_armed_at_ = 0;
  bool confirm_waiting_ = false;  // armed later than now as last ticked: tick() redraws it once it is
  bool confirm_gone_ = false;  // a header switch asks, but its state is no longer off: drawn no more (D413)
  // Asks for `name`'s second press, counting only after `after_ms` (D274).
  void ask(std::string name, std::optional<std::uint32_t> after_ms, bool of_row = false);
  // Whether the confirmation asked for counts a press now.
  bool armed() const noexcept { return confirm_armed_at_ == 0 || now_ms_ >= confirm_armed_at_; }

  enum class CaptureKind : std::uint8_t { none, key, chord, choice, words };
  enum class CaptureStage : std::uint8_t { waiting, sent, asking };
  struct Capture {
    CaptureKind kind = CaptureKind::none;
    CaptureStage stage = CaptureStage::waiting;
    bool row = false;               // a row action's (Backspace: no key), or a setting's
    std::string command;            // the row action's command, or settings.set
    std::string key_field;          // the row action's key column, or "key"
    protocol::Json key_value;       // the row's key, or the setting's
    std::string title;              // "Change key: Tide Charts, Show the tide table"
    std::string words;              // a refusal's, or the question before a move
    protocol::Json value;           // what it sends: a key's name, or a chord
    std::size_t anchor = 0;         // the chord's pickers: indexes into the fourteen buttons
    std::size_t key = 12;
    std::size_t picker = 0;         // which of the two is focused
    // A choice's (D502): the topic whose choices it offers, the one in use, the one chosen here, and its search.
    std::string topic;
    std::string in_use;
    std::string picked;
    std::string query;
    std::string opener;             // the element that opened it, and its name as the button its command's answer
    std::string sender;             // belongs to (D501)
    float scroll = 0;
    bool follow = true;             // keep the chosen one in sight, until the wheel or the bar has scrolled
    // A row's words' (D511): the field's label, its most bytes and whether it wraps; in_use holds them as they were and
    // query what is typed.
    std::string label;
    std::size_t max = 0;
    bool prose = false;
  };
  Capture capture_;
  // What is moved on the screen (D506): its two numbers, each as it was, as it is now and as last sent.
  struct PlaceAxis {
    std::string key;
    double from = 0;
    double at = 0;
    double sent = 0;
    bool told = false;  // a change of it was sent: its last is still to come
  };
  struct Place {
    bool open = false;
    std::string title;
    std::array<PlaceAxis, 2> axis{};  // X, Y
    int held = -1;                // the arrow held: 0 up, 1 down, 2 left, 3 right
    bool by_mouse = false;        // ... by the mouse, whose hold the clock moves; a key's and the pad's repeats move theirs
    std::int64_t pressed_ms = 0;
    std::int64_t made = 0;        // the steps it has made since
    std::int64_t sent_ms = 0;
    std::size_t next = 0;         // whose turn it is to be sent
  };
  Place place_;
  std::vector<std::pair<std::string, double>> place_left_;  // sent at once, whatever is unanswered: it has ended
  std::string idle_words(const protocol::PageAction& a) const;  // why an action takes no press now, or empty (D503, D506)
  bool opens_place(const protocol::PageAction& a, const std::string& refusal);
  void place_step(int arrow, std::int64_t steps);
  void place_press(int arrow, bool by_mouse);
  bool place_held();             // the held arrow's steps up to now; true if it moved
  void place_usual();
  Action place_input(const Input& in);
  Action place_pointer(const Pointer& in);
  bool place_command(const std::string& key, double to, bool moving, protocol::Cmd& out);
  // One of a topic's choices as the window lists it (D502): what it sends, its words, and what is said of it beside them.
  struct Pick {
    std::string value;
    std::string label;
    std::string note;
  };
  std::vector<Pick> all_choices(bool& published) const;  // every one the topic has
  std::vector<Pick> found_choices(const std::vector<Pick>& all) const;  // those its search finds
  void open_choice(const std::string& command, const std::string& topic, std::string in_use, std::string title,
                   std::string key_field, protocol::Json key_value);
  void open_words(const protocol::RowAction& a, const protocol::Json& row, std::string title, protocol::Json key_value);
  void type_words();             // its field has the keys, what was typed in it
  Action take_words();
  void close_capture();
  void search_choices();         // its search field takes what is typed, where the list is long enough to have one
  void move_pick(int by);
  void choices_searched();       // another query: what is chosen is among what it finds
  Action take_pick();
  Action pick_pointer(const Pointer& in);
  bool caret_to(const Pointer& in);  // a press in the field being edited puts its caret there
  std::vector<std::pair<std::string, Rect>> pick_rects_;  // what the window has to press, as last laid out: "pick:<value>",
                                                          // "pick-search", "pick-ok" and "pick-cancel"; or the
                                                          // placing's (D506), "place:left" and so on
  Sheet sheet_;
  bool sheet_open_ = false;
  Rect sheet_close_{};  // its Close, as the last layout drew it
  Action capture_command(bool confirm) const;
  Action capture_input(const Input& in);
  float scroll_ = 0;
  bool follow_ = true;          // keep focus in view; false once the wheel has scrolled, until a key moves focus
  // A list page's list, longer than its frame (D382): how far it is scrolled in it, and whether it follows the chosen
  // row, as follow_ does focus; the frame as last laid out; and the page's scroll that has the detail at its top.
  float master_scroll_ = 0;
  bool master_follow_ = true;
  bool master_over_ = false;
  Rect master_frame_{};
  // The scroll bars (D495): a list page's list's and the page's, at their right edges, as last laid out. A press on the
  // thumb holds it where it was taken, one beside it brings its middle there, and the mouse moves it until its button is
  // let go. A bar of no height is not there.
  struct ScrollBar {
    Rect lane;        // where a press is the bar's: wider than what is drawn
    float top = 0;    // where its thumb runs
    float run = 0;    // ... and how far down it can go
    float thumb = 0;  // the thumb's height
    float most = 0;   // the scroll at the end of the run
  };
  enum class Held : std::uint8_t { none, page, master, choice };
  ScrollBar page_bar_{};
  ScrollBar master_bar_{};
  ScrollBar choice_bar_{};  // the window to choose from (D502)
  Held held_bar_ = Held::none;
  float held_at_ = 0;  // the pointer's place down the thumb
  bool take_bar(const Pointer& in);
  void move_bar(float y);
  float detail_offset_ = 0;
  // Where the page's stops are down it, from its top, in the last layout, for ↑ ↓ to read past what has none (D383); its
  // room on the display, and the furthest it scrolls.
  struct Stop {
    float top = 0;
    float bottom = 0;
    float foot = 0;       // what lies over the page's foot while it is read: a report's Copy and Save (D417)
    bool laid = false;
    bool pinned = false;  // in that bar itself, held at the page's foot: in sight wherever the page is
  };
  std::vector<Stop> stops_;
  // The stop whose line the last layout drew again at the page's top, its document open under it (D407), or none: it is
  // in sight, wherever its row is.
  std::size_t pinned_stop_ = static_cast<std::size_t>(-1);
  Rect room_{};
  float scroll_most_ = 0;
  float scale_ = 1;             // the last layout's effective scale
  std::vector<Hit> hits_;       // the last layout's
  std::vector<std::string> aimed_;  // what each hit is on, by name, once something changed since that layout (D405)
  bool aim_kept_ = false;
  std::size_t aimed_page_ = 0;  // the page that layout drew
  std::string unseen_;          // the focused element, if it was out of that layout's sight (D383)
  std::vector<Rect> segment_rects_;  // each choice's segments on the display, for its hit (D380)
  bool pointer_in_ = false;     // the pointer is over the menu: hover tints
  bool focus_shown_ = true;     // the focus ring is drawn (G42)
  bool pad_mode_ = false;       // the key hints as the pad's buttons (D242)
  bool compact_rows_ = true;    // ui.menu.table_rows is compact (D290), its default since D419
  std::string close_key_ = "F5";  // the menu's key (D406)
  bool plain_graphs_ = false;   // ui.menu.graphs is plain (D362)
  bool opaque_backdrop_ = false;  // the backdrop opaque: in HDR on auto, or the player's choice (D26)
  bool rail_collapsed_ = false; // the last layout's (D294)
  bool hints_shown_ = true;     // the key hints drawn (View, D242)
  std::string footer_;          // the footer's words as the last layout drew them
  float pointer_x_ = 0;
  float pointer_y_ = 0;
  // A press that ended an edit with its command, and the element it was made on, as it stood then: take_press().
  struct PressLeft {
    Pointer at;
    Scope scope = Scope::page;
    std::string name;
    Rect rect;
  };
  std::optional<PressLeft> press_left_;
  std::string drag_;            // a slider's key while its button is held
  Rect drag_track_{};
  std::set<std::string, std::less<>> absent_;         // pages of a later increment (set_increment)
  protocol::Json null_;                               // a key the space does not have
  std::vector<protocol::PageSection> no_sections_;    // a page with neither tabs nor sections

  // The top bar's stops and the Quick switches menu (D252): the focused stop's number (kTopSearch, kTopLive or
  // kTopQuick, also its hit's index; a quick row's hit is kQuickRow and on), the menu's focused row.
  static constexpr std::size_t kTopSearch = 0;
  static constexpr std::size_t kTopLive = 1000;
  static constexpr std::size_t kTopQuick = 1001;
  static constexpr std::size_t kQuickRow = 2000;
  // The search field's words while empty, as the browser's (U6, D333).
  static constexpr const char* kSearchWords = "Search pages and settings";
  static constexpr const char* kOpenBrowser = "Open in browser";
  static constexpr const char* kBlurred = "000.0.0:0000";  // what is drawn blurred in the address's place (D492)
  std::vector<std::size_t> top_stops() const;
  // A page's master list (D215): its name in focus ids (its topic, or for a list read a page at a time its page's id
  // and ".list"), its topic as watched (none for such a list), and its rows' body, wherever they come from (D254).
  std::string master_name(const protocol::PageMaster& m) const;
  struct Paged {  // a table's or a master list's rows read a page at a time (D254), by its key
    protocol::Json body = protocol::Json::object({{"columns", protocol::Json::array()}, {"rows", protocol::Json::array()}});
    bool answered = false;   // a page has come
    std::string signature;   // the args it was last asked with, the cursor aside: a change asks for the first page
    std::uint64_t serial = 0;
    bool loading = false;
    bool appending = false;  // the request in flight is Show more's
    bool more = false;       // Show more pressed
    std::string next;        // the space's cursor for the next page
    std::optional<double> total;
    std::string refused;     // the space's words, in place of rows
    bool fresh = false;      // new rows came past the first page: "New rows · Show"
    int pages = 0;
  };
  std::optional<bool> header_state(const protocol::PageAction& a) const;  // a header switch's state (D256)
  static bool has_drawer(const protocol::Json& table);  // a table with drawer columns (D256)
  // The columns a table's rows show in their drawers: those a narrow layout moved there (D327), then its own (D256).
  std::vector<std::string> drawer_columns_of(const protocol::PageBlock& block, const protocol::Json& table) const;
  // Each table's columns its last layout moved into the drawers, by the table (D327).
  std::map<std::string, std::vector<std::string>, std::less<>> narrow_moved_;
  static bool row_has_drawer(const protocol::Json& table, const protocol::Json& row);  // ... one it fills (D262)
  static bool is_stream(const protocol::PageBlock& block);  // a live feed or a log tail (D257)
  static std::string drawer_key(const protocol::Json& row, std::size_t index);
  // What a table's row opens under it (1.33, D400): its member of the block's family, or empty for none; and the one its
  // table's open row shows now.
  static std::string row_member(const protocol::PageBlock& block, const protocol::Json& row);
  std::string open_member(const protocol::PageBlock& block) const;
  // What a table's row is known by, for its drawer and its focus stop: its member's key where it opens one, so that the
  // open one stays the same as rows come before it (D405); else drawer_key.
  static std::string row_key(const protocol::PageBlock& block, const protocol::Json& row, std::size_t index);
  std::vector<std::string> row_families_;  // every table's row_detail family (D400)
  std::map<std::string, std::string, std::less<>> drawer_open_;  // a table's open row drawer, by its key (D256)
  // What opened last (§3.10, D325), as "section:<page>/<section>", "advanced:<page>/<section>", "drawer:<table>/<row>",
  // "quick", "capture" or "sheet", and the serial its fade in game goes by, counted up at each opening.
  std::string reveal_;
  std::uint64_t reveal_serial_ = 0;
  std::uint64_t reveal_drawn_ = 0;  // the last one something was drawn for: what the lists carry
  void opened(std::string what) {
    reveal_ = std::move(what);
    ++reveal_serial_;
  }
  // items[from, the end) marked as what opened, if `what` is it.
  void mark_reveal(DisplayList& out, std::string_view what, std::size_t from) const noexcept;
  // A live feed's rows as the view has drawn them (D325), by its topic: the highest seq drawn, and when each later
  // batch was first drawn, its first seq and its time; forgotten at a change of page, and by a layout that does not
  // draw it (its section folded, another tab, Reduce motion), so that rows are new only while it shows them, as the
  // browser's feed, unmounted, forgets them.
  struct FeedSeen {
    bool drawn = false;  // drawn by the layout under way
    bool known = false;  // drawn once since the page or the menu opened
    bool any = false;    // it held a row then or since
    std::uint64_t top = 0;
    std::vector<std::pair<std::uint64_t, std::int64_t>> born;  // {first seq, ms}, oldest first
  };
  // `topic`'s record on `page`, brought up to date with the rows it holds now.
  FeedSeen& see_feed(std::string_view page, const std::string& topic, const protocol::Json& rows);
  std::map<std::string, FeedSeen, std::less<>> feeds_;
  std::string feeds_page_;
  bool reduce_motion_ = false;
  bool pad_keyboard_ = false;  // set_pad_keyboard's
  // A new row's tint, held, then faded (§3.10).
  static constexpr std::int64_t kTintMs = tokens::dur::row_tint.ms + tokens::dur::row_fade.ms;
  // When the newest of the feeds' tints ends, or 0 with none: the host wakes then, so that the list drops it.
  std::int64_t tint_due() const noexcept;
  // A button's answers (D501). The press, by the element's name: shown while the mouse's button is down and for a moment
  // at least; the commands at work, each by its button; and what was said to a button last, for a moment.
  static constexpr std::size_t kAnyHit = static_cast<std::size_t>(-1);  // pressed by a key, not by a hit
  struct Press {
    std::string name;
    std::int64_t until = 0;
    bool down = false;
    std::size_t index = kAnyHit;  // its hit's, where several share a name (search's results)
  };
  struct AtWork {
    std::int64_t since = 0;
    bool shown = false;  // drawn at work: only once it takes a while, so that a quick answer does not flicker
  };
  struct Said {
    std::int64_t until = 0;
    bool taken = false;
  };
  enum class ButtonLook : std::uint8_t { rest, over, pressed, at_work, taken, refused };
  bool answers_ = false;
  Press press_;
  std::string last_sender_;
  std::map<std::string, AtWork, std::less<>> at_work_;
  std::map<std::string, Said, std::less<>> said_;
  void pressed(std::string name, bool down, std::size_t index = kAnyHit);
  void let_go();
  bool at_work(std::string_view element) const;
  void note_asked(const Action& action, const std::string& sender);
  bool answer_tick();                    // true if what a button shows ended or began
  std::int64_t answer_due() const noexcept;
  ButtonLook look_of(const std::string& name, bool over) const;
  std::map<std::string, Paged, std::less<>> paged_;
  std::uint64_t page_serial_ = 0;  // every page asked for, across pages and the menu's closes: never reset
  struct ScopeChoice {
    std::string id;
    std::string label;
    bool read_only = false;
  };
  std::vector<ScopeChoice> scope_choices() const;
  std::string scope_choice_;  // the player's choice; empty: the space's current
  bool is_family(std::string_view topic) const;
  const protocol::TopicInfo* family_of(std::string_view topic) const;  // the family of that name, or null
  // The open page's page sources (D254), each with its key: a table's cell_base, a master list's master_name.
  struct Source {
    std::string key;
    const protocol::PageSource* source = nullptr;
    const protocol::FilterBar* bar = nullptr;
    std::string bar_key;  // its filter bar's state's key (a master list's "master:<name>")
  };
  std::vector<Source> page_sources() const;
  protocol::Json page_args(const Source& source) const;
  const Paged* paged_of(std::string_view key) const;
  void master_changed();  // after its list's rows change: a chosen row it no longer has let go, the first chosen
  static constexpr std::size_t kTopScope = 1002;
  static constexpr std::size_t kTopBrowser = 1003;  // Open in browser, and the address beside it (D492)
  static constexpr std::size_t kTopAddress = 1004;
  std::string browser_address_;
  std::int64_t address_until_ = 0;  // on tick()'s clock, or kFromNextTick; 0: blurred
  int browser_room_ = 2;            // of the two, how many the bar had room for as last drawn
  std::string master_topic() const;
  const protocol::Json* master_body() const;
  void structure_editor(const Focus& f, Element& e) const;  // an editor's stop in structure() (U6, D336)
  bool has_quick() const noexcept { return pages_->quick && !pages_->quick->empty(); }
  Action quick_input(const Input& in);
  // Whether a held direction's repeat acts where focus is (D270): along the list focus is in (the rail, the top bar's
  // stops, a page's stops, a master's list, the Quick switches, a field's caret), and a slider's or a number field's
  // next step. Never across into another part of the menu, nor a link followed, a switch turned, a choice's next, a tab
  // or a page turned, a modal's key or a confirmation let go: those take a fresh press. Any other key's repeat: false.
  bool repeat_acts(const Input& in);
  // Where focus is, as far as a held direction's repeats go (D270): the rail, the top bar or the page; the page and its
  // tab; a master's list or the rest of the page; a field editing; the Quick switches or a modal open.
  struct Region {
    Scope scope;
    std::size_t page;
    std::size_t tab;
    bool list;
    bool editing;
    bool quick;
    bool modal;
    bool operator==(const Region&) const = default;
  };
  Region region() const;
  bool of_master_list(const protocol::PageMaster& m, const Focus& one) const;  // a list's rows and paging stops
  bool repeat_stays_ = false;  // the held press's repeats may act: the last fresh press left focus where it was
  Action flip_quick(std::size_t index, int step);
  const protocol::Json* latest(std::string_view topic) const;  // a held body first
  bool hold(std::string_view topic);
  void release_held();
  void note_sent(const Action& action);
  std::size_t top_focus_ = kTopSearch;
  bool quick_open_ = false;
  std::size_t quick_focus_ = 0;
  LiveMode live_mode_ = LiveMode::live;
  std::map<std::string, protocol::Json, std::less<>> pending_;  // held bodies, the newest of each topic
  std::size_t held_new_ = 0;
  bool releasing_ = false;
  std::int64_t now_ms_ = 0;
  std::int64_t applied_ms_ = 0;    // when Every 5 s last applied
  std::int64_t release_until_ = 0; // the player's command: nothing held until then
};

}  // namespace grace::view
