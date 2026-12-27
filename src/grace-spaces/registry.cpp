// SPDX-License-Identifier: MIT
// registry.cpp: the mods' spaces across the ABI (registry.h, D169).
#include "grace/spaces/registry.h"

#include <algorithm>
#include <cstring>
#include <deque>
#include <map>
#include <set>
#include <optional>
#include <utility>
#include <variant>

#include "grace/pages/settings_store.h"
#include "grace/protocol/frame.h"
#include "grace/serve/downloads.h"
#include "grace/view/page_view.h"

namespace grace::spaces {

struct Registry::Space {
  std::uint64_t owner = 0;
  std::string id;
  std::uint32_t views = 0;
  serve::SpaceDescription description;
  std::shared_ptr<const protocol::SpacePages> pages;
  std::shared_ptr<const protocol::SettingsDescription> settings;
  std::shared_ptr<serve::SpacePort> port;  // while it is a browser space and a server is attached
  // The in-game view's side (D171): what the browser's views and the menu watch, the menu's events for the mod, the
  // newest state of each topic the menu watches.
  std::set<std::string, std::less<>> browser_watched;
  std::set<std::string, std::less<>> game_watched;
  struct Internal {
    EventKind kind;
    std::string frame;
    std::uint64_t reply;
  };
  std::deque<Internal> internal;
  std::map<std::string, std::pair<std::uint64_t, protocol::Json>, std::less<>> game_states;
  std::string held_frame;                  // an event the mod's buffer was too small for, kept for its next poll
  EventKind held_kind = EventKind::none;
  std::uint64_t held_reply = 0;
  std::shared_ptr<const serve::FileBytes> held_file;  // a file command's file, with its held frame (D226)
  protocol::Json described;                // its settings description as it registered it, encoded once
  bool secret_masked = false;              // a secret's value was masked once already (logged once)
};

struct Registry::Pending {
  std::uint64_t reply = 0;
  std::uint64_t owner = 0;
  serve::CommandRef ref;
  std::chrono::steady_clock::time_point deadline;
  bool game = false;    // the menu's: its result waits in game_results_
  bool slow = false;    // one the space names slow (D216): its deadline is kSlowAnswerDeadline
  std::uint32_t id = 0; // the command's id, as its view numbered it
};

namespace {

bool view_flags(std::uint32_t views) noexcept { return views != 0 && (views & ~(kViewGame | kViewBrowser)) == 0; }

bool slow_command(const serve::SpaceDescription& description, std::string_view name) {
  return std::find(description.slow.begin(), description.slow.end(), name) != description.slow.end();
}

template <class T>
bool decode_json(std::string_view text, T& out, std::string& why, const char* what) {
  protocol::Json json = protocol::Json::parse(text.begin(), text.end(), nullptr, false);
  protocol::DecodeError error;
  if (json.is_discarded() || !json.is_object()) {
    why = std::string(what) + " is not a JSON object";
    return false;
  }
  if (!decode(json, out, "", error)) {
    why = std::string(what) + ": " + error.field + ": " + error.why;
    return false;
  }
  return true;
}

}  // namespace

Registry::Registry(Log log) : log_(std::move(log)) {}
Registry::~Registry() = default;

Registry::Space* Registry::find(std::uint64_t owner) noexcept {
  for (const auto& space : spaces_) {
    if (space->owner == owner) {
      return space.get();
    }
  }
  return nullptr;
}

const Registry::Space* Registry::find(std::uint64_t owner) const noexcept {
  for (const auto& space : spaces_) {
    if (space->owner == owner) {
      return space.get();
    }
  }
  return nullptr;
}

Status Registry::add(std::uint64_t owner, std::string_view mod_id, const Registration& in, std::string& why) {
  if (!view_flags(in.views)) {
    why = "its views are neither the game's nor the browser's";
    return Status::refused;
  }
  if (in.version.empty() || in.increment.empty() || in.increment.size() > 16) {
    why = "no version or increment";
    return Status::refused;
  }
  protocol::SpacePages pages;
  protocol::SettingsDescription settings;
  {
    // Page data written for a newer GraceUI (D264): what this one does not read would be drawn without it (an ungated
    // page, a device shown a page kept to this PC), so it is refused, both minors named. Read before the whole is
    // decoded, since a newer minor's page data usually holds what this GraceUI cannot decode at all.
    const protocol::Json raw = protocol::Json::parse(in.pages.begin(), in.pages.end(), nullptr, false);
    if (raw.is_object() && raw.contains("minor") && raw["minor"].is_number_unsigned() &&
        raw["minor"].get<std::uint64_t>() > protocol::kProtocolMinor) {
      why = "page data for protocol 1." + std::to_string(raw["minor"].get<std::uint64_t>()) +
            "; this GraceUI reads up to 1." + std::to_string(protocol::kProtocolMinor);
      return Status::too_new;
    }
  }
  if (!decode_json(in.pages, pages, why, "its page data") ||
      !decode_json(in.settings, settings, why, "its settings description")) {
    return Status::refused;
  }
  if (pages.space != mod_id) {
    why = "its page data names another space than the mod's own id";
    return Status::refused;
  }
  if (mod_id == "graceui") {
    why = "graceui is GraceUI's own space's id";  // one space an id, in both views (invariant 3, D81)
    return Status::refused;
  }
  if (!in.takes_files && pages.file_commands && !pages.file_commands->empty()) {
    why = "its file commands need ABI 1.6, which hands a file to the mod (D226)";
    return Status::refused;
  }
  if (!serve::check_maps(pages, why)) {
    return Status::refused;  // what the tile route holds a request to (D296, D299)
  }
  if (!serve::check_graphs(pages, why)) {
    return Status::refused;  // a graph's declaration and blocks whole (D361)
  }
  if (!in.takes_tiles && pages.maps && !pages.maps->empty()) {
    why = "its maps need ABI 1.12, which asks the mod for their tiles (D298)";
    return Status::refused;
  }
  for (const protocol::TopicInfo& topic : pages.topics) {
    if (topic.id == "pages") {
      why = "pages is the framework's own topic";  // the server sends a space's page data as it registered them (D169)
      return Status::refused;
    }
  }
  for (const protocol::Page& page : pages.pages) {
    for (const protocol::PageAction& action : page.actions.value_or(std::vector<protocol::PageAction>{})) {
      if (action.tone == protocol::ActionTone::destructive && (!action.confirm || action.confirm->empty())) {
        // The confirmation is the framework's (§7.3, D173): its words are what the second press shows.
        why = "a destructive action without its confirm text";
        return Status::refused;
      }
    }
  }
  pages::SettingsStore store;  // every default valid, no key twice
  view::PageView view;         // pages and settings agree: every key on a page is described, every page is known
  if (!store.load(settings, why) || !view.load(pages, settings, why)) {
    return Status::refused;
  }
  auto space = std::make_unique<Space>();
  space->owner = owner;
  space->id = std::string(mod_id);
  space->views = in.views;
  space->description = serve::describe_space(pages, settings, in.version, in.increment);
  space->pages = std::make_shared<const protocol::SpacePages>(std::move(pages));
  space->described = protocol::encode(settings);
  space->settings = std::make_shared<const protocol::SettingsDescription>(std::move(settings));

  std::lock_guard<std::mutex> lock(mutex_);
  if (find(owner) != nullptr) {
    why = "the mod has a space already";
    return Status::duplicate;
  }
  for (const auto& other : spaces_) {
    if (other->id == space->id) {
      why = "another mod's space has this id";
      return Status::duplicate;
    }
  }
  if (spaces_.size() >= kMaxSpaces) {
    why = "the session holds as many spaces as it may";
    return Status::full;
  }
  if (server_ != nullptr && (space->views & kViewBrowser) != 0) {
    space->port = server_->add_space(space->description, wake_of(owner));
    if (space->port == nullptr) {
      why = "the browser view's server does not take it";
      return Status::refused;
    }
  }
  const bool game = (space->views & kViewGame) != 0;
  spaces_.push_back(std::move(space));
  if (game) {
    ++spaces_revision_;
  }
  return Status::ok;
}

void Registry::remove_owner(std::uint64_t owner) noexcept {
  bool game = false;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    const auto it = std::find_if(spaces_.begin(), spaces_.end(), [&](const auto& s) { return s->owner == owner; });
    if (it == spaces_.end()) {
      return;
    }
    if (server_ != nullptr && (*it)->port != nullptr) {
      server_->remove_space((*it)->id);
    }
    game = ((*it)->views & kViewGame) != 0;
    if (game) {
      ++spaces_revision_;
    }
    spaces_.erase(it);
    pending_.erase(std::remove_if(pending_.begin(), pending_.end(), [&](const Pending& p) { return p.owner == owner; }),
                   pending_.end());
    for (const TileWait& w : tile_waits_) {
      if (w.owner == owner && w.game && !w.expired) {
        game_tiles_.push_back(GameTile{w.reply, serve::TileStatus::none, {}, true});  // its space is gone (D302)
        game = true;
      }
    }
    std::erase_if(tile_waits_, [&](const TileWait& w) { return w.owner == owner; });
  }
  if (game) {
    wake_game();
  }
}

