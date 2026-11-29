// space.cpp: SpacePort (space.h), on the space's own thread: its events from the I/O thread, and what it publishes and
// answers, encoded here once as WebSocket text frames, so that the I/O thread only routes bytes (D55).
#include <algorithm>
#include <functional>
#include <utility>

#include "grace/protocol/frame.h"
#include "grace/serve/websocket.h"
#include "internal.h"

namespace grace::serve {
namespace detail {

std::size_t PortState::topic_index(std::string_view id) const noexcept {
  for (std::size_t i = 0; i < description.topics.size(); ++i) {
    if (description.topics[i].id == id) {
      return i;
    }
  }
  return npos;
}

bool PortState::is_member(std::string_view id) const noexcept { return family_member(description, id); }

std::size_t PortState::member_slot_locked(std::string_view id) const noexcept {
  for (std::size_t i = 0; i < members.size(); ++i) {
    if (members[i].id == id) {
      return declared + i;
    }
  }
  return npos;
}

std::string_view PortState::topic_id_locked(std::size_t index) const noexcept {
  return index < declared ? std::string_view(description.topics[index].id)
                          : std::string_view(members[index - declared].id);
}

bool PortState::has_command(std::string_view name) const noexcept {
  for (const std::string& command : description.commands) {
    if (command == name) {
      return true;
    }
  }
  return false;
}

std::shared_ptr<const std::string> ws_text_frame(std::string_view json) {
  std::array<std::uint8_t, 10> header{};
  const std::size_t size = encode_frame_header(Opcode::text, json.size(), header);
  auto frame = std::make_shared<std::string>();
  frame->reserve(size + json.size());
  for (std::size_t i = 0; i < size; ++i) {
    frame->push_back(static_cast<char>(header[i]));
  }
  frame->append(json);
  return frame;
}

bool strip_pc_settings(const SpaceDescription& description, std::string_view topic, protocol::Json& body) {
  if (topic != "settings" || description.pc_settings.empty() || !body.is_object()) {
    return false;
  }
  const auto pc = [&](const std::string& key) {
    return std::find(description.pc_settings.begin(), description.pc_settings.end(), key) !=
           description.pc_settings.end();
  };
  bool erased = false;
  if (body.contains("values") && body["values"].is_object()) {
    for (const std::string& key : description.pc_settings) {
      erased = body["values"].erase(key) > 0 || erased;
    }
  }
  for (const char* list : {"description", "inherited"}) {
    if (body.contains(list) && body[list].is_array()) {
      protocol::Json& items = body[list];
      const auto before = items.size();
      items.erase(std::remove_if(items.begin(), items.end(),
                                 [&](const protocol::Json& item) {
                                   return item.is_object() && item.contains("key") && item["key"].is_string() &&
                                          pc(item["key"].get<std::string>());
                                 }),
                  items.end());
      erased = erased || items.size() != before;
    }
  }
  if (body.contains("changed") && body["changed"].is_array()) {
    protocol::Json& changed = body["changed"];
    const auto before = changed.size();
    changed.erase(std::remove_if(changed.begin(), changed.end(),
                                 [&](const protocol::Json& key) { return key.is_string() && pc(key.get<std::string>()); }),
                  changed.end());
    erased = erased || changed.size() != before;
  }
  return erased;
}

bool strip_shared(const SpaceDescription& description, std::string_view topic, protocol::Json& body) {
  if (!body.is_object()) {
    return false;
  }
  // A family's member is matched by its family, the id before its last '/', as family_member() reads it.
  const std::size_t slash = topic.rfind('/');
  const std::string_view family = slash == std::string_view::npos ? std::string_view() : topic.substr(0, slash);
  bool erased = false;
  for (const SpaceDescription::SharedBody& where : description.shared) {
    if (where.topic != topic && (family.empty() || where.topic != family)) {
      continue;
    }
    protocol::Json* holder = &body;
    if (!where.field.empty()) {
      const auto at = body.find(where.field);
      holder = at != body.end() && at->is_object() ? &*at : nullptr;
    }
    if (holder != nullptr && holder->contains("share")) {
      holder->erase("share");
      erased = true;
    }
  }
  return erased;
}

std::shared_ptr<const std::string> encode_to_page(const protocol::Message& message) {
  std::string json;
  if (!protocol::encode_frame(message, protocol::Direction::to_page, json)) {
    return nullptr;
  }
  return ws_text_frame(json);
}

}  // namespace detail

bool family_member(const SpaceDescription& description, std::string_view topic) noexcept {
  const std::size_t slash = topic.rfind('/');
  if (slash == std::string_view::npos || slash == 0 || slash + 1 >= topic.size()) {
    return false;
  }
  const std::string_view family = topic.substr(0, slash);
  for (const protocol::TopicInfo& t : description.topics) {
    if (t.id == family) {
      return t.family.value_or(false) && t.shape == protocol::TopicShape::state;
    }
  }
  return false;
}

bool file_command(const SpaceDescription& description, std::string_view command) noexcept {
  return std::find(description.files.begin(), description.files.end(), command) != description.files.end();
}

SpaceDescription describe_space(const protocol::SpacePages& pages, const protocol::SettingsDescription& settings,
                                std::string version, std::string increment) {
  SpaceDescription description;
  description.info.id = pages.space;
  description.info.name = pages.name;
  description.info.version = std::move(version);
  description.info.increment = std::move(increment);
  description.info.settings_schema = settings.schema;
  description.topics = pages.topics;
  description.commands = pages.commands;
  for (const std::string& name : pages.slow_commands.value_or(std::vector<std::string>{})) {
    if (std::find(pages.commands.begin(), pages.commands.end(), name) != pages.commands.end()) {
      description.slow.push_back(name);  // a declared command's alone (D216)
    }
  }
  const auto add = [](std::vector<std::string>& list, const std::string& command) {
    if (std::find(list.begin(), list.end(), command) == list.end()) {
      list.push_back(command);
    }
  };
  const auto blocks_of = [&](const std::vector<protocol::PageSection>& sections) {
    for (const protocol::PageSection& section : sections) {
      for (const protocol::PageAction& action : section.actions.value_or(std::vector<protocol::PageAction>{})) {
        if (action.tone == protocol::ActionTone::destructive) {
          add(description.destructive, action.command);  // a section's own action (D202)
        }
      }
      for (const auto* blocks : {&section.blocks, section.advanced ? &*section.advanced : nullptr}) {
        if (blocks == nullptr) {
          continue;
        }
        for (const protocol::PageBlock& block : *blocks) {
          for (const protocol::RowAction& action : block.row_actions.value_or(std::vector<protocol::RowAction>{})) {
            if (action.tone == protocol::ActionTone::destructive) {
              add(description.destructive, action.command);
            }
          }
          if (block.row_secret) {
            add(description.secret, block.row_secret->command);
          }
          if (block.topic && block.kind == protocol::BlockKind::component &&
              block.component == protocol::Component::report_preview) {
            // Its body's share never sent to a paired device (D263), at the field the block draws if it names one.
            SpaceDescription::SharedBody where{*block.topic, {}};
            if (block.props && block.props->is_object() && block.props->contains("field") &&
                (*block.props)["field"].is_string()) {
              where.field = (*block.props)["field"].get<std::string>();
            }
            if (std::find(description.shared.begin(), description.shared.end(), where) == description.shared.end()) {
              description.shared.push_back(std::move(where));
            }
          }
        }
      }
    }
  };
  for (const protocol::Page& page : pages.pages) {
    for (const protocol::PageAction& action : page.actions.value_or(std::vector<protocol::PageAction>{})) {
      if (action.tone == protocol::ActionTone::destructive) {
        add(description.destructive, action.command);
      }
    }
    blocks_of(page.sections.value_or(std::vector<protocol::PageSection>{}));
    for (const protocol::PageTab& tab : page.tabs.value_or(std::vector<protocol::PageTab>{})) {
      blocks_of(tab.sections);
    }
  }
  for (const std::string& name : pages.sensitive_commands.value_or(std::vector<std::string>{})) {
    if (std::find(pages.commands.begin(), pages.commands.end(), name) != pages.commands.end()) {
      add(description.sensitive, name);  // a declared command's alone (D221)
    }
  }
  for (const std::string& name : pages.file_commands.value_or(std::vector<std::string>{})) {
    // A declared command's alone, and one also marked sensitive (D226): the page lint and registration check both.
    if (std::find(pages.commands.begin(), pages.commands.end(), name) != pages.commands.end() &&
        std::find(description.sensitive.begin(), description.sensitive.end(), name) != description.sensitive.end()) {
      add(description.files, name);
    }
  }
  for (const protocol::Setting& setting : settings.settings) {
    if (setting.sensitive.value_or(false) || setting.type == protocol::SettingType::secret) {
      description.sensitive_keys.push_back({setting.key, setting.home});  // a secret is never set from a device
    }
  }
  description.pages = protocol::encode(pages);
  // A paired device's copy (D264): no pc_only page, and no link to one; its topics a device's sub is refused.
  std::vector<std::string> pc_pages;
  for (const protocol::Page& page : pages.pages) {
    if (page.pc_only.value_or(false)) {
      pc_pages.push_back(page.id);
    }
  }
  const auto on_pc = [&](const std::string& page) {
    return std::find(pc_pages.begin(), pc_pages.end(), page) != pc_pages.end();
  };
  if (!pc_pages.empty()) {
    // The commands a pc_only page alone sends are sensitive (D221): a device's call of one is refused, as its sub of
    // such a page's topic is. A command named anywhere a device sees stays a device's to send.
    std::vector<std::string> pc_named;
    std::vector<std::string> device_named;
    const std::function<void(const protocol::Json&, std::vector<std::string>&)> named =
        [&](const protocol::Json& node, std::vector<std::string>& out) {
          if (node.is_string()) {
            const std::string& word = node.get_ref<const std::string&>();
            if (std::find(pages.commands.begin(), pages.commands.end(), word) != pages.commands.end()) {
              out.push_back(word);
            }
          } else if (node.is_object() || node.is_array()) {
            for (const protocol::Json& part : node) {
              named(part, out);
            }
          }
        };
    for (const protocol::Page& page : pages.pages) {
      named(protocol::encode(page), page.pc_only.value_or(false) ? pc_named : device_named);
    }
    for (const protocol::QuickSwitch& q : pages.quick.value_or(std::vector<protocol::QuickSwitch>{})) {
      named(protocol::encode(q), device_named);
    }
    if (pages.scope) {
      named(protocol::encode(*pages.scope), device_named);
    }
    for (const std::string& command : pc_named) {
      if (std::find(device_named.begin(), device_named.end(), command) == device_named.end()) {
        add(description.sensitive, command);
      }
    }
    // Likewise the topics a pc_only page alone draws (D291): kept to this PC whether or not the mod marked them, so that
    // a device's sub of one is refused and a device's page data leaves its name out. A topic named anywhere a device
    // sees (another page, a quick switch, the scope, the space's own fields) stays a device's to watch.
    std::vector<std::string> topic_ids;
    for (const protocol::TopicInfo& t : pages.topics) {
      topic_ids.push_back(t.id);
    }
    std::vector<std::string> pc_drawn;
    std::vector<std::string> device_drawn;
    const std::function<void(const protocol::Json&, std::vector<std::string>&)> drawn =
        [&](const protocol::Json& node, std::vector<std::string>& out) {
          if (node.is_string()) {
            const std::string& word = node.get_ref<const std::string&>();
            if (std::find(topic_ids.begin(), topic_ids.end(), word) != topic_ids.end()) {
              out.push_back(word);
            }
          } else if (node.is_object() || node.is_array()) {
            for (const protocol::Json& part : node) {
              drawn(part, out);
            }
          }
        };
    protocol::Json own_fields = protocol::encode(pages);
    for (const char* field : {"pages", "topics", "commands", "sensitive_commands", "file_commands"}) {
      own_fields.erase(field);  // the pages are walked one by one; the declarations name every topic and command
    }
    drawn(own_fields, device_drawn);
    for (const protocol::Page& page : pages.pages) {
      drawn(protocol::encode(page), page.pc_only.value_or(false) ? pc_drawn : device_drawn);
    }
    for (protocol::TopicInfo& t : description.topics) {
      if (!t.pc_only.value_or(false) && std::find(pc_drawn.begin(), pc_drawn.end(), t.id) != pc_drawn.end() &&
          std::find(device_drawn.begin(), device_drawn.end(), t.id) == device_drawn.end()) {
        t.pc_only = true;
      }
    }
    for (const protocol::Setting& setting : settings.settings) {
      if (on_pc(setting.home)) {
        description.pc_settings.push_back(setting.key);
      }
    }
  }
  if (!pc_pages.empty() && description.pages.is_object() && description.pages.contains("pages")) {
    description.device_pages = description.pages;
    // Nor the names of the topics kept to this PC, marked or drawn by pc_only pages alone (D291), nor a quick switch
    // whose home is a pc_only page.
    if (description.device_pages.contains("topics") && description.device_pages["topics"].is_array()) {
      protocol::Json& topics = description.device_pages["topics"];
      topics.erase(std::remove_if(topics.begin(), topics.end(),
                                  [&](const protocol::Json& t) {
                                    if (!t.is_object() || !t.contains("id") || !t["id"].is_string()) {
                                      return false;
                                    }
                                    const std::string& id = t["id"].get_ref<const std::string&>();
                                    return std::any_of(description.topics.begin(), description.topics.end(),
                                                       [&](const protocol::TopicInfo& d) {
                                                         return d.id == id && d.pc_only.value_or(false);
                                                       });
                                  }),
                   topics.end());
    }
    if (description.device_pages.contains("quick") && description.device_pages["quick"].is_array()) {
      protocol::Json& quick = description.device_pages["quick"];
      const std::vector<std::string>& pc_keys = description.pc_settings;
      quick.erase(std::remove_if(quick.begin(), quick.end(),
                                 [&](const protocol::Json& q) {
                                   return q.is_object() &&
                                          ((q.contains("home") && q["home"].is_string() &&
                                            on_pc(q["home"].get<std::string>())) ||
                                           (q.contains("key") && q["key"].is_string() &&
                                            std::find(pc_keys.begin(), pc_keys.end(), q["key"].get<std::string>()) !=
                                                pc_keys.end()));
                                 }),
                  quick.end());
    }
    protocol::Json& kept = description.device_pages["pages"];
    const auto pc = [&](const protocol::Json& id) {
      return id.is_string() && std::find(pc_pages.begin(), pc_pages.end(), id.get<std::string>()) != pc_pages.end();
    };
    kept.erase(std::remove_if(kept.begin(), kept.end(), [&](const protocol::Json& p) { return p.is_object() && pc(p["id"]); }),
               kept.end());
    // Nor a link to one: a Related link, an action's `opens` or a flow's `then` (D291); the action still runs, and
    // the flow still ends, where the device is.
    const std::function<void(protocol::Json&)> unlink = [&](protocol::Json& node) {
      if (node.is_object()) {
        for (const char* link : {"opens", "then"}) {
          if (node.contains(link) && pc(node[link])) {
            node.erase(link);
          }
        }
      }
      if (node.is_object() || node.is_array()) {
        for (protocol::Json& part : node) {
          unlink(part);
        }
      }
    };
    for (protocol::Json& p : kept) {
      if (p.is_object() && p.contains("related") && p["related"].is_array()) {
        protocol::Json& related = p["related"];
        related.erase(std::remove_if(related.begin(), related.end(), pc), related.end());
      }
      unlink(p);
    }
    if (description.device_pages.contains("categories") && description.device_pages["categories"].is_array()) {
      // Each category without them; a category left with none goes too.
      protocol::Json& categories = description.device_pages["categories"];
      for (protocol::Json& category : categories) {
        if (category.is_object() && category.contains("pages") && category["pages"].is_array()) {
          protocol::Json& listed = category["pages"];
          listed.erase(std::remove_if(listed.begin(), listed.end(), pc), listed.end());
        }
      }
      categories.erase(std::remove_if(categories.begin(), categories.end(),
                                      [](const protocol::Json& c) {
                                        return c.is_object() && c.contains("pages") && c["pages"].is_array() &&
                                               c["pages"].empty();
                                      }),
                       categories.end());
    }
  }
  return description;
}

bool confirmed(const SpaceDescription& description, std::string_view command, const protocol::Json& args) noexcept {
  if (std::find(description.destructive.begin(), description.destructive.end(), command) ==
      description.destructive.end()) {
    return true;
  }
  const auto it = args.is_object() ? args.find("confirm") : args.end();
  return args.is_object() && it != args.end() && it->is_boolean() && it->get<bool>();
}

bool sensitive_command(const SpaceDescription& description, std::string_view command,
                       const protocol::Json& args) noexcept {
  const auto listed = [&](const std::vector<std::string>& list) {
    return std::find(list.begin(), list.end(), command) != list.end();
  };
  if (listed(description.sensitive) || listed(description.secret)) {
    return true;
  }
  const auto text = [&](const char* name) -> std::string_view {
    const auto it = args.is_object() ? args.find(name) : args.end();
    return args.is_object() && it != args.end() && it->is_string() ? std::string_view(it->get_ref<const std::string&>())
                                                                   : std::string_view();
  };
  const auto any = [&](auto&& match) {
    return std::any_of(description.sensitive_keys.begin(), description.sensitive_keys.end(), match);
  };
  if (command == "settings.set") {
    return any([&](const SpaceDescription::SensitiveKey& k) { return k.key == text("key"); });
  }
  if (command == "settings.reset") {
    const std::string_view scope = text("scope");
    const std::string_view target = text("target");
    if (scope == "key") {
      return any([&](const SpaceDescription::SensitiveKey& k) { return k.key == target; });
    }
    if (scope == "page") {
      return any([&](const SpaceDescription::SensitiveKey& k) { return k.home == target; });
    }
    return !description.sensitive_keys.empty();  // all, or a scope the space will refuse anyway
  }
  return false;
}

SpacePort::SpacePort(std::shared_ptr<detail::Hub> hub, std::shared_ptr<detail::PortState> state) noexcept
    : hub_(std::move(hub)), state_(std::move(state)) {}

SpacePort::~SpacePort() = default;

const SpaceDescription& SpacePort::description() const noexcept { return state_->description; }

bool SpacePort::registered() const noexcept { return state_->registered.load(); }

bool SpacePort::poll(SpaceEvent& event) noexcept {
  try {
    event = SpaceEvent{};
    std::lock_guard lock(state_->mutex);
    for (std::size_t i = 0; i < state_->watched.size(); ++i) {
      if (state_->watched[i] != state_->reported[i]) {
        state_->reported[i] = state_->watched[i];
        event.kind = state_->watched[i] != 0 ? SpaceEvent::Kind::watched : SpaceEvent::Kind::unwatched;
        event.topic = std::string(state_->topic_id_locked(i));  // a member's slot keeps its id until this is said
        return true;
      }
    }
    if (!state_->commands.empty()) {
      event = std::move(state_->commands.front());
      state_->commands.pop_front();
      return true;
    }
    return false;
  } catch (...) {
    event = SpaceEvent{};
    return false;
  }
}

bool SpacePort::publish(protocol::Message message) noexcept {
  try {
    detail::Outgoing out;
    out.port = state_;
    if (auto* state = std::get_if<protocol::State>(&message)) {
      out.topic = state_->topic_index(state->topic);
      if (out.topic == detail::npos && state_->is_member(state->topic)) {
        // A family's member (D215): to its slot while a view watches it, else nowhere (as for any unwatched topic).
        std::lock_guard lock(state_->mutex);
        out.topic = state_->member_slot_locked(state->topic);
        if (out.topic == detail::npos || state_->watched[out.topic] == 0) {
          return true;
        }
        out.generation = state_->members[out.topic - state_->declared].generation;
      } else if (out.topic == detail::npos ||
                 state_->description.topics[out.topic].shape != protocol::TopicShape::state ||
                 state_->description.topics[out.topic].family.value_or(false)) {
        return false;  // not a topic of the space's; or a family itself, whose members alone are published
      }
      state->space = state_->description.info.id;
      out.kind = detail::Outgoing::Kind::state;
      out.rev = state->rev;
    } else if (auto* rows = std::get_if<protocol::Rows>(&message)) {
      out.topic = state_->topic_index(rows->topic);
      // An empty batch is a stream's clearing, past a gap (protocol 1.1).
      if (out.topic == detail::npos || state_->description.topics[out.topic].shape != protocol::TopicShape::stream ||
          rows->rows.size() > protocol::kRowsPerBatch) {
        return false;
      }
      for (const protocol::Json& row : rows->rows) {
        if (!row.is_object()) {
          return false;
        }
      }
      rows->space = state_->description.info.id;
      out.kind = detail::Outgoing::Kind::rows;
      out.from_seq = rows->from_seq;
      out.dropped = rows->dropped;
    } else {
      return false;
    }
    out.frame = detail::encode_to_page(message);
    if (out.frame == nullptr) {
      return false;
    }
    auto* state = std::get_if<protocol::State>(&message);
    const bool shared = state != nullptr && detail::strip_shared(state_->description, state->topic, state->body);
    const bool kept_here = state != nullptr && detail::strip_pc_settings(state_->description, state->topic, state->body);
    if (shared || kept_here) {
      // A paired device's copy, encoded here once: a report preview's shared text taken out (D263), and the settings
      // homed on pages kept to this PC (D264).
      out.device_frame = detail::encode_to_page(message);
      if (out.device_frame == nullptr) {
        return false;
      }
    }
    if (auto* rows = std::get_if<protocol::Rows>(&message)) {
      out.rows = std::move(rows->rows);
    }
    std::lock_guard lock(hub_->mutex);
    if (!registered()) {
      return false;
    }
    if (!hub_->running) {
      return true;  // nothing watches anything while the server is off
    }
    if (out.kind == detail::Outgoing::Kind::state) {
      // Only the newest state of a topic is worth sending (§2.4).
      for (detail::Outgoing& waiting : hub_->inbox) {
        if (waiting.kind == out.kind && waiting.port == out.port && waiting.topic == out.topic) {
          waiting = std::move(out);
          hub_->signal_locked();
          return true;
        }
      }
    }
    if (hub_->inbox.size() >= detail::kMaxInbox) {
      return false;
    }
    hub_->inbox.push_back(std::move(out));
    hub_->signal_locked();
    return true;
  } catch (...) {
    return false;
  }
}

bool SpacePort::answer(const CommandRef& reply, protocol::Result result) noexcept {
  try {
    const bool ok = result.ok.value_or(false);
    if (ok == result.error.has_value() || (result.ok.has_value() && !ok)) {
      return false;  // ok: true, or an error: exactly one (§6.3)
    }
    result.space = state_->description.info.id;
    result.id = reply.id;
    if (reply.secret) {
      result.body.reset();  // a row secret's result is ok or a refusal's words, never a body (D194, invariant 5)
    }
    detail::Outgoing out;
    out.kind = detail::Outgoing::Kind::result;
    out.port = state_;
    out.reply = reply;
    out.frame = detail::encode_to_page(protocol::Message{std::move(result)});
    if (out.frame == nullptr) {
      return false;
    }
    std::lock_guard lock(hub_->mutex);
    if (!registered()) {
      return false;
    }
    if (!hub_->running) {
      return true;
    }
    if (hub_->inbox.size() >= detail::kMaxInbox) {
      return false;
    }
    hub_->inbox.push_back(std::move(out));
    hub_->signal_locked();
    return true;
  } catch (...) {
    return false;
  }
}

}  // namespace grace::serve
