// SPDX-License-Identifier: MIT
// registry.h: the mods' spaces across the ABI (D169, §6.2, D75, D81): each mod's one space, registered with its page
// data and settings description, checked, and handed to grace-serve when it asks for the browser view; the bridge
// protocol's frames in both directions, the same JSON frames as the WebSocket: a mod publishes state and rows frames,
// polls watched, unwatched and command events as sub, unsub and cmd frames, and answers each command with a result frame
// by the reply handle its event gave, once, within kAnswerDeadline or GraceUI answers it `internal`. GraceUI routes and
// checks; the space validates its own commands (invariant 3). Every method is thread-safe and never waits for a view:
// the mods call it from threads of their own, GraceUI's own thread from its own. No Win32: tested on Linux against the
// real server.
#pragma once

#include <atomic>

#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <span>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "grace/protocol/messages.h"
#include "grace/serve/server.h"
#include "grace/serve/space.h"

namespace grace::spaces {

inline constexpr std::uint32_t kViewGame = 1;     // GRACEUI_VIEW_GAME
inline constexpr std::uint32_t kViewBrowser = 2;  // GRACEUI_VIEW_BROWSER
// A stream's rows the menu keeps (D257): its newest, a page's worth to read in game; the browser view keeps its ring.
inline constexpr std::size_t kGameStreamRows = 200;
inline constexpr std::size_t kMaxSpaces = 16;     // mods' spaces in a session (EST)
inline constexpr std::chrono::milliseconds kAnswerDeadline{10000};  // a command unanswered past this: internal (EST)
inline constexpr std::chrono::milliseconds kGameTileDeadline{10000};  // an in-game tile unanswered past this: none (D302)
inline constexpr std::chrono::milliseconds kSlowAnswerDeadline{90000};  // a slow command's (D216): a model's draft (EST)
inline constexpr std::size_t kMaxPending = 256;  // commands polled and not yet answered, across every space (EST)

enum class Status : std::uint8_t {
  ok,
  refused,    // the input fails (with `why`, in words that never quote it)
  duplicate,  // a second space for one mod, or an id another holds
  full,       // kMaxSpaces; or, for poll, the mod's buffer is too small (`length` the size needed; the event is kept)
  too_new,    // page data for a protocol minor above this GraceUI's (D264): refused, `why` naming both
  not_yet,    // publish from a mod that has registered no space (graceui.h: _NOT_YET before register_pages, D286)
};

enum class EventKind : std::uint8_t { none = 0, watched = 2, unwatched = 3, command = 4, tile = 12 };  // GRACEUI_EVENT_*

struct Registration {
  std::uint32_t views = 0;      // kViewGame | kViewBrowser
  std::string version;          // "1.2.0", named in welcome
  std::string increment;        // "0.2", named in welcome
  std::string_view pages;       // space_pages JSON (D160): its "space" must be the mod's id
  std::string_view settings;    // settings_description JSON
  bool takes_files = true;      // built for ABI 1.6 or later (D226): a space with file commands needs it
  bool takes_tiles = true;      // built for ABI 1.12 or later (D298): a space with maps needs it
};

// A file command's file, for poll (ABI 1.6, D226): the mod's buffer, and the file's length written back (0: none).
struct FileOut {
  std::uint8_t* buffer = nullptr;
  std::uint64_t capacity = 0;
  std::uint64_t length = 0;
  bool takes = false;  // the mod's event has the file's fields: a file command reaches it; else GraceUI answers it
};

// The file a download command's answer gives the page that asked (ABI 1.24, D464): the mod's own, for the call.
struct GivenFile {
  std::string_view name;
  std::span<const std::uint8_t> bytes;
};

class Registry {
 public:
  using Log = std::function<void(std::string_view)>;
  explicit Registry(Log log = {});
  ~Registry();
  Registry(const Registry&) = delete;
  Registry& operator=(const Registry&) = delete;

  // A mod's space, decoded and checked (its id the mod's own, its views known, its pages and settings agreeing, every
  // default valid), kept for the session; added to the server now if one is attached and it asks for the browser view.
  Status add(std::uint64_t owner, std::string_view mod_id, const Registration& registration, std::string& why);
  // The mod has disconnected: its space leaves the server, and its unanswered commands are dropped.
  void remove_owner(std::uint64_t owner) noexcept;
  // Whether any space asks for the browser view (the server runs while one does, §7.2 item 1).
  bool wants_browser() const noexcept;
  std::size_t count() const noexcept;

