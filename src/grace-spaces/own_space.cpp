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