bool Registry::wants_browser() const noexcept {
  std::lock_guard<std::mutex> lock(mutex_);
  return std::any_of(spaces_.begin(), spaces_.end(), [](const auto& s) { return (s->views & kViewBrowser) != 0; });
}

std::size_t Registry::count() const noexcept {
  std::lock_guard<std::mutex> lock(mutex_);
  return spaces_.size();
}

void Registry::attach(serve::Server& server) {
  std::lock_guard<std::mutex> lock(mutex_);
  server_ = &server;
  for (const auto& space : spaces_) {
    if ((space->views & kViewBrowser) != 0 && space->port == nullptr) {
      space->port = server.add_space(space->description, wake_of(space->owner));
    }
  }
}

namespace {

constexpr std::size_t kRefusalsSaid = 64;

// What a frame failed at, in words for a mod's author: the field and what was wrong with it, never its value.
std::string frame_why(const protocol::Refusal& refusal) {
  return refusal.where.field.empty() ? refusal.where.why.empty() ? std::string("not a frame of the protocol's")
                                                                 : "the frame: " + refusal.where.why
                                     : "its " + refusal.where.field + ": " + refusal.where.why;
}

}  // namespace

void Registry::say_refused(std::uint64_t owner, const char* what, const std::string& why, const char* after) {
  std::string line;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    const Space* space = find(owner);
    line = (space != nullptr ? "space " + space->id : std::string("a mod with no space")) + ": " + what + " refused: " + why +
           after;
    if (said_.size() >= kRefusalsSaid || !said_.insert(line).second) {
      return;
    }
  }
  if (log_) {
    log_(line);
  }
}

