// SPDX-License-Identifier: MIT
// transcript.h: who said what (protocol 1.35, D427), from a transcript's body, {lines: [{who, to, text, when, own}]}:
// each run of one speaker's lines a turn, their name said once; a line of nobody's a note between turns. Pure. The
// browser view's web/src/model/transcript.ts follows the same rules, checked against fixtures/transcript-cases.json.
#pragma once

#include <string>
#include <vector>

#include "grace/protocol/messages.h"

namespace grace::view {

struct TranscriptLine {
  std::string text;
  std::string when;  // empty: as the line before it, or not said
  bool operator==(const TranscriptLine&) const = default;
};

struct TranscriptTurn {
  std::string who;  // empty: a note, nobody's words
  std::string to;
  bool own = false;  // the player's
  std::vector<TranscriptLine> lines;
  bool operator==(const TranscriptTurn&) const = default;
};

// A body's turns, read tolerantly: a line without words is left out, words of another kind are none, and a break or a
// tab in them is a space.
std::vector<TranscriptTurn> transcript_turns(const protocol::Json& body);

}  // namespace grace::view
