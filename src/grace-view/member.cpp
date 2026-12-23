// SPDX-License-Identifier: MIT
// member.cpp: member.h's rules.
#include "grace/view/member.h"

#include <algorithm>

namespace grace::view {

using protocol::Naming;

bool member_key(std::string_view family, std::string_view key) noexcept {
  if (key.empty() || family.size() + 1 + key.size() > 64) {
    return false;
  }
  return std::all_of(key.begin(), key.end(), [](char c) {
    return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-';
  });
}

std::optional<Naming> names_member(const protocol::TopicInfo& topic, const protocol::Page& page) {
  if (topic.of) {
    return topic.of;
  }
  if (page.scoped.value_or(false) && (!page.master || topic.id != page.master->detail)) {
    return Naming::scope;
  }
  return page.master ? std::optional(Naming::row) : std::nullopt;
}

std::string member_topic(std::string_view family, Naming by, std::string_view scope, std::string_view key) {
  std::string name;
  switch (by) {
    case Naming::row: name = key; break;
    case Naming::scope: name = scope; break;
    case Naming::both:
      if (scope.empty() || key.empty() || scope.find('.') != std::string_view::npos ||
          family.size() + 1 + scope.size() + 1 + key.size() > 64) {
        return {};
      }
      name.append(scope).append(".").append(key);
      break;
  }
  return name.empty() ? std::string() : std::string(family) + "/" + name;
}

bool holds_something(const protocol::Json* value) noexcept {
  if (value == nullptr || value->is_null()) {
    return false;
  }
  if (value->is_boolean()) {
    return value->get<bool>();
  }
  if (value->is_number()) {
    return value->get<double>() != 0;
  }
  if (const auto* words = value->get_ptr<const std::string*>()) {
    return !words->empty();
  }
  return !value->empty();
}

}  // namespace grace::view