Status Registry::publish(std::uint64_t owner, std::string_view frame, std::string& why) {
  const Status status = take_frame(owner, frame, why);
  if (status == Status::refused) {
    say_refused(owner, "a frame it published was", why, "");
  }
  return status;
}

Status Registry::answer(std::uint64_t owner, std::uint64_t reply, std::string_view frame, std::string& why,
                        const GivenFile* file) {
  const Status status = take_answer(owner, reply, frame, why, file);
  if (status == Status::refused) {
    say_refused(owner, "its answer to a command was", why, "; a command unanswered for its time is told internal");
  }
  return status;
}

Status Registry::take_frame(std::uint64_t owner, std::string_view frame, std::string& why) {
  {
    std::lock_guard<std::mutex> lock(mutex_);
    if (find(owner) == nullptr) {
      why = "the mod has no space";
      return Status::not_yet;  // before register_pages, whatever the frame (graceui.h, D286)
    }
  }
  protocol::Message message;
  protocol::Refusal refusal;
  if (!protocol::parse_frame(frame, protocol::Direction::to_page, message, refusal)) {
    why = frame_why(refusal);
    return Status::refused;
  }
  const std::string* space_id = nullptr;
  const std::string* topic = nullptr;
  protocol::TopicShape shape{};
  if (auto* state = std::get_if<protocol::State>(&message)) {
    space_id = &state->space;
    topic = &state->topic;
    shape = protocol::TopicShape::state;
  } else if (auto* rows = std::get_if<protocol::Rows>(&message)) {
    space_id = &rows->space;
    topic = &rows->topic;
    shape = protocol::TopicShape::stream;
  } else {
    why = "not a state or rows frame";
    return Status::refused;
  }
  std::shared_ptr<serve::SpacePort> port;
  bool for_game = false;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    const Space* space = find(owner);
    if (space == nullptr) {
      why = "the mod has no space";
      return Status::refused;
    }
    if (*space_id != space->id) {
      why = "the frame names another space";
      return Status::refused;
    }
    const auto& topics = space->description.topics;
    const auto declared = std::find_if(topics.begin(), topics.end(), [&](const protocol::TopicInfo& t) {
      return t.id == *topic;
    });
    const bool member = declared == topics.end() && shape == protocol::TopicShape::state &&
                        serve::family_member(space->description, *topic);  // a family's member (D215)
    if (!member && (declared == topics.end() || declared->shape != shape)) {
      why = declared == topics.end() ? "not a topic the space declares" : "not the topic's shape";
      return Status::refused;
    }
    if (declared != topics.end() && declared->family.value_or(false)) {
      why = "a family: its members are published, each as <family>/<key>";
      return Status::refused;
    }
    if (shape == protocol::TopicShape::state && *topic == "settings") {
      // The settings topic is held to what the space registered (invariants 5 and 12, as framework guards): its
      // description, if it sends one, is the registered one, and a secret's value never leaves: only whether it is set.
      protocol::Json& body = std::get<protocol::State>(message).body;
      if (!body.is_object()) {
        why = "the settings topic's body is not an object";
        return Status::refused;
      }
      if (body.contains("schema") || body.contains("description")) {
        // Compared as decoded, so that two encodings of one description (an optional field left out) are one.
        protocol::Json sent = protocol::Json::object();
        sent["schema"] = body.contains("schema") ? body["schema"] : space->described["schema"];
        sent["settings"] = body.contains("description") ? body["description"] : space->described["settings"];
        protocol::SettingsDescription decoded;
        protocol::DecodeError error;
        if (!protocol::decode(sent, decoded, "", error) || !(decoded == *space->settings)) {
          why = "its settings description is not the one it registered";
          return Status::refused;
        }
      }
      bool masked = false;
      if (body.contains("values") && body["values"].is_object()) {
        protocol::Json& values = body["values"];
        for (const protocol::Setting& setting : space->settings->settings) {
          const auto found = values.find(setting.key);
          if (setting.type != protocol::SettingType::secret || found == values.end()) {
            continue;
          }
          const bool empty = found->is_null() || (found->is_string() && found->get_ref<const std::string&>().empty());
          const protocol::Json shown = empty ? protocol::Json("") : protocol::Json("set");
          if (*found != shown) {
            *found = shown;
            masked = true;
          }
        }
      }
      if (masked) {
        Space* writable = find(owner);
        if (!writable->secret_masked) {
          writable->secret_masked = true;
          if (log_) {
            log_("space " + space->id + " published a secret's value: only whether it is set was sent");
          }
        }
      }
    }
    port = space->port;
    // The newest state of every topic a view watches, the menu's copy: kept while the browser alone watches it too,
    // so that the menu, watching it later, has it at once (the mod publishes only on a change, D184).
    if (shape == protocol::TopicShape::state &&
        (space->game_watched.count(*topic) != 0 || space->browser_watched.count(*topic) != 0)) {
      const auto& state = std::get<protocol::State>(message);
      Space* writable = find(owner);
      writable->game_states[*topic] = {state.rev, state.body};
      for_game = space->game_watched.count(*topic) != 0;
    }
    // A stream's newest rows, the menu's copy (D257): kept as a state of its own, {"rows": [...]}, oldest first, each
    // with its seq, at most kGameStreamRows; an empty batch past a gap clears it (protocol 1.1), as it clears a
    // browser's. Kept while any view watches, as a state is, so that the menu has the rows already sent.
    if (shape == protocol::TopicShape::stream &&
        (space->game_watched.count(*topic) != 0 || space->browser_watched.count(*topic) != 0)) {
      const auto& batch = std::get<protocol::Rows>(message);
      Space* writable = find(owner);
      auto& kept = writable->game_states[*topic];
      if (!kept.second.is_object() || !kept.second.contains("rows") || !kept.second["rows"].is_array()) {
        kept.second = protocol::Json::object({{"rows", protocol::Json::array()}});
      }
      protocol::Json& rows = kept.second["rows"];
      const std::uint64_t next = rows.empty() || !rows.back().contains("seq") || !rows.back()["seq"].is_number_unsigned()
                                     ? 0
                                     : rows.back()["seq"].get<std::uint64_t>() + 1;
      if (batch.rows.empty() && next != 0 && batch.from_seq > next) {
        rows = protocol::Json::array();  // cleared
      }
      for (std::size_t i = 0; i < batch.rows.size(); ++i) {
        protocol::Json row = batch.rows[i];
        const std::uint64_t seq = batch.from_seq + i;
        if (row.is_object() && (rows.empty() || next == 0 || seq >= next)) {
          // (A row the menu holds already, sent again for a new watcher from the mod's oldest, is not added twice.)
          row["seq"] = seq;
          rows.push_back(std::move(row));
        }
      }
      if (rows.size() > kGameStreamRows) {
        rows.erase(rows.begin(), rows.begin() + static_cast<std::ptrdiff_t>(rows.size() - kGameStreamRows));
      }
      kept.first += 1;  // its revision: every batch is a change
      for_game = space->game_watched.count(*topic) != 0;
      if (for_game && space->browser_watched.count(*topic) == 0) {
        port.reset();  // a browser that has just asked is given it with the older rows, at the mod's next poll (D392)
      }
    }
  }
  if (for_game) {
    wake_game();
  }
  if (port != nullptr && !port->publish(std::move(message))) {
    why = "past the frame's limit";
    return Status::refused;
  }
  return Status::ok;
}

