// space.h: how a host gives grace-serve its spaces (§2.9, §6.1, D81), and how each space hears from the views and
// answers them. A host (graceui.dll for the spaces its consumers register, grace-dev for fixtures, EldenNet's launcher
// off game, G29) calls Server::add_space with a SpaceDescription and gets a SpacePort, which the space then uses from a
// thread of its own, as the ABI's poll, publish and answer are used (§6.2):
//
//   - poll: what the views want of the space, one event at a time, never waiting: a topic now watched by at least one
//     view, a topic no longer watched by any (so that a space builds nothing nobody watches, §2.4), and the commands the
//     views sent it, each the space's own (declared) and still for its one validating entry point to check (invariant
//     3). The commands wait in a queue of 32 per space (§6.8); when it is full the newest is dropped, its view told
//     rate_limited, and one log line written, so nothing ever blocks.
//   - publish: a state (its whole body and revision) or stream rows of one of its declared topics, encoded once and
//     sent to every view that watches it (§2.4, D55); a state at most 4 times a second to each view, the newest.
//   - answer: the result of one command, sent to the view that asked it and to no other.
//
// The server routes nothing across spaces: a view reaches only the spaces its welcome named, and a topic or command a
// space did not declare is answered unknown_topic or unknown_command without reaching it (invariant 3, D81). Every
// method of SpacePort is thread-safe and noexcept; the event callback runs on the server's I/O thread and must return
// at once.
#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "grace/protocol/messages.h"
#include "grace/serve/tiles.h"

