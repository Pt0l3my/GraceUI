// SPDX-License-Identifier: MIT
// transcript.cpp: who said what (protocol 1.35, D427). See transcript.h.
#include "grace/view/transcript.h"

#include <utility>

namespace grace::view {

namespace {

// A member's words on one line, or none.
std::string words_of(const protocol::Json& line, const char* member) {
  std::string out;
  const auto found = line.find(member);
  if (found == line.end() || !found->is_string()) {
    return out;
  }
  bool space = false;
  for (const char ch : found->get_ref<const std::string&>()) {
    if (ch == ' ' || ch == '\n' || ch == '\r' || ch == '\t') {
      space = !out.empty();
      continue;
    }
    if (space) {
      out += ' ';
      space = false;
    }
    out += ch;
  }
  return out;
}

}  // namespace

std::vector<TranscriptTurn> transcript_turns(const protocol::Json& body) {
  std::vector<TranscriptTurn> turns;
  const auto lines = body.is_object() ? body.find("lines") : body.end();
  if (!body.is_object() || lines == body.end() || !lines->is_array()) {
    return turns;
  }
  std::string when;  // the last time said in the turn
  for (const protocol::Json& line : *lines) {
    if (!line.is_object()) {
      continue;
    }
    std::string said = words_of(line, "text");
    if (said.empty()) {
      continue;
    }
    TranscriptTurn turn;
    turn.who = words_of(line, "who");
    if (!turn.who.empty()) {
      turn.to = words_of(line, "to");
      const auto own = line.find("own");
      turn.own = own != line.end() && own->is_boolean() && own->get<bool>();
    }
    const std::string at = words_of(line, "when");
    if (!turns.empty() && !turn.who.empty() && turns.back().who == turn.who && turns.back().to == turn.to &&
        turns.back().own == turn.own) {
      turns.back().lines.push_back({std::move(said), at == when ? std::string() : at});
    } else {
      turn.lines.push_back({std::move(said), at});
      turns.push_back(std::move(turn));
      when.clear();
    }
    if (!at.empty()) {
      when = at;
    }
  }
  return turns;
}

}  // namespace grace::view