// What the menu holds of a topic, to the browser that begins to watch it too (D392): the mod builds the topic already
// and publishes only on a change, so nothing else would come. A stream's rows in batches, each from its first's seq.
void Registry::give_held(const Space& space, const std::string& topic) {
  const auto held = space.game_states.find(topic);
  if (held == space.game_states.end()) {
    return;  // the mod has not published it yet: it goes to both when it does
  }
  const auto& topics = space.description.topics;
  const bool stream = std::any_of(topics.begin(), topics.end(), [&](const protocol::TopicInfo& t) {
    return t.id == topic && t.shape == protocol::TopicShape::stream;
  });
  if (!stream) {
    space.port->publish(protocol::State{space.id, topic, held->second.first, held->second.second});
    return;
  }
  protocol::Rows batch{space.id, topic, 0, {}, 0};
  for (const protocol::Json& row : held->second.second["rows"]) {
    const std::uint64_t seq = row["seq"].get<std::uint64_t>();
    if (!batch.rows.empty() &&
        (batch.rows.size() == protocol::kRowsPerBatch || seq != batch.from_seq + batch.rows.size())) {
      space.port->publish(std::exchange(batch, protocol::Rows{space.id, topic, 0, {}, 0}));
    }
    if (batch.rows.empty()) {
      batch.from_seq = seq;
    }
    batch.rows.push_back(row);
    batch.rows.back().erase("seq");
  }
  if (!batch.rows.empty()) {
    space.port->publish(std::move(batch));
  }
}

Status Registry::poll(std::uint64_t owner, char* buffer, std::uint64_t capacity, EventKind& kind,
                      std::uint64_t& reply, std::uint64_t& length) {
  FileOut none;
  return poll(owner, buffer, capacity, kind, reply, length, none);
}

