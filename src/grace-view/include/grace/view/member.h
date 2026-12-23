// SPDX-License-Identifier: MIT
// member.h: which member of a topic family a page draws (D215, D254, D429), and whether a topic's body holds anything
// for a tab shown with it (D432). Pure. The browser view's web/src/model/member.ts follows the same rules, checked
// against fixtures/member-cases.json.
#pragma once

#include <optional>
#include <string>
#include <string_view>

#include "grace/protocol/messages.h"

namespace grace::view {

// A row's key as a member's: 1 or more of the id characters but '/', the member's whole id at most 64 bytes.
bool member_key(std::string_view family, std::string_view key) noexcept;

// What names the members of family `topic` that `page` draws: the family's own `of`; else on a scoped page the scope,
// but for its list's detail; else its list's chosen row; none on a page with neither.
std::optional<protocol::Naming> names_member(const protocol::TopicInfo& topic, const protocol::Page& page);

// The member's topic: <family>/<key>, <family>/<scope> or <family>/<scope>.<key>. Empty while what names it is not
// chosen, and for a pair that names none: a scope with a dot, which would part it from the key in two ways, or an id of
// more than 64 bytes.
std::string member_topic(std::string_view family, protocol::Naming by, std::string_view scope, std::string_view key);

// Whether a tab shown with `value` has something: not for no value, null, false, 0, or an empty text, list or object.
bool holds_something(const protocol::Json* value) noexcept;

}  // namespace grace::view
