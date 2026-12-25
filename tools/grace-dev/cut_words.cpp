// SPDX-License-Identifier: MIT
// cut_words.cpp: the words the in-game menu cuts short (cut_words.h).
#include "cut_words.h"

#include <cmath>
#include <map>
#include <set>
#include <string_view>
#include <utility>

#include "grace/view/page_view.h"
#include "grace/view/structure.h"
#include "widths.h"

namespace grace::dev {
view::StructureData published(const SpaceData& space) {
  view::StructureData data;
  data.topics = protocol::Json::object();
  for (const auto& [topic, body] : space.fixtures.items()) {
    data.topics[topic] = body.is_array() ? protocol::Json::object({{"rows", body}}) : body;  // a stream's rows (D262)
  }
  return data;
}

bool cut_words(const SpaceData& space, const CutRequest& request, CutResult& out, std::string& why) {
  out = {};
  Widths widths;
  if (!widths.load(request.fonts, request.plain, why)) {
    return false;
  }
  const float scale = request.height / 1080.0f * static_cast<float>(request.ui_scale);
  std::map<std::string, std::set<std::string>> known;  // each page's texts met, cut or whole
  std::map<std::string, std::map<std::string, std::size_t>> cut;
  const auto visit = [&](view::PageView& view, const std::vector<view::PageView::Element>&, std::string_view where) {
    view::DisplayList list;
    view.layout(view::Viewport{request.width, request.height, scale}, widths.fonts(), list);
    const std::string page(where.substr(where.find(' ') + 1));
    for (const view::Item& item : list.items) {
      if (item.shape != view::Shape::text) {
        continue;
      }
      const std::string words = list.text.substr(item.text_first, item.text_size);
      known[page].insert(words);
      if (item.text_width <= 0) {
        continue;
      }
      const auto [at, fresh] = cut[page].emplace(words, out.cut.size());
      if (fresh) {
        out.cut.push_back(CutWords{page, words, item.text_width, item.rect.w});
      } else if (item.rect.w < out.cut[at->second].room) {
        out.cut[at->second].room = item.rect.w;
        out.cut[at->second].width = item.text_width;
      }
    }
  };
  const view::StructureData data = published(space);
  std::string dump;
  if (!view::structure_dump(space.pages, space.settings, request.increment, dump, why, visit, &data)) {
    why = space.origin + ": " + why;
    return false;
  }
  for (const auto& [page, texts] : known) {
    out.texts += texts.size();
  }
  return true;
}

std::string cut_words_text(const SpaceData& space, const CutRequest& request, const CutResult& result) {
  std::string out;
  for (const CutWords& c : result.cut) {
    out += c.where + "\t" + std::to_string(static_cast<int>(std::lround(c.room))) + "/" +
           std::to_string(static_cast<int>(std::lround(c.width))) + "\t" + c.words + "\n";
  }
  out += "# " + space.id + " at " + std::to_string(static_cast<int>(request.width)) + "x" +
         std::to_string(static_cast<int>(request.height)) + ", ui.scale " + std::to_string(request.ui_scale).substr(0, 4) +
         (request.plain ? ", Plain text" : "") + ": " + std::to_string(result.cut.size()) + " of " +
         std::to_string(result.texts) + " texts cut short\n";
  return out;
}

}  // namespace grace::dev