Status Registry::poll(std::uint64_t owner, char* buffer, std::uint64_t capacity, EventKind& kind,
                      std::uint64_t& reply, std::uint64_t& length, FileOut& file) {
  kind = EventKind::none;
  reply = 0;
  length = 0;
  file.length = 0;
  std::lock_guard<std::mutex> lock(mutex_);
  Space* space = find(owner);
  if (space == nullptr) {
    return Status::ok;
  }
  if (space->held_kind == EventKind::none && !space->internal.empty()) {
    // The menu's events first (D171): already a frame, with its reply handle.
    Space::Internal next = std::move(space->internal.front());
    space->internal.pop_front();
    space->held_kind = next.kind;
    space->held_frame = std::move(next.frame);
    space->held_reply = next.reply;
  }
  while (space->held_kind == EventKind::none) {
    serve::SpaceEvent event;
    if (space->port == nullptr || !space->port->poll(event)) {
      return Status::ok;
    }
    protocol::Message message;
    switch (event.kind) {
      case serve::SpaceEvent::Kind::watched:
        space->browser_watched.insert(event.topic);
        if (space->game_watched.count(event.topic) != 0) {
          give_held(*space, event.topic);
          continue;  // the menu watches it already: the mod is building it
        }
        message = protocol::Sub{space->id, 0, event.topic, std::nullopt};
        space->held_kind = EventKind::watched;
        break;
      case serve::SpaceEvent::Kind::unwatched:
        space->browser_watched.erase(event.topic);
        if (space->game_watched.count(event.topic) != 0) {
          continue;  // the menu still watches it
        }
        space->game_states.erase(event.topic);  // watched by no view: the mod stops building it
        message = protocol::Unsub{space->id, 0, event.topic};
        space->held_kind = EventKind::unwatched;
        break;
      case serve::SpaceEvent::Kind::command: {
        if (pending_.size() >= kMaxPending) {
          protocol::Result busy;
          busy.space = space->id;
          busy.id = event.reply.id;
          busy.error = protocol::ErrorCode::busy;
          space->port->answer(event.reply, std::move(busy));
          continue;
        }
        if (event.file != nullptr && !file.takes) {
          // A mod whose event has no room for a file never gets its command: GraceUI answers it (D226).
          protocol::Result refused;
          refused.space = space->id;
          refused.id = event.reply.id;
          refused.error = protocol::ErrorCode::not_now;
          refused.detail = "This mod takes no file through GraceUI yet: it needs ABI 1.6.";
          space->port->answer(event.reply, std::move(refused));
          continue;
        }
        space->held_file = std::move(event.file);
        message = protocol::Cmd{space->id, event.reply.id, event.command, std::move(event.args), event.view};  // D224
        space->held_kind = EventKind::command;
        space->held_reply = next_reply_++;
        Pending pending;
        pending.reply = space->held_reply;
        pending.owner = owner;
        pending.ref = event.reply;
        pending.slow = slow_command(space->description, event.command);
        // A file is held for the mod no longer than any answer is waited for (D229); a slow command's time begins once the
        // mod has it (D500).
        pending.deadline = std::chrono::steady_clock::now() +
                           (pending.slow && space->held_file == nullptr ? kSlowAnswerDeadline : kAnswerDeadline);
        pending.id = event.reply.id;
        pending_.push_back(pending);
        break;
      }
      case serve::SpaceEvent::Kind::tile: {
        // A tile asked for (D298): its key as a frame of its own, {"v":1,"t":"tile", ...}, and a reply the mod
        // answers with answer_tile.
        protocol::Json frame = protocol::Json::object();
        frame["v"] = 1;
        frame["t"] = "tile";
        frame["space"] = space->id;
        frame["map"] = event.tile.map;
        frame["kind"] = event.tile.kind == serve::TileKind::image ? "image" : "height";
        frame["rev"] = event.tile.rev;
        frame["level"] = event.tile.level;
        frame["x"] = event.tile.x;
        frame["y"] = event.tile.y;
        space->held_kind = EventKind::tile;
        space->held_reply = next_reply_++;
        space->held_frame = frame.dump();
        tile_waits_.push_back(TileWait{space->held_reply, owner, event.reply, std::chrono::steady_clock::now()});
        continue;
      }
      case serve::SpaceEvent::Kind::none:
        return Status::ok;
    }
    space->held_frame.clear();
    protocol::encode_text(message, space->held_frame);
  }
  length = space->held_frame.size();
  kind = space->held_kind;
  reply = space->held_reply;
  const std::uint64_t file_size = space->held_file != nullptr ? space->held_file->bytes().size() : 0;
  file.length = file_size;
  if (buffer == nullptr || capacity < length || (file_size != 0 && (file.buffer == nullptr || file.capacity < file_size))) {
    return Status::full;
  }
  std::memcpy(buffer, space->held_frame.data(), space->held_frame.size());
  if (file_size != 0) {
    std::memcpy(file.buffer, space->held_file->bytes().data(), file_size);
  }
  if (space->held_file != nullptr) {
    for (Pending& pending : pending_) {
      if (pending.reply == space->held_reply && pending.owner == owner && pending.slow) {
        pending.deadline = std::chrono::steady_clock::now() + kSlowAnswerDeadline;  // handed over: its answer's time (D500)
      }
    }
  }
  space->held_kind = EventKind::none;
  space->held_reply = 0;
  space->held_frame.clear();
  space->held_file.reset();  // GraceUI's copy is let go: zeroed with its last holder (D226)
  return Status::ok;
}

