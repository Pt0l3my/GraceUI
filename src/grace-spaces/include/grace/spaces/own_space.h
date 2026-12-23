// SPDX-License-Identifier: MIT
// own_space.h: GraceUI's own space (D79, D115, D169): its page data and settings, from grace-pages, held by one settings
// store that both views share. The in-game menu changes settings through apply(); the browser's views reach it through
// grace-serve's port, which serve() answers: settings.set and settings.reset by the store (its one entry point,
// invariant 3), dashboard.disconnect by the host's hook, menu.close refused not_now (the browser has no menu to close),
// and GraceUI's other declared commands (mods.notices, D181) by the host's command hook. The settings topic is published
// to the views that watch it after every change, whichever view made it; GraceUI's other topics (graceui.mods,
// graceui.notices) carry the bodies the host sets, published the same way. Used from one thread only (GraceUI's own,
// in the host). No Win32.
#pragma once

#include <cstdint>
#include <functional>
#include <optional>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "grace/pages/settings_store.h"
#include "grace/protocol/messages.h"
#include "grace/serve/server.h"
#include "grace/serve/space.h"

namespace grace::spaces {

class OwnSpace {
 public:
  struct Hooks {
    std::function<void()> disconnect;  // dashboard.disconnect: renew the session (the server's renew_session)
    // GraceUI's other declared commands (D181): the host's answer, its one entry point for each (invariant 3).
    std::function<pages::Outcome(const protocol::Cmd&)> command;
    // A setting's own rules past its description's, checked before a settings.set takes it (hotkeys.menu, D208):
    // refused with its words when the host says so.
    std::function<std::optional<pages::Outcome>(const protocol::Cmd&)> check;
  };

  // GraceUI's own space as grace-pages compiled it: false with `why` if it does not load (never, for the built-in one).
  bool load(std::string& why);
  bool loaded() const noexcept { return loaded_; }
  // For a process that is not the game (D408), after load() and before attach(): what only the game can use is left out
  // of its pages and its settings' description, and refused by apply: the hotkeys, and other devices at home (G9). The
  // store keeps those settings' values, so that saved_settings() writes them back as they were.
  void without_game();

  const protocol::SpacePages& pages() const noexcept { return pages_; }
  const protocol::SettingsDescription& settings() const noexcept { return settings_; }
  const pages::SettingsStore& store() const noexcept { return store_; }
  // Rises with every change of a setting, whichever view made it: a view compares it with the last it saw.
  std::uint64_t revision() const noexcept { return revision_; }

  // A topic of GraceUI's own other than settings (D181): the host sets its newest body, which goes to the views
  // watching it; state_of gives it to the in-game view (null before the host set it, or for a topic not declared).
  // set_state answers false for a topic the page data does not declare.
  bool set_state(std::string_view topic, protocol::Json body);
  const protocol::Json* state_of(std::string_view topic) const;
  // A stream topic of GraceUI's own (D328, the Log page's): rows the host appends, each given the next seq, the ring
  // the page data declares keeping the newest. The new rows go to the views watching it, every row the ring holds to a
  // view that starts to watch it, and state_of gives the in-game view {"rows": [...]}, oldest first, each with its seq,
  // as the menu keeps a mod's stream (D257). False for a topic the page data does not declare as a stream.
  bool append_rows(std::string_view topic, std::vector<protocol::Json> rows);
  // Rises with every set_state: the in-game view compares it with the last it took.
  std::uint64_t states_revision() const noexcept { return states_revision_; }

  // GraceUI's settings kept between sessions (D84, D179): what to write, and what an earlier session wrote, taken back
  // before the space is attached (no view has seen the store yet, so nothing is published and the revision stays).
  protocol::Json saved_settings() const { return store_.saved(); }
  pages::SettingsStore::Restored restore_settings(const protocol::Json& saved) { return store_.restore(saved); }

  // Another process may have written the file since this one last read or wrote it (D408): the game while a dashboard
  // of the closed game still served, or the other way round. `base` is what this one knew the file to hold, `theirs`
  // what it holds now, both as saved_settings() gives them. A setting they changed and this process did not is taken,
  // through apply(), its rules with it; one changed here stays. How many were taken.
  std::size_t take_saved(const protocol::Json& base, const protocol::Json& theirs);

  // A command from the in-game menu: settings.set and settings.reset by the store (on a change the settings topic goes
  // out to every view watching it); another declared command by the host's command hook (D181).
  pages::Outcome apply(const protocol::Cmd& command);

  // Joins the server (once for the session): `version` and `increment` as welcome names them.
  void attach(serve::Server& server, const std::string& version, Hooks hooks, serve::SpaceWake wake = {});
  // Answers what the browser's views asked since the last call: subscriptions to the settings topic, and commands.
  void serve();

  // The settings topic's body: the description, the values (a secret's as its status), the keys changed.
  protocol::SettingsBody settings_body() const;

 private:
  struct Topic {
    protocol::Json body;
    std::uint64_t rev = 0;  // 0 before the host set it
    bool watched = false;
    std::uint64_t published = 0;
    bool stream = false;          // a stream's rows (D328): body {"rows": [...]}, each with its seq
    std::uint32_t ring = 0;       // the most rows it keeps
    std::uint64_t next_seq = 1;   // the seq the next row takes
    std::uint64_t sent_seq = 0;   // the seq of the first row the port has not taken since the watch began; 0 for none
  };
  void publish_rows(const std::string& topic, Topic& state);

  void publish_settings();
  void publish_topic(const std::string& topic, Topic& state);
  bool declared_command(std::string_view name) const;
  pages::Outcome apply_any(const protocol::Cmd& command);  // settings.set and settings.reset, whoever asks

  bool loaded_ = false;
  bool with_game_ = true;
  protocol::SpacePages pages_;
  protocol::SettingsDescription settings_;
  pages::SettingsStore store_;
  std::uint64_t revision_ = 1;
  std::uint64_t published_rev_ = 0;
  bool settings_watched_ = false;
  std::map<std::string, Topic, std::less<>> topics_;  // the declared topics other than settings
  std::uint64_t states_revision_ = 0;
  std::shared_ptr<serve::SpacePort> port_;
  Hooks hooks_;
};

// take_saved's choice, pure: the settings `theirs` changed since `base` and `ours` did not, each with its new value, or
// none where it is the default again (a default is not saved).
std::vector<std::pair<std::string, std::optional<protocol::Json>>> saved_changes(const protocol::Json& base,
                                                                                 const protocol::Json& ours,
                                                                                 const protocol::Json& theirs);

// The same for a list of ids that stand for "on" (the quiet mods, the mods with pictures off): each id with whether it
// is on now.
std::vector<std::pair<std::string, bool>> id_changes(const std::vector<std::string>& base,
                                                     const std::vector<std::string>& ours,
                                                     const std::vector<std::string>& theirs);

}  // namespace grace::spaces