namespace grace::serve {

// What the server knows of a space: what welcome names (its id, name, version, increment and settings schema), the
// topics it publishes and the commands it takes, as its page data declares them (D160).
struct SpaceDescription {
  protocol::SpaceInfo info;
  std::vector<protocol::TopicInfo> topics;
  std::vector<std::string> commands;
  // The commands a destructive action of its pages sends, in a page's head or on a table's rows (D192): the server
  // refuses one whose args lack `"confirm": true` with confirm_required, and the space never sees it (§7.3, D173).
  std::vector<std::string> destructive;
  // The commands a table's row secret sends (D194): their value is never logged or echoed, and the server drops any
  // body from their result, so that only ok or a refusal's words come back (invariant 5).
  std::vector<std::string> secret;
  // The commands the space names slow (D216): their answer may take up to kSlowAnswerDeadline, not kAnswerDeadline.
  std::vector<std::string> slow;
  // What a paired device may never do (D221, §7.2 item 16): the commands the space names sensitive, and its settings
  // marked sensitive or holding a secret, each with its home page (for a reset of a page, or of all).
  std::vector<std::string> sensitive;
  struct SensitiveKey {
    std::string key;
    std::string home;
  };
  std::vector<SensitiveKey> sensitive_keys;
  // The commands that take one file by the upload route (D226, §7.2 item 18), each declared and sensitive: never sent
  // as a plain cmd, and never from a paired device.
  std::vector<std::string> files;
  // The commands whose answer may give the page a file to save (D464), each declared and sensitive: never from a paired
  // device.
  std::vector<std::string> downloads;
  // The space's page data (space_pages), which the framework's own topic "pages" carries to a view that subscribes to
  // it: the server answers that sub itself, from this, and the space never sees it (D166, D169). Null: no such topic.
  protocol::Json pages;
  // The same page data for a paired device (D264): its pc_only pages left out, and every link to one. Null where the
  // space has none, so a device gets `pages` itself.
  protocol::Json device_pages;
  // The settings homed on pc_only pages (D264): left out of the settings topic as a paired device gets it.
  std::vector<std::string> pc_settings;
  // Where a report preview draws its body (D263): its topic (a family's members too) and, where the block names one,
  // the field of the topic's body it draws. The `share` there, the space's text of this PC's report, is left out of
  // what a paired device receives, whether or not the block offers Copy or Save.
  struct SharedBody {
    std::string topic;
    std::string field;  // empty: the topic's body itself
    bool operator==(const SharedBody&) const = default;
  };
  std::vector<SharedBody> shared;
  // Its maps (D296): what the tile route holds a request to before the space hears of it (D299).
  std::vector<MapBounds> maps;
  // The map of that id, or null.
  const MapBounds* map(std::string_view id) const noexcept;
};

// A space's maps as registration holds them (D296): ids of 1 to 32 of a-z, 0-9, '.', '_' and '-', each once; one to six
// levels of 1 to 64 tiles a side, level 0's scale 1 and each next smaller, above 0; heights of 1 to 64 tiles a side and
// 1 to 6 levels, with metres; metres two numbers of 1 to 1,000,000; each revision a state topic of the space's own,
// neither a family, private, settings nor space.state, and no two maps' the same. False, with the words why, if not.
bool check_maps(const protocol::SpacePages& pages, std::string& why);

// A space's graphs as registration holds them (D361, proposal 0020): ids of 1 to 32 of a-z, 0-9, '.', '_' and '-', each
// once; 1 to 16 kinds and 1 to 8 link kinds, each id of [a-z0-9._/-] once; a detail family a family topic of the
// space's, not private; and every graph block naming one of them, its topic a state topic of the space's own, neither a
// family, private, settings nor space.state. False, with the words why, if not.
bool check_graphs(const protocol::SpacePages& pages, std::string& why);

// The framework's topic that carries a space's page data to a view (D166): every space has it, answered by the server.
inline constexpr std::string_view kPagesTopic = "pages";

// Whether `topic` is a member of a family `description` declares (D215): "<family>/<key>", the family a state topic
// marked as one, the key not empty and with no '/'. A view watches a member, and a space publishes it, as a state.
bool family_member(const SpaceDescription& description, std::string_view topic) noexcept;

// Whether `command` takes a file by the upload route (D226).
bool file_command(const SpaceDescription& description, std::string_view command) noexcept;

// Whether `command`'s answer may give the page a file (D464).
bool download_command(const SpaceDescription& description, std::string_view command) noexcept;

// A description from a space's page data and settings description, as grace-pages and a mod's register_pages give them.
SpaceDescription describe_space(const protocol::SpacePages& pages, const protocol::SettingsDescription& settings,
                                std::string version, std::string increment);

// Whether a command may reach its space: one no destructive action sends, or one whose args hold "confirm": true
// (§7.3, D173). Every view's commands are held to it, the in-game menu's too.
bool confirmed(const SpaceDescription& description, std::string_view command, const protocol::Json& args) noexcept;

// Whether a command is one a paired device may never send (D221, §7.2 item 16): one the space names sensitive, a row
// secret's (D194), settings.set of a sensitive key, or settings.reset of a sensitive key, of a page that homes one, or
// of all while the space has one. The server refuses it from the network listener; the space never sees it.
bool sensitive_command(const SpaceDescription& description, std::string_view command,
                       const protocol::Json& args) noexcept;

// Where a command's result goes: the connection that sent it (never taken from a payload, §7.2 item 11) and its id.
struct CommandRef {
  std::uint64_t connection = 0;
  std::uint32_t id = 0;
  bool secret = false;  // a row secret's command (D194): its result goes back without a body
  bool download = false;  // a download command (D464): its result may give the page a file
};

// An uploaded file's bytes (G28, D226, §7.2 item 18), handed to the space with its command: zeroed when the last holder
// lets go, so that nothing of the file stays in GraceUI's memory once the space has taken it.
class FileBytes {
 public:
  explicit FileBytes(std::size_t size) : bytes_(size) {}
  ~FileBytes();
  FileBytes(const FileBytes&) = delete;
  FileBytes& operator=(const FileBytes&) = delete;
  std::span<std::uint8_t> bytes() noexcept { return bytes_; }
  std::span<const std::uint8_t> bytes() const noexcept { return bytes_; }