Registry::TileAnswered Registry::answer_tile(std::uint64_t owner, std::uint64_t reply, serve::TileStatus status,
                                             std::span<const std::uint8_t> bytes) {
  std::shared_ptr<serve::SpacePort> port;
  TileWait wait;
  bool wake = false;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    const auto it = std::find_if(tile_waits_.begin(), tile_waits_.end(),
                                 [&](const TileWait& w) { return w.reply == reply && w.owner == owner; });
    const Space* space = find(owner);
    if (it == tile_waits_.end() || space == nullptr || (!it->game && space->port == nullptr)) {
      return TileAnswered::refused;
    }
    wait = *it;
    if (wait.game) {
      // The in-game composer's (D302): held to its kind's length here, as the server holds a view's.
      if (wait.expired) {
        tile_waits_.erase(it);
        return TileAnswered::too_late;
      }
      const bool with_bytes = status == serve::TileStatus::bytes;
      if (with_bytes ? bytes.size() != serve::tile_bytes(wait.kind) : !bytes.empty()) {
        return TileAnswered::refused;  // and it still waits for a right answer
      }
      game_tiles_.push_back(GameTile{wait.reply, status, std::vector<std::uint8_t>(bytes.begin(), bytes.end()), false});
      tile_waits_.erase(it);
      wake = true;
    } else {
      port = space->port;
      tile_waits_.erase(it);
    }
  }
  if (wake) {
    wake_game();
    return TileAnswered::ok;
  }
  switch (port->answer_tile(wait.ref, status, bytes)) {
    case serve::TileAnswer::ok:
      return TileAnswered::ok;
    case serve::TileAnswer::too_late:
      return TileAnswered::too_late;
    case serve::TileAnswer::refused:
      break;
  }
  // A wrong length: the request still waits in the server, so the mod may answer it again within its time.
  std::lock_guard<std::mutex> lock(mutex_);
  if (find(owner) != nullptr) {
    tile_waits_.push_back(wait);  // as it was polled, so that it is still let go in its time
  }
  return TileAnswered::refused;
}

Status Registry::take_answer(std::uint64_t owner, std::uint64_t reply, std::string_view frame, std::string& why,
                             const GivenFile* file) {
  protocol::Message message;
  protocol::Refusal refusal;
  if (!protocol::parse_frame(frame, protocol::Direction::to_page, message, refusal)) {
    why = frame_why(refusal);
    return Status::refused;
  }
  auto* result = std::get_if<protocol::Result>(&message);
  if (result == nullptr || result->ok.has_value() == result->error.has_value()) {
    why = "not a result frame with ok or an error";
    return Status::refused;
  }
  std::shared_ptr<serve::SpacePort> port;
  serve::CommandRef ref;
  Pending kept;
  bool game = false;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    const auto it = std::find_if(pending_.begin(), pending_.end(), [&](const Pending& p) {
      return p.reply == reply && p.owner == owner;
    });
    const Space* space = find(owner);
    if (it == pending_.end() || space == nullptr) {
      why = "no command of the mod's waits for this reply";
      return Status::refused;
    }
    if (file != nullptr) {
      // A download command's from the browser alone (D464); checked before the command is taken as answered, so that a
      // refused file leaves it waiting for the mod's words.
      if (it->game || !it->ref.download || !result->ok.value_or(false) || !serve::file_name_ok(file->name) ||
          file->bytes.empty() || file->bytes.size() > protocol::kFileMax) {
        why = "a file goes with an ok result of a download command's, sent from the browser, under a name and of a "
              "length a file may have";
        return Status::refused;
      }
    }
    ref = it->ref;
    game = it->game;
    result->space = space->id;
    result->id = it->id;
    kept = *it;
    pending_.erase(it);
    port = space->port;
    if (game) {
      game_results_.push_back(GameResult{reply, std::move(*result)});  // the menu's (D171)
    }
  }
  bool taken = true;
  if (game) {
    wake_game();
  } else if (port != nullptr) {
    taken = file != nullptr ? port->answer_file(ref, std::move(*result), file->name, file->bytes)
                            : port->answer(ref, std::move(*result));
  }
  if (!taken) {
    // No room for the file's copy, words past a frame's size once the file is named in it, or too much waiting there:
    // the command goes on waiting for the mod's words, as the interface says of a refused one, within its time (D475).
    std::lock_guard<std::mutex> lock(mutex_);
    if (find(owner) != nullptr) {
      pending_.push_back(std::move(kept));
    }
    why = "the browser view could not take it, too long or too many at once: the command still waits for an answer";
    return Status::refused;
  }
  return Status::ok;
}