  // The server every browser space is added to, once for the session (its object outlives the registry's use of it;
  // the server itself may stop and start again). Spaces registered later join it as they come.
  void attach(serve::Server& server);

  // A state or rows frame of the mod's own space, of one of its declared topics and of that topic's shape, at most the
  // protocol's 256 KiB: ok (dropped if no view watches the topic, or no server runs), or refused with `why`.
  // A refused frame or answer is logged with its reason, each such line once and 64 in a session, so that a mod that keeps
  // on cannot push everything else out of the log (D512): never the frame's words, nor a topic's member.
  Status publish(std::uint64_t owner, std::string_view frame, std::string& why);
  // The mod's next event, written as a frame into `buffer`: ok with `kind` (none when nothing waits); full, with
  // `length` the size needed and the event kept for the next call, when `capacity` is too small.
  Status poll(std::uint64_t owner, char* buffer, std::uint64_t capacity, EventKind& kind, std::uint64_t& reply,
              std::uint64_t& length);
  // As poll, with a file command's file (D226) written into `file`'s buffer beside the frame: full when either does
  // not fit, both lengths set and the event kept. A mod that takes no files is never given a file command: GraceUI
  // answers it not_now. The registry lets go of the file once written (FileBytes zeroes it with its last holder).
  Status poll(std::uint64_t owner, char* buffer, std::uint64_t capacity, EventKind& kind, std::uint64_t& reply,
              std::uint64_t& length, FileOut& file);
  // The result frame of the command `reply` names: ok, or refused (not a result, not the mod's command, answered
  // already, or past its deadline). Its space and id are set by the registry, whatever the frame held.
  // With `file`, a download command's alone (D464): refused, and the command still waiting, for any other, an error, or
  // a file whose name or length the server refuses.
  Status answer(std::uint64_t owner, std::uint64_t reply, std::string_view frame, std::string& why,
                const GivenFile* file = nullptr);
  // A tile's answer (D298): ok; refused (no tile request of the mod's waits for this reply, or a length not its kind's,
  // D297); too_late (the request timed out, and its view got none).
  enum class TileAnswered : std::uint8_t { ok, refused, too_late };
  TileAnswered answer_tile(std::uint64_t owner, std::uint64_t reply, serve::TileStatus status,
                           std::span<const std::uint8_t> bytes);
  // Commands unanswered past kAnswerDeadline are answered `internal`, one log line each naming the space; answers how
  // many. GraceUI's own thread calls it about once a second while any command waits.
  std::size_t expire(std::chrono::steady_clock::time_point now);
  std::size_t pending() const noexcept;