 private:
  std::vector<std::uint8_t> bytes_;
};

// A tile a view asks a space for (D298): one of its declared maps, the kind, the revision the view read, the level, and
// x and y in that level's grid, already held to what the map declared.
struct TileKey {
  std::string map;
  TileKind kind = TileKind::image;
  std::uint32_t rev = 0;
  std::uint32_t level = 0;
  std::uint32_t x = 0;
  std::uint32_t y = 0;
  bool operator==(const TileKey&) const = default;
};

// What a space answers a tile with (D298): its bytes (of the kind's size, D297), "none" (no tile here, or nothing of it
// shown), or "stale" (a revision no longer current).
enum class TileStatus : std::uint8_t { bytes, none, stale };

// What answer_tile says (D298): taken; refused (a wrong length, or no request waits for this reply); or too late (the
// request had timed out, and its view got "none").
enum class TileAnswer : std::uint8_t { ok, refused, too_late };

struct SpaceEvent {
  enum class Kind : std::uint8_t {
    none,       // nothing is waiting
    watched,    // `topic` is now watched by a view: publish it (a stream from its oldest row still held)
    unwatched,  // `topic` is watched by no view: stop building it
    command,    // `command` with `args`, for the space to validate and apply, then answer(reply, ...)
    tile,       // `tile`, for the space to answer with answer_tile(reply, ...) (D298)
  };
  Kind kind = Kind::none;
  std::string topic;
  std::string command;
  protocol::Json args;
  CommandRef reply;
  // With command: the view that sent it, from the channel it came on (§7.3, D224): this PC's browser or a paired device.
  protocol::CommandView view = protocol::CommandView::browser;
  // With a file command (D226): the file, its SHA-256 checked against the ticket's; null for any other command.
  std::shared_ptr<const FileBytes> file;
  // With tile: the tile asked for.
  TileKey tile;
};

namespace detail {
struct Hub;
struct PortState;
}  // namespace detail

class SpacePort {
 public:
  SpacePort(const SpacePort&) = delete;
  SpacePort& operator=(const SpacePort&) = delete;
  ~SpacePort();

  const SpaceDescription& description() const noexcept;

  // The next event at once: false (and Kind::none) when nothing is waiting. Changes of watching come before commands,
  // and a topic watched and unwatched again before a poll is not reported at all; one unwatched and watched again is
  // reported as both, since what was held of it is gone and it is to be published anew (D405).
  bool poll(SpaceEvent& event) noexcept;

  // A protocol::State or protocol::Rows of one of this space's declared topics, of its shape (its space field is set
  // to this space's id, whatever it held): false if it is neither, names another topic or shape, is past the frame's
  // limit (256 KiB, or 100 rows), or the space was removed. Taken only while the topic is watched; once it is not, it
  // is dropped. A stream's rows follow on from the last ones (from_seq the next sequence number, or a gap, which
  // starts the stream over there); an empty batch past a gap clears the stream in every view (protocol 1.1).
  bool publish(protocol::Message message) noexcept;

  // The result of one command: ok, or an error code, with an optional body. False if it is both or neither, or the
  // space was removed; a result for a view that has gone is dropped.
  bool answer(const CommandRef& reply, protocol::Result result) noexcept;

  // As answer, for a download command that went well (D464): its result, ok, and the file it gives the page that asked,
  // the bytes copied before this returns. False, and the command still unanswered, for another command's, an error, a
  // name file_name_ok refuses, or no bytes or more than protocol::kFileMax.
  bool answer_file(const CommandRef& reply, protocol::Result result, std::string_view name,
                   std::span<const std::uint8_t> bytes) noexcept;

  // The answer to one tile request (D298), from any thread: its bytes, copied before this returns, of exactly the size
  // of the tile's kind with TileStatus::bytes, and none with none or stale. A request is answered once.
  TileAnswer answer_tile(const CommandRef& reply, TileStatus status, std::span<const std::uint8_t> bytes) noexcept;

  // False once the space has been removed from its server.
  bool registered() const noexcept;

 private:
  friend class Server;
  SpacePort(std::shared_ptr<detail::Hub> hub, std::shared_ptr<detail::PortState> state) noexcept;

  std::shared_ptr<detail::Hub> hub_;
  std::shared_ptr<detail::PortState> state_;
};

// Called on the server's I/O thread whenever an event is queued for the space: a host wakes the space's thread with it.
using SpaceWake = std::function<void()>;

}  // namespace grace::serve