std::size_t Registry::expire(std::chrono::steady_clock::time_point now) {
  std::vector<std::pair<std::shared_ptr<serve::SpacePort>, Pending>> late;
  std::vector<std::string> names;
  bool tiles_late = false;
  // (A slow command's deadline is its own, set when it was polled or sent: kSlowAnswerDeadline, D216.)
  {
    std::lock_guard<std::mutex> lock(mutex_);
    // A tile's request the server has long timed out (D298): its reply is let go. The in-game composer's past its time
    // (D302): none for now, and a late answer told it is too late until it too is let go.
    for (TileWait& w : tile_waits_) {
      if (w.game && !w.expired && now - w.polled > kGameTileDeadline) {
        w.expired = true;
        game_tiles_.push_back(GameTile{w.reply, serve::TileStatus::none, {}, true});
        tiles_late = true;
      }
    }
    std::erase_if(tile_waits_, [&](const TileWait& w) { return now - w.polled > std::chrono::seconds(30); });
    for (auto it = pending_.begin(); it != pending_.end();) {
      if (it->deadline > now) {
        ++it;
        continue;
      }
      Space* space = find(it->owner);
      if (space != nullptr && space->held_kind != EventKind::none && space->held_reply == it->reply) {
        // Held on FULL past its deadline (D229): the view has its answer, so the event, and any file with it, is let
        // go rather than delivered later, a second time if the player tries again.
        space->held_kind = EventKind::none;
        space->held_reply = 0;
        space->held_frame.clear();
        space->held_file.reset();
      }
      late.emplace_back(space != nullptr ? space->port : nullptr, *it);
      names.push_back(space != nullptr ? space->id : std::string());
      it = pending_.erase(it);
    }
  }
  bool game = tiles_late;
  for (std::size_t i = 0; i < late.size(); ++i) {
    protocol::Result result;
    result.space = names[i];
    result.id = late[i].second.id;
    result.error = protocol::ErrorCode::internal;
    if (late[i].second.game) {
      std::lock_guard<std::mutex> lock(mutex_);
      game_results_.push_back(GameResult{late[i].second.reply, std::move(result)});
      game = true;
    } else if (late[i].first != nullptr) {
      late[i].first->answer(late[i].second.ref, std::move(result));
    }
    if (log_) {
      log_("space " + names[i] + " left a command unanswered for " + (late[i].second.slow ? "90" : "10") +
           " s: answered internal");
    }
  }
  if (game) {
    wake_game();
  }
  return late.size();
}

std::size_t Registry::pending() const noexcept {
  std::lock_guard<std::mutex> lock(mutex_);
  return pending_.size();
}

// ---- The in-game view's side (D171).

void Registry::set_game_wake(std::function<void()> wake) {
  std::lock_guard<std::mutex> lock(mutex_);
  game_wake_ = std::move(wake);
}

void Registry::wake_game() const {
  std::function<void()> wake;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    wake = game_wake_;
  }
  if (wake) {
    wake();
  }
}

std::vector<Registry::GameSpace> Registry::game_spaces() const {
  std::lock_guard<std::mutex> lock(mutex_);
  std::vector<GameSpace> out;
  for (const auto& space : spaces_) {
    if ((space->views & kViewGame) != 0) {
      out.push_back(GameSpace{space->id, space->description.info.name, space->description.info.increment, space->pages,
                              space->settings});
    }
  }
  return out;
}

bool Registry::game_page(std::uint64_t owner, std::string_view page, std::string& space_id) const {
  std::lock_guard<std::mutex> lock(mutex_);
  const Space* space = find(owner);
  if (space == nullptr || (space->views & kViewGame) == 0 || space->pages == nullptr) {
    return false;
  }
  for (const protocol::Page& candidate : space->pages->pages) {
    if (candidate.id == page) {
      if (candidate.browser_only.value_or(false)) {
        return false;
      }
      space_id = space->id;
      return true;
    }
  }
  return false;
}

std::uint64_t Registry::spaces_revision() const noexcept {
  std::lock_guard<std::mutex> lock(mutex_);
  return spaces_revision_;
}

void Registry::game_watch(std::string_view space_id, std::string_view topic, bool on) {
  std::lock_guard<std::mutex> lock(mutex_);
  for (const auto& space : spaces_) {
    if (space->id != space_id) {
      continue;
    }
    const std::string name(topic);
    const bool browser = space->browser_watched.count(name) != 0;
    if (on && space->game_watched.insert(name).second && !browser) {
      std::string frame;
      protocol::encode_text(protocol::Message(protocol::Sub{space->id, 0, name, std::nullopt}), frame);
      space->internal.push_back(Space::Internal{EventKind::watched, std::move(frame), 0});
      wake_owner(space->owner);
    } else if (!on && space->game_watched.erase(name) != 0) {
      if (!browser) {
        space->game_states.erase(name);
        std::string frame;
        protocol::encode_text(protocol::Message(protocol::Unsub{space->id, 0, name}), frame);
        space->internal.push_back(Space::Internal{EventKind::unwatched, std::move(frame), 0});
        wake_owner(space->owner);
      }
    }
    return;
  }
}

