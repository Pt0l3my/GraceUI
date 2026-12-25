// space.cpp: SpacePort (space.h), on the space's own thread: its events from the I/O thread, and what it publishes and
// answers, encoded here once as WebSocket text frames, so that the I/O thread only routes bytes (D55).
#include <algorithm>
#include <cstring>
#include <functional>
#include <utility>

#include "grace/protocol/frame.h"
#include "grace/serve/downloads.h"
#include "grace/serve/limits.h"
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

bool download_command(const SpaceDescription& description, std::string_view command) noexcept {
  const std::vector<std::string>& all = description.downloads;
  return std::find(all.begin(), all.end(), command) != all.end();
}

const MapBounds* SpaceDescription::map(std::string_view id) const noexcept {
  for (const MapBounds& m : maps) {
    if (m.id == id) {
      return &m;
    }
  }
  return nullptr;
}

bool check_graphs(const protocol::SpacePages& pages, std::string& why) {
  const auto graph_id = [](const std::string& id, std::size_t most, bool slash) {
    if (id.empty() || id.size() > most) {
      return false;
    }
    return std::all_of(id.begin(), id.end(), [&](char ch) {
      return (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') || ch == '.' || ch == '_' || ch == '-' ||
             (slash && ch == '/');
    });
  };
  const auto topic_of = [&](const std::string& id) -> const protocol::TopicInfo* {
    const auto t = std::find_if(pages.topics.begin(), pages.topics.end(),
                                [&](const protocol::TopicInfo& x) { return x.id == id; });
    return t == pages.topics.end() ? nullptr : &*t;
  };
  std::vector<std::string> ids;
  static const std::vector<protocol::GraphInfo> kNone;
  for (const protocol::GraphInfo& g : pages.graphs ? *pages.graphs : kNone) {
    const std::string where = "graph " + g.id;
    if (!graph_id(g.id, 32, false) || std::find(ids.begin(), ids.end(), g.id) != ids.end() || g.name.empty()) {
      why = where + ": its id is 1 to 32 of a-z, 0-9, '.', '_' and '-', once a space, and it has a name (D361)";
      return false;
    }
    ids.push_back(g.id);
    std::vector<std::string> kinds;
    for (const protocol::GraphKind& k : g.kinds) {
      if (!graph_id(k.id, 64, true) || k.name.empty() || std::find(kinds.begin(), kinds.end(), k.id) != kinds.end()) {
        why = where + ": its kinds are 1 to 16, each id of a-z, 0-9, '.', '_', '/' and '-' once, with a name (D361)";
        return false;
      }
      kinds.push_back(k.id);
    }
    std::vector<std::string> links;
    for (const protocol::GraphLinkKind& l : g.links) {
      if (!graph_id(l.id, 64, true) || l.name.empty() || std::find(links.begin(), links.end(), l.id) != links.end()) {
        why = where + ": its link kinds are 1 to 8, each id once, with a name (D361)";
        return false;
      }
      links.push_back(l.id);
    }
    if (kinds.empty() || links.empty()) {
      why = where + ": it has a kind of node and a kind of link at least (D361)";
      return false;
    }
    if (g.detail_family) {
      const protocol::TopicInfo* t = topic_of(*g.detail_family);
      if (t == nullptr || !t->family.value_or(false)) {
        why = where + ": its detail family is a family topic of the space's (D361); a private one from 1.30, its words "
                      "drawn in its blocks alone (D274, proposal 0021)";
        return false;
      }
    }
    if (g.family) {  // its body's parts (D364), members of a family of their own
      const protocol::TopicInfo* t = topic_of(*g.family);
      if (t == nullptr || !t->family.value_or(false) || t->private_.value_or(false) ||
          t->shape != protocol::TopicShape::state || (g.detail_family && *g.detail_family == *g.family)) {
        why = where + ": its family of parts is a state family topic of the space's, not private, other than its "
                      "detail family (D364)";
        return false;
      }
    }
  }
  const auto blocks_ok = [&](const protocol::Page& page, const std::vector<protocol::PageSection>& sections) {
    for (const protocol::PageSection& section : sections) {
      std::vector<const protocol::PageBlock*> all;  // pointers into the section itself, never into a copy
      for (const protocol::PageBlock& b : section.blocks) {
        all.push_back(&b);
      }
      if (section.advanced) {
        for (const protocol::PageBlock& b : *section.advanced) {
          all.push_back(&b);
        }
      }
      for (const protocol::PageBlock* b : all) {
        if (b->component != protocol::Component::graph) {
          continue;
        }
        const protocol::Json* named = b->props && b->props->is_object() && b->props->contains("graph")
                                          ? &(*b->props)["graph"] : nullptr;
        if (named == nullptr || !named->is_string() ||
            std::find(ids.begin(), ids.end(), named->get<std::string>()) == ids.end()) {
          why = "a graph block names one of the space's graphs in props.graph (D361)";
          return false;
        }
        // Its topic a state topic of the space's own; on a scoped page a family of its own too, whose scope's member
        // it draws (D365), but neither the master's detail nor the graph's own families.
        const protocol::TopicInfo* t = b->topic ? topic_of(*b->topic) : nullptr;
        const protocol::GraphInfo* g = nullptr;
        for (const protocol::GraphInfo& each : pages.graphs ? *pages.graphs : kNone) {
          g = each.id == named->get<std::string>() ? &each : g;
        }
        const bool family = t != nullptr && t->family.value_or(false);
        const bool scoped_family = family && page.scoped.value_or(false) &&
                                   (!page.master || page.master->detail != t->id) && g != nullptr &&
                                   g->family != t->id && g->detail_family != t->id;
        if (t == nullptr || t->shape != protocol::TopicShape::state || (family && !scoped_family) ||
            t->private_.value_or(false) || t->id == "settings" || t->id == "space.state") {
          why = "a graph block's topic is a state topic of the space's own, neither a family nor private, or on a "
                "scoped page a family whose scope's member it draws (D361, D365)";
          return false;
        }
      }
    }
    return true;
  };
  for (const protocol::Page& p : pages.pages) {
    if (p.sections && !blocks_ok(p, *p.sections)) {
      return false;
    }
    if (p.tabs) {
      for (const protocol::PageTab& tab : *p.tabs) {
        if (!blocks_ok(p, tab.sections)) {
          return false;
        }
      }
    }
  }
  return true;
}

bool check_maps(const protocol::SpacePages& pages, std::string& why) {
  if (!pages.maps) {
    return true;
  }
  const auto name_ok = [](const std::string& id) {
    if (id.empty() || id.size() > 32) {
      return false;
    }
    return std::all_of(id.begin(), id.end(), [](char ch) {
      return (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') || ch == '.' || ch == '_' || ch == '-';
    });
  };
  const auto grid_ok = [](const std::vector<std::uint32_t>& tiles) {
    return tiles.size() == 2 && tiles[0] >= 1 && tiles[0] <= 64 && tiles[1] >= 1 && tiles[1] <= 64;
  };
  std::vector<std::string> ids;
  std::vector<std::string> revisions;
  for (const protocol::MapInfo& m : *pages.maps) {
    const std::string where = "map " + m.id;
    if (!name_ok(m.id) || std::find(ids.begin(), ids.end(), m.id) != ids.end()) {
      why = where + ": its id is 1 to 32 of a-z, 0-9, '.', '_' and '-', once a space (D296)";
      return false;
    }
    ids.push_back(m.id);
    if (m.levels.empty() || m.levels.size() > 6) {
      why = where + ": one to six levels (D296)";
      return false;
    }
    double last = 2;
    for (std::size_t i = 0; i < m.levels.size(); ++i) {
      const protocol::MapLevel& level = m.levels[i];
      if (!grid_ok(level.tiles) || !(level.scale > 0) || !(level.scale <= 1) || (i == 0 && level.scale != 1) ||
          !(level.scale < last)) {
        why = where + ": level " + std::to_string(i) + " is 1 to 64 tiles a side, its scale 1 for level 0 and each " +
              "next smaller, above 0 (D296)";
        return false;
      }
      last = level.scale;
    }
    if (m.heights && (!grid_ok(m.heights->tiles) || m.heights->levels < 1 || m.heights->levels > 6 || !m.metres)) {
      why = where + ": its heights are 1 to 64 tiles a side and 1 to 6 levels, with metres (D296)";
      return false;
    }
    if (m.metres && (m.metres->size() != 2 || !((*m.metres)[0] >= 1 && (*m.metres)[0] <= 1e6) ||
                     !((*m.metres)[1] >= 1 && (*m.metres)[1] <= 1e6))) {
      why = where + ": metres is [width, height], 1 to 1,000,000 each (D296)";
      return false;
    }
    const auto topic = std::find_if(pages.topics.begin(), pages.topics.end(),
                                    [&](const protocol::TopicInfo& t) { return t.id == m.revision; });
    if (topic == pages.topics.end() || topic->shape != protocol::TopicShape::state || topic->family.value_or(false) ||
        topic->private_.value_or(false) || m.revision == "settings" || m.revision == "space.state" ||
        std::find(revisions.begin(), revisions.end(), m.revision) != revisions.end()) {
      why = where + ": its revision is a state topic of the space's own, neither a family nor private, and no other " +
            "map's (D296)";
      return false;
    }
    revisions.push_back(m.revision);
  }
  return true;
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
  for (const std::string& name : pages.download_commands.value_or(std::vector<std::string>{})) {
    // As a file command's, the other way (D464): declared, sensitive, and none that takes a file itself.
    if (std::find(pages.commands.begin(), pages.commands.end(), name) != pages.commands.end() &&
        std::find(description.sensitive.begin(), description.sensitive.end(), name) != description.sensitive.end() &&
        !file_command(description, name)) {
      add(description.downloads, name);
    }
  }
  for (const protocol::Setting& setting : settings.settings) {
    if (setting.sensitive.value_or(false) || setting.type == protocol::SettingType::secret) {
      description.sensitive_keys.push_back({setting.key, setting.home});  // a secret is never set from a device
    }
  }
  // The maps (D296, D299): each one's grids and revision, and whether only pages kept to this PC draw it, so that a
  // paired device is refused its tiles (D264). A map no block draws on a device's page is this PC's alone.
  std::vector<std::string> device_maps;
  const auto maps_in = [&](const std::vector<protocol::PageSection>& sections, bool device) {
    for (const protocol::PageSection& section : sections) {
      for (const auto* blocks : {&section.blocks, section.advanced ? &*section.advanced : nullptr}) {
        if (blocks == nullptr) {
          continue;
        }
        for (const protocol::PageBlock& block : *blocks) {
          if (device && block.kind == protocol::BlockKind::component && block.component == protocol::Component::map &&
              block.props && block.props->is_object() && block.props->contains("map") &&
              (*block.props)["map"].is_string()) {
            device_maps.push_back((*block.props)["map"].get<std::string>());
          }
        }
      }
    }
  };
  for (const protocol::Page& page : pages.pages) {
    const bool device = !page.pc_only.value_or(false);
    maps_in(page.sections.value_or(std::vector<protocol::PageSection>{}), device);
    for (const protocol::PageTab& tab : page.tabs.value_or(std::vector<protocol::PageTab>{})) {
      maps_in(tab.sections, device);
    }
  }
  for (const protocol::MapInfo& m : pages.maps.value_or(std::vector<protocol::MapInfo>{})) {
    MapBounds bounds;
    bounds.id = m.id;
    for (const protocol::MapLevel& level : m.levels) {
      if (level.tiles.size() == 2) {
        bounds.levels.push_back({level.tiles[0], level.tiles[1]});
      }
    }
    if (m.heights && m.heights->tiles.size() == 2) {
      for (std::uint32_t k = 0; k < m.heights->levels && k < 6; ++k) {
        const std::uint32_t step = 1u << k;  // level k: ceil(level 0's / 2^k) a side
        bounds.heights.push_back({(m.heights->tiles[0] + step - 1) / step, (m.heights->tiles[1] + step - 1) / step});
      }
    }
    bounds.revision = m.revision;
    bounds.pc_only = std::find(device_maps.begin(), device_maps.end(), m.id) == device_maps.end();
    description.maps.push_back(std::move(bounds));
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
    // A map's own fields (its layers' topics and families, its time now, its seen command) go with its map: kept to
    // this PC with a map only pc_only pages draw (D299), a device's with one a device sees (D320).
    const auto map_pc_only = [&](const std::string& id) {
      const MapBounds* bounds = description.map(id);
      return bounds == nullptr || bounds->pc_only;
    };
    for (const protocol::MapInfo& m : pages.maps.value_or(std::vector<protocol::MapInfo>{})) {
      named(protocol::encode(m), map_pc_only(m.id) ? pc_named : device_named);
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
    for (const char* field : {"pages", "topics", "commands", "sensitive_commands", "file_commands", "download_commands", "maps"}) {
      own_fields.erase(field);  // the pages are walked one by one; the declarations name every topic and command
    }
    drawn(own_fields, device_drawn);
    for (const protocol::Page& page : pages.pages) {
      drawn(protocol::encode(page), page.pc_only.value_or(false) ? pc_drawn : device_drawn);
    }
    for (const protocol::MapInfo& m : pages.maps.value_or(std::vector<protocol::MapInfo>{})) {
      drawn(protocol::encode(m), map_pc_only(m.id) ? pc_drawn : device_drawn);  // its layers' topics, with it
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
    // Nor a map only pages kept to this PC draw (D299): its tiles are refused to a device, and its name left out.
    if (description.device_pages.contains("maps") && description.device_pages["maps"].is_array()) {
      protocol::Json& maps = description.device_pages["maps"];
      maps.erase(std::remove_if(maps.begin(), maps.end(),
                                [&](const protocol::Json& m) {
                                  if (!m.is_object() || !m.contains("id") || !m["id"].is_string()) {
                                    return false;
                                  }
                                  const MapBounds* bounds = description.map(m["id"].get_ref<const std::string&>());
                                  return bounds != nullptr && bounds->pc_only;
                                }),
                 maps.end());
      if (maps.empty()) {
        description.device_pages.erase("maps");
      }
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
      if (state_->watched_anew[i] != 0) {
        state_->watched_anew[i] = 0;
        state_->reported[i] = 0;  // unwatched now, and watched at the next poll if it still is
        event.kind = SpaceEvent::Kind::unwatched;
        event.topic = std::string(state_->topic_id_locked(i));
        return true;
      }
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
    if (!state_->tiles.empty()) {
      event = std::move(state_->tiles.front());  // a tile asked for (D298), after the commands
      state_->tiles.pop_front();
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

TileAnswer SpacePort::answer_tile(const CommandRef& reply, TileStatus status,
                                  std::span<const std::uint8_t> bytes) noexcept {
  try {
    detail::Outgoing out;
    {
      std::lock_guard lock(state_->mutex);
      auto& waits = state_->tile_waits;
      const auto it = std::find_if(waits.begin(), waits.end(), [&](const detail::PortState::TileWait& w) {
        return w.connection == reply.connection && w.id == reply.id;
      });
      if (it == waits.end()) {
        const std::uint64_t ref = (reply.connection << 32) | reply.id;
        const auto& expired = state_->tile_expired;
        return std::find(expired.begin(), expired.end(), ref) != expired.end() ? TileAnswer::too_late
                                                                               : TileAnswer::refused;
      }
      if ((status == TileStatus::bytes) != (bytes.size() == tile_bytes(it->kind)) ||
          (status != TileStatus::bytes && !bytes.empty())) {
        return TileAnswer::refused;  // the kind's own size with bytes (D297), and nothing with none or stale
      }
      out.tile_key = std::move(it->key);
      waits.erase(it);
    }
    out.kind = detail::Outgoing::Kind::tile;
    out.port = state_;
    out.reply = reply;
    out.tile_status = status;
    if (status == TileStatus::bytes) {
      std::string copy(bytes.size(), '\0');
      std::memcpy(copy.data(), bytes.data(), bytes.size());
      out.frame = std::make_shared<const std::string>(std::move(copy));
    }
    std::lock_guard lock(hub_->mutex);
    if (!registered() || !hub_->running) {
      return TileAnswer::too_late;  // its view has gone with the space or the server
    }
    // Past the inbox's cap too: at most kMaxTileRequests a space wait, so the answers are bounded already.
    hub_->inbox.push_back(std::move(out));
    hub_->signal_locked();
    return TileAnswer::ok;
  } catch (...) {
    return TileAnswer::refused;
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
    result.file.reset();  // GraceUI's alone to set (D464): a file goes by answer_file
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

namespace {

// A given file's bytes (D464): zeroed before the memory goes back, as an upload's are (D226), once the last holder lets
// go.
struct GivenBytes {
  explicit GivenBytes(std::span<const std::uint8_t> from) : bytes(from.size(), '\0') {
    std::memcpy(bytes.data(), from.data(), from.size());
  }
  ~GivenBytes() {
    volatile char* each = bytes.data();
    for (std::size_t i = 0; i < bytes.size(); ++i) {
      each[i] = 0;
    }
  }
  GivenBytes(const GivenBytes&) = delete;
  GivenBytes& operator=(const GivenBytes&) = delete;
  std::string bytes;
};

}  // namespace

bool SpacePort::answer_file(const CommandRef& reply, protocol::Result result, std::string_view name,
                            std::span<const std::uint8_t> bytes) noexcept {
  try {
    static_assert(kMaxFileName == protocol::kFileNameMax, "the schema's own");
    if (!reply.download || !result.ok.value_or(false) || result.error || !file_name_ok(name) || bytes.empty() ||
        bytes.size() > protocol::kFileMax) {
      return false;
    }
    result.space = state_->description.info.id;
    result.id = reply.id;
    // As it will be sent, with its ticket's room: a body too long for a frame is refused here, not lost later.
    result.file = protocol::GivenFile{std::string(name), static_cast<std::uint32_t>(bytes.size()),
                                      std::string(kTokenChars, 'A')};
    if (detail::encode_to_page(protocol::Message{result}) == nullptr) {
      return false;
    }
    result.file.reset();
    detail::Outgoing out;
    out.kind = detail::Outgoing::Kind::result;
    out.port = state_;
    out.reply = reply;
    out.result = std::move(result);
    out.file_name = std::string(name);
    const auto kept = std::make_shared<GivenBytes>(bytes);
    out.file = std::shared_ptr<const std::string>(kept, &kept->bytes);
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
