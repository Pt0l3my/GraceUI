// SPDX-License-Identifier: MIT
// parts.h: a table's row drawer's member (protocol 1.27, D330), checked and put in one shape: {parts} or {gone}. Each
// part has a label, starts open or folded, and holds short fields, one long text, or marked runs: a text whose spans the
// space marks muted or struck, each mark with its note, the space's words, so that no mark is told by colour or a line
// alone. A text is a run of its own, unmarked. Pure. The browser view's web/src/model/parts.ts does the same, and both
// run fixtures/parts-cases.json. A part without a label is left out; a part whose content breaks a rule keeps its label
// and says why, so that a reader sees that something was not shown and the space's author learns what.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "grace/protocol/codec.h"

namespace grace::view {

struct PartField {
  std::string label;
  std::string value;
};

struct PartRun {
  enum class Mark : std::uint8_t { none, muted, struck };
  std::string text;
  Mark mark = Mark::none;
  std::string note;  // a marked run's, the space's words ("Recall line", "Removed: stage direction")
};

struct DrawerPart {
  enum class Kind : std::uint8_t { fields, text, invalid };
  std::string label;
  bool folded = false;
  Kind kind = Kind::invalid;
  std::vector<PartField> fields;  // fields'
  std::vector<PartRun> runs;      // a text's (one unmarked run) or runs'
  std::string fault;              // an invalid part's: the rule it breaks
};

struct DrawerMember {
  enum class State : std::uint8_t { parts, gone, invalid };
  State state = State::invalid;
  std::string gone;  // the space's words for a row older than the kept ones
  std::vector<DrawerPart> parts;
};

inline constexpr std::size_t kPartsMax = 32;             // EST: parts drawn; the rest are left out
inline constexpr std::size_t kPartLabelMax = 64;         // characters: a part's label, a field's label, a run's note
inline constexpr std::size_t kPartFieldsMax = 16;        // EST
inline constexpr std::size_t kPartValueMax = 1024;       // characters
inline constexpr std::size_t kPartTextMax = 64 * 1024;   // bytes: a text, or a part's runs together
inline constexpr std::size_t kPartRunsMax = 512;         // EST
inline constexpr std::size_t kPartGoneMax = 256;         // characters

DrawerMember parse_member(const protocol::Json& body);
// The member as the shared cases write it, for the tests that compare the two views.
protocol::Json member_json(const DrawerMember& member);
// The text a part holds, its runs joined: what a reader reads, marks aside.
std::string part_text(const DrawerPart& part);

}  // namespace grace::view