bool Registry::game_state(std::string_view space_id, std::string_view topic, std::uint64_t seen, protocol::Json& body,
                          std::uint64_t& rev) const {
  std::lock_guard<std::mutex> lock(mutex_);
  for (const auto& space : spaces_) {
    if (space->id != space_id) {
      continue;
    }
    const auto it = space->game_states.find(topic);
    if (it == space->game_states.end() || it->second.first == seen) {
      return false;
    }
    rev = it->second.first;
    body = it->second.second;
    return true;
  }
  return false;
}

bool Registry::game_command(std::string_view space_id, protocol::Cmd command, std::uint64_t& ticket) {
  bool answered = false;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    for (const auto& space : spaces_) {
      if (space->id != space_id) {
        continue;
      }
      const auto& declared = space->description.commands;
      const bool known = std::find(declared.begin(), declared.end(), command.name) != declared.end();
      // A file command comes only with its file, by the upload route (D229): from the menu, as from a view's cmd, it is
      // refused before the mod sees it.
      const bool file = known && serve::file_command(space->description, command.name);
      if (!known || file || !serve::confirmed(space->description, command.name, command.args)) {
        protocol::Result refused;  // as the server answers a view's (invariant 3, §7.3): the mod never sees it
        refused.space = space->id;
        refused.id = command.id;
        refused.error = !known ? protocol::ErrorCode::unknown_command
                        : file ? protocol::ErrorCode::invalid_value
                               : protocol::ErrorCode::confirm_required;
        if (file) {
          refused.detail = "This takes a file: add it in the browser view on this PC.";
        }
        ticket = next_reply_++;
        game_results_.push_back(GameResult{ticket, std::move(refused)});
        answered = true;
        break;
      }
      if (pending_.size() >= kMaxPending) {
        return false;
      }
      command.space = space->id;
      command.view = protocol::CommandView::game;  // the in-game menu's (§7.3, D224)
      Pending pending;
      pending.reply = next_reply_++;
      pending.owner = space->owner;
      pending.slow = slow_command(space->description, command.name);
      pending.deadline = std::chrono::steady_clock::now() + (pending.slow ? kSlowAnswerDeadline : kAnswerDeadline);
      pending.game = true;
      pending.id = command.id;
      pending_.push_back(pending);
      std::string frame;
      protocol::encode_text(protocol::Message(std::move(command)), frame);
      space->internal.push_back(Space::Internal{EventKind::command, std::move(frame), pending.reply});
      wake_owner(space->owner);
      ticket = pending.reply;
      return true;
    }
  }
  if (answered) {
    wake_game();
  }
  return answered;
}

Registry::TileAsked Registry::game_tile(std::string_view space_id, const serve::TileKey& key, std::uint64_t& ticket) {
  {
    std::lock_guard<std::mutex> lock(mutex_);
    for (const auto& space : spaces_) {
      if (space->id != space_id || (space->views & kViewGame) == 0) {
        continue;
      }
      const serve::MapBounds* map = space->description.map(key.map);
      if (map == nullptr || !serve::tile_in_bounds(*map, key.kind, key.level, key.x, key.y)) {
        return TileAsked::none;  // as the server holds a view's (D299): the space never hears of it
      }
      const auto waiting = std::count_if(tile_waits_.begin(), tile_waits_.end(), [&](const TileWait& w) {
        return w.owner == space->owner && w.game && !w.expired;
      });
      if (static_cast<std::size_t>(waiting) >= serve::kMaxTileRequests) {
        return TileAsked::busy;
      }
      protocol::Json frame = protocol::Json::object();
      frame["v"] = 1;
      frame["t"] = "tile";
      frame["space"] = space->id;
      frame["map"] = key.map;
      frame["kind"] = key.kind == serve::TileKind::image ? "image" : "height";
      frame["rev"] = key.rev;
      frame["level"] = key.level;
      frame["x"] = key.x;
      frame["y"] = key.y;
      TileWait wait;
      wait.reply = next_reply_++;
      wait.owner = space->owner;
      wait.polled = std::chrono::steady_clock::now();
      wait.game = true;
      wait.kind = key.kind;
      tile_waits_.push_back(wait);
      space->internal.push_back(Space::Internal{EventKind::tile, frame.dump(), wait.reply});
      ticket = wait.reply;
      wake_owner(space->owner);
      return TileAsked::asked;
    }
  }
  return TileAsked::none;
}

std::vector<Registry::GameTile> Registry::take_game_tiles() {
  std::lock_guard<std::mutex> lock(mutex_);
  std::vector<GameTile> out;
  out.swap(game_tiles_);
  return out;
}

std::size_t Registry::game_tiles_waiting() const noexcept {
  std::lock_guard<std::mutex> lock(mutex_);
  return static_cast<std::size_t>(
      std::count_if(tile_waits_.begin(), tile_waits_.end(), [](const TileWait& w) { return w.game && !w.expired; }));
}

std::vector<Registry::GameResult> Registry::take_game_results() {
  std::lock_guard<std::mutex> lock(mutex_);
  std::vector<GameResult> out;
  out.swap(game_results_);
  return out;
}

}  // namespace grace::spaces