  // ---- The in-game view's side (D171), for the menu on GraceUI's own thread. The menu watches a topic as a view does:
  // the mod hears WATCHED when the first of the menu and the browser's views watches it, and UNWATCHED when neither
  // does. A state the mod publishes to a topic the menu watches is kept, the newest, for the menu to take. The menu's
  // commands reach the mod as any view's do, with a reply handle and the same deadline; their results wait for it.
  struct GameSpace {
    std::string id;
    std::string name;
    std::string increment;  // as it registered: a page of a later one is absent (D173)
    std::shared_ptr<const protocol::SpacePages> pages;
    std::shared_ptr<const protocol::SettingsDescription> settings;
  };
  struct GameResult {
    std::uint64_t ticket = 0;  // game_command's
    protocol::Result result;
  };
  // Called (outside the lock, from any thread) when something waits for the menu: a space came or went, a state it
  // watches was published, a result of its came back.
  void set_game_wake(std::function<void()> wake);
  // Called with a space's owner (its consumer) whenever an event waits for its poll: a view's watch, unwatch or
  // command, from the browser (on the server's I/O thread) or the menu. It takes no lock and must never wait: the host
  // sets the mod's wait handle (D212). Set once, before any space is added.
  using OwnerWake = void (*)(std::uint64_t owner) noexcept;
  void set_owner_wake(OwnerWake wake) noexcept { owner_wake_->store(wake, std::memory_order_release); }
  // The spaces that asked for the game's view, in the order they registered.
  std::vector<GameSpace> game_spaces() const;
  // open_page's check (D375): the space `owner` registered has the game's view and a page `page` the game's menu shows
  // (not browser_only). Its id is written to `space_id`.
  bool game_page(std::uint64_t owner, std::string_view page, std::string& space_id) const;
  std::uint64_t spaces_revision() const noexcept;
  void game_watch(std::string_view space, std::string_view topic, bool on);
  // The newest state of a topic the menu watches, if newer than `seen`.
  bool game_state(std::string_view space, std::string_view topic, std::uint64_t seen, protocol::Json& body,
                  std::uint64_t& rev) const;
  // The menu's command to a mod's space: false if the space is not there or too many commands wait; `ticket` names
  // its result.
  bool game_command(std::string_view space, protocol::Cmd command, std::uint64_t& ticket);
  std::vector<GameResult> take_game_results();
  // The in-game map's tiles (D302): asked of a space through its poll as a view's are, GRACEUI_EVENT_TILE with the same
  // frame, held first to what its map declared; at most kMaxTileRequests of a space's wait. False if the space is not
  // the game's, the map is not its own, the tile is outside what the map declared, or 8 wait. Its answer, or "none"
  // once kGameTileDeadline has passed or the space has gone, waits in take_game_tiles under `ticket`. `none`: never to
  // be asked (no such space or map, or a tile outside it), drawn as none; `busy`: 8 wait, to be asked again once one
  // has come (the map review, GraceUI 0.2.106).
  struct GameTile {
    std::uint64_t ticket = 0;
    serve::TileStatus status = serve::TileStatus::none;
    std::vector<std::uint8_t> bytes;
    bool timed_out = false;  // unanswered in its time, or its space gone: none for now
  };
  enum class TileAsked : std::uint8_t { asked, none, busy };
  TileAsked game_tile(std::string_view space, const serve::TileKey& key, std::uint64_t& ticket);
  std::vector<GameTile> take_game_tiles();
  std::size_t game_tiles_waiting() const noexcept;

 private:
  struct Space;
  struct Pending;
  Space* find(std::uint64_t owner) noexcept;
  const Space* find(std::uint64_t owner) const noexcept;
  static void give_held(const Space& space, const std::string& topic);  // under the lock, the space's port attached

  Status take_frame(std::uint64_t owner, std::string_view frame, std::string& why);
  Status take_answer(std::uint64_t owner, std::uint64_t reply, std::string_view frame, std::string& why,
                     const GivenFile* file);
  void say_refused(std::uint64_t owner, const char* what, const std::string& why, const char* after);

  Log log_;
  mutable std::mutex mutex_;
  std::set<std::string, std::less<>> said_;  // the refusals logged, under the lock
  serve::Server* server_ = nullptr;
  std::vector<std::unique_ptr<Space>> spaces_;
  std::vector<Pending> pending_;
  // Tile requests polled by their mods and not yet answered (D298): the reply the mod holds, its space's request, and
  // when it was polled, so that one the server has long timed out is let go.
  struct TileWait {
    std::uint64_t reply = 0;
    std::uint64_t owner = 0;
    serve::CommandRef ref;
    std::chrono::steady_clock::time_point polled;  // a game tile's: when it was asked
    bool game = false;                             // the in-game composer's (D302): its answer waits in game_tiles_
    serve::TileKind kind = serve::TileKind::image; // a game tile's, for its answer's length
    bool expired = false;                          // a game tile past its time: answered none, a late answer too late
  };
  std::vector<TileWait> tile_waits_;
  std::vector<GameTile> game_tiles_;
  std::uint64_t next_reply_ = 1;
  std::uint64_t spaces_revision_ = 1;
  std::vector<GameResult> game_results_;
  std::function<void()> game_wake_;
  void wake_game() const;
  // Shared with each space's wake, which the server's thread may call while a registry goes (a test's or a tool's: the
  // game's lives as long as the process).
  using SharedWake = std::shared_ptr<std::atomic<OwnerWake>>;
  SharedWake owner_wake_ = std::make_shared<std::atomic<OwnerWake>>(nullptr);
  void wake_owner(std::uint64_t owner) const noexcept { signal(*owner_wake_, owner); }
  static void signal(const std::atomic<OwnerWake>& held, std::uint64_t owner) noexcept {
    if (const OwnerWake wake = held.load(std::memory_order_acquire); wake != nullptr) {
      wake(owner);
    }
  }
  serve::SpaceWake wake_of(std::uint64_t owner) const {
    return [held = owner_wake_, owner] { signal(*held, owner); };
  }
};

}  // namespace grace::spaces
