// SPDX-License-Identifier: MIT
// own_space.cpp: GraceUI's own space, shared by both views (own_space.h, D169).
#include "grace/spaces/own_space.h"

#include <algorithm>
#include <utility>

#include "grace/pages/builtin.h"

namespace grace::spaces {
namespace {

constexpr std::uint32_t kDefaultRing = 500;  // a stream's rows kept where its page data names no ring, as the browser's

template <class T>
bool decode_json(std::string_view text, T& out) {
  protocol::Json json = protocol::Json::parse(text.begin(), text.end(), nullptr, false);
  protocol::DecodeError error;
  return !json.is_discarded() && decode(json, out, "", error);
}

}  // namespace

bool OwnSpace::load(std::string& why) {
  const pages::BuiltinSpace& own = pages::builtin_spaces()[0];
  if (!decode_json(own.pages, pages_) || !decode_json(own.settings, settings_)) {
    why = "GraceUI's own space does not decode";
    return false;
  }
  if (!store_.load(settings_, why)) {
    return false;
  }
  for (const protocol::TopicInfo& topic : pages_.topics) {
    if (topic.id != "settings") {
      Topic record;
      record.stream = topic.shape == protocol::TopicShape::stream;
      record.ring = topic.ring.value_or(kDefaultRing);
      topics_.emplace(topic.id, std::move(record));
    }
  }
  loaded_ = true;
  return true;
}

namespace {

// What a process that is not the game has no use for (D408): the page of the hotkeys, with the menu's key, and the
// section of other devices, with its switch; their topics, and their commands with the desktop's, which are refused.
constexpr std::string_view kGamePage = "graceui.hotkeys";
constexpr std::string_view kGameSection = "other-devices";
constexpr std::string_view kGameTopics[] = {"graceui.hotkeys", "graceui.devices"};
constexpr std::string_view kGameCommands[] = {"dashboard.pair", "dashboard.forget_device", "hotkeys.key",
                                              "hotkeys.chord",  "hotkeys.reset",           "hotkeys.reset_all",
                                              "desktop.reset_places"};
constexpr std::string_view kGameSettings[] = {"hotkeys.menu", "dashboard.lan"};

}  // namespace

void OwnSpace::without_game() {
  with_game_ = false;
  std::erase_if(pages_.pages, [](const protocol::Page& page) { return page.id == kGamePage; });
  for (protocol::Category& category : pages_.categories) {
    std::erase(category.pages, kGamePage);
  }
  const auto games = [](const std::string& command) {
    return std::find(std::begin(kGameCommands), std::end(kGameCommands), command) != std::end(kGameCommands);
  };
  for (protocol::Page& page : pages_.pages) {
    std::erase(page.related, kGamePage);
    if (!page.sections) {
      continue;
    }
    std::erase_if(*page.sections, [](const protocol::PageSection& section) { return section.id == kGameSection; });
    for (protocol::PageSection& section : *page.sections) {
      if (section.actions) {
        std::erase_if(*section.actions, [&](const protocol::PageAction& action) { return games(action.command); });
        if (section.actions->empty()) {
          section.actions.reset();
        }
      }
    }
  }
  std::erase_if(pages_.topics, [](const protocol::TopicInfo& topic) {
    return std::find(std::begin(kGameTopics), std::end(kGameTopics), topic.id) != std::end(kGameTopics);
  });
  std::erase_if(pages_.commands, games);
  if (pages_.sensitive_commands) {
    std::erase_if(*pages_.sensitive_commands, games);
  }
  std::erase_if(settings_.settings, [](const protocol::Setting& setting) {
    return std::find(std::begin(kGameSettings), std::end(kGameSettings), setting.key) != std::end(kGameSettings);
  });
}

std::vector<std::pair<std::string, std::optional<protocol::Json>>> saved_changes(const protocol::Json& base,
                                                                                 const protocol::Json& ours,
                                                                                 const protocol::Json& theirs) {
  std::vector<std::pair<std::string, std::optional<protocol::Json>>> out;
  if (!base.is_object() || !ours.is_object() || !theirs.is_object()) {
    return out;
  }
  const auto same = [](const protocol::Json& a, const protocol::Json& b, const std::string& key) {
    const auto x = a.find(key);
    const auto y = b.find(key);
    return (x == a.end()) == (y == b.end()) && (x == a.end() || *x == *y);
  };
  for (const auto& [key, value] : theirs.items()) {
    if (!same(base, theirs, key) && same(base, ours, key)) {
      out.emplace_back(key, value);
    }
  }
  for (const auto& [key, value] : base.items()) {
    if (!theirs.contains(key) && same(base, ours, key)) {
      out.emplace_back(key, std::nullopt);
    }
  }
  return out;
}

std::vector<std::pair<std::string, bool>> id_changes(const std::vector<std::string>& base,
                                                     const std::vector<std::string>& ours,
                                                     const std::vector<std::string>& theirs) {
  const auto in = [](const std::vector<std::string>& list, const std::string& id) {
    return std::find(list.begin(), list.end(), id) != list.end();
  };
  std::vector<std::pair<std::string, bool>> out;
  for (const std::string& id : theirs) {
    if (!in(base, id) && !in(ours, id)) {
      out.emplace_back(id, true);
    }
  }
  for (const std::string& id : base) {
    if (!in(theirs, id) && in(ours, id)) {
      out.emplace_back(id, false);
    }
  }
  return out;
}

std::size_t OwnSpace::take_saved(const protocol::Json& base, const protocol::Json& theirs) {
  std::size_t taken = 0;
  for (auto& [key, value] : saved_changes(base, saved_settings(), theirs)) {
    protocol::Cmd command;
    command.space = pages_.space;
    command.name = value ? "settings.set" : "settings.reset";
    command.args = value ? protocol::Json::object({{"key", key}, {"value", std::move(*value)}})
                         : protocol::Json::object({{"scope", "key"}, {"target", key}, {"confirm", true}});
    taken += apply_any(command).ok ? 1 : 0;
  }
  return taken;
}

bool OwnSpace::declared_command(std::string_view name) const {
  for (const std::string& command : pages_.commands) {
    if (command == name) {
      return true;
    }
  }
  return false;
}

pages::Outcome OwnSpace::apply(const protocol::Cmd& command) {
  if (command.name != "settings.set" && command.name != "settings.reset") {
    if (hooks_.command && declared_command(command.name) && command.name != "dashboard.disconnect" &&
        command.name != "menu.close") {
      return hooks_.command(command);
    }
    pages::Outcome refused;
    refused.error = protocol::ErrorCode::unknown_command;
    refused.detail = "Not available in this version.";
    return refused;
  }
  if (with_game_) {
    return apply_any(command);
  }
  // A setting only the game has is not among those shown, so it is no view's to change, by itself or with its page or
  // all the others (D408).
  for (const char* named : {"key", "target"}) {
    if (command.args.is_object() && command.args.contains(named) && command.args[named].is_string() &&
        std::find(std::begin(kGameSettings), std::end(kGameSettings), command.args[named].get_ref<const std::string&>()) !=
            std::end(kGameSettings)) {
      pages::Outcome refused;
      refused.error = protocol::ErrorCode::unknown_key;
      refused.detail = "This setting is changed in the game.";
      return refused;
    }
  }
  std::vector<std::pair<std::string_view, protocol::Json>> held;
  for (const std::string_view key : kGameSettings) {
    held.emplace_back(key, store_.held(key));
  }
  pages::Outcome outcome = apply_any(command);
  for (auto& [key, value] : held) {
    if (store_.held(key) != value) {
      store_.set(key, value);
      std::erase(outcome.changed, key);
    }
  }
  return outcome;
}

pages::Outcome OwnSpace::apply_any(const protocol::Cmd& command) {
  if (command.name == "settings.set" && hooks_.check) {
    if (std::optional<pages::Outcome> refused = hooks_.check(command); refused.has_value()) {
      return *refused;
    }
  }
  pages::Outcome outcome = store_.apply(command);
  if (outcome.ok && !outcome.changed.empty()) {
    ++revision_;
    publish_settings();
  }
  return outcome;
}

bool OwnSpace::set_state(std::string_view topic, protocol::Json body) {
  const auto found = topics_.find(topic);
  if (found == topics_.end() || found->second.stream) {
    return false;
  }
  found->second.body = std::move(body);
  found->second.rev += 1;
  ++states_revision_;
  publish_topic(found->first, found->second);
  return true;
}

bool OwnSpace::append_rows(std::string_view topic, std::vector<protocol::Json> rows) {
  const auto found = topics_.find(topic);
  if (found == topics_.end() || !found->second.stream) {
    return false;
  }
  if (rows.empty()) {
    return true;
  }
  Topic& state = found->second;
  if (!state.body.is_object() || !state.body.contains("rows") || !state.body["rows"].is_array()) {
    state.body = protocol::Json::object({{"rows", protocol::Json::array()}});
  }
  protocol::Json& held = state.body["rows"];
  for (protocol::Json& row : rows) {
    if (!row.is_object()) {
      continue;
    }
    row["seq"] = state.next_seq++;
    held.push_back(std::move(row));
  }
  if (held.size() > state.ring) {
    held.erase(held.begin(), held.begin() + static_cast<std::ptrdiff_t>(held.size() - state.ring));
  }
  state.rev += 1;
  ++states_revision_;
  if (state.watched) {
    publish_rows(found->first, state);
  }
  return true;
}

// The rows held that the port has not taken since the watch began, to the views watching: in batches of at most
// kRowsPerBatch, each from its first row's seq, the rows without their seq, which the batch's from_seq gives (protocol
// 1.1). A batch the port refuses (its inbox full) is sent again at the next append or serve, so no gap is left; rows
// the ring dropped before they were taken leave one, which starts the stream over in the views (§6.3).
void OwnSpace::publish_rows(const std::string& topic, Topic& state) {
  if (port_ == nullptr || !state.body.is_object() || !state.body.contains("rows")) {
    return;
  }
  const protocol::Json& held = state.body["rows"];
  std::size_t from = 0;
  while (from < held.size() && held[from].value("seq", std::uint64_t{0}) < state.sent_seq) {
    ++from;
  }
  while (from < held.size()) {
    const std::size_t to = std::min(held.size(), from + protocol::kRowsPerBatch);
    protocol::Rows frame;
    frame.space = pages_.space;
    frame.topic = topic;
    frame.from_seq = held[from].value("seq", std::uint64_t{0});
    for (std::size_t i = from; i < to; ++i) {
      protocol::Json row = held[i];
      row.erase("seq");
      frame.rows.push_back(std::move(row));
    }
    if (!port_->publish(std::move(frame))) {
      return;
    }
    state.sent_seq = held[to - 1].value("seq", std::uint64_t{0}) + 1;
    from = to;
  }
}

const protocol::Json* OwnSpace::state_of(std::string_view topic) const {
  const auto found = topics_.find(topic);
  return found == topics_.end() || found->second.rev == 0 ? nullptr : &found->second.body;
}

void OwnSpace::publish_topic(const std::string& topic, Topic& state) {
  if (port_ == nullptr || !state.watched || state.rev == 0 || state.published == state.rev) {
    return;
  }
  protocol::State frame;
  frame.space = pages_.space;
  frame.topic = topic;
  frame.rev = state.rev;
  frame.body = state.body;
  if (port_->publish(std::move(frame))) {
    state.published = state.rev;
  }
}

void OwnSpace::attach(serve::Server& server, const std::string& version, Hooks hooks, serve::SpaceWake wake) {
  hooks_ = std::move(hooks);
  // Its increment is GraceUI's own, the version's first two numbers ("0.2.0": "0.2").
  const std::size_t dot = version.find('.');
  const std::size_t second = dot == std::string::npos ? std::string::npos : version.find('.', dot + 1);
  port_ = server.add_space(serve::describe_space(pages_, settings_, version, version.substr(0, second)),
                           std::move(wake));
}

protocol::SettingsBody OwnSpace::settings_body() const {
  protocol::SettingsBody body;
  body.schema = settings_.schema;
  body.description = settings_.settings;
  body.values = store_.values();
  body.changed = store_.changed();
  if (!with_game_) {
    for (const std::string_view key : kGameSettings) {
      body.values.erase(std::string(key));
      std::erase(body.changed, key);
    }
  }
  return body;
}

void OwnSpace::publish_settings() {
  if (port_ == nullptr || !settings_watched_ || published_rev_ == revision_) {
    return;
  }
  protocol::State state;
  state.space = pages_.space;
  state.topic = "settings";
  state.rev = revision_;
  state.body = encode(settings_body());
  if (port_->publish(std::move(state))) {
    published_rev_ = revision_;
  }
}

void OwnSpace::serve() {
  if (port_ == nullptr) {
    return;
  }
  serve::SpaceEvent event;
  for (int i = 0; i < 64 && port_->poll(event); ++i) {
    switch (event.kind) {
      case serve::SpaceEvent::Kind::watched:
        if (event.topic == "settings") {
          settings_watched_ = true;
          published_rev_ = 0;  // a new view: the whole state again
          publish_settings();
        } else if (const auto found = topics_.find(event.topic); found != topics_.end()) {
          found->second.watched = true;
          found->second.published = 0;  // a new view: the newest body again
          if (found->second.stream) {
            found->second.sent_seq = 0;
            publish_rows(found->first, found->second);  // ... or every row a stream holds (D328)
          } else {
            publish_topic(found->first, found->second);
          }
        }
        break;
      case serve::SpaceEvent::Kind::tile:
        port_->answer_tile(event.reply, serve::TileStatus::none, {});  // GraceUI's own space has no map (D298)
        break;
      case serve::SpaceEvent::Kind::unwatched:
        if (event.topic == "settings") {
          settings_watched_ = false;
        } else if (const auto found = topics_.find(event.topic); found != topics_.end()) {
          found->second.watched = false;
        }
        break;
      case serve::SpaceEvent::Kind::command: {
        protocol::Result result;
        result.space = pages_.space;
        result.id = event.reply.id;
        if (event.command == "settings.set" || event.command == "settings.reset") {
          protocol::Cmd command{pages_.space, event.reply.id, event.command, std::move(event.args), event.view};
          const pages::Outcome outcome = apply(command);
          if (outcome.ok) {
            result.ok = true;
          } else {
            result.error = outcome.error;
            result.detail = outcome.detail;  // its reason in words (protocol 1.1)
          }
        } else if (event.command == "dashboard.disconnect") {
          result.ok = true;
          port_->answer(event.reply, std::move(result));
          if (hooks_.disconnect) {
            hooks_.disconnect();  // after the answer: renewing the session closes the view that asked
          }
          continue;
        } else if (event.command != "menu.close" && hooks_.command && declared_command(event.command)) {
          protocol::Cmd command{pages_.space, event.reply.id, event.command, std::move(event.args), event.view};
          const pages::Outcome outcome = hooks_.command(command);
          if (outcome.ok) {
            result.ok = true;
          } else {
            result.error = outcome.error;
            result.detail = outcome.detail;
          }
        } else {
          result.error = event.command == "menu.close" ? protocol::ErrorCode::not_now
                                                       : protocol::ErrorCode::unknown_command;
        }
        port_->answer(event.reply, std::move(result));
        break;
      }
      case serve::SpaceEvent::Kind::none:
        break;
    }
  }
  // A stream's batch the port refused earlier (its inbox full), sent again (D328).
  for (auto& [topic, state] : topics_) {
    if (state.stream && state.watched && state.sent_seq < state.next_seq) {
      publish_rows(topic, state);
    }
  }
}

}  // namespace grace::spaces
