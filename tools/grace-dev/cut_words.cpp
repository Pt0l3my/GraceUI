// SPDX-License-Identifier: MIT
// cut_words.cpp: the words the in-game menu cuts short (cut_words.h).
#include "cut_words.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <fstream>
#include <iterator>
#include <map>
#include <set>
#include <string_view>
#include <utility>

#include "grace/abi/font_check.h"
#include "grace/tokens.h"
#include "grace/view/faces.h"
#include "grace/view/page_view.h"
#include "grace/view/structure.h"

namespace grace::dev {
namespace {

constexpr float kBake = 100;  // the widths are kept at 100 px a line and scaled, as the menu scales its nearest bake

// GraceUI's faces by their widths alone: a glyph's quad is a box of no matter, for only what is drawn is counted.
class Widths {
 public:
  bool load(const std::filesystem::path& folder, bool plain, std::string& why) {
    constexpr std::uint32_t kArrows[] = {0x2190, 0x2193, 0};
    std::vector<std::vector<unsigned char>> files(view::kMenuFiles);
    for (std::size_t i = 0; i < files.size(); ++i) {
      std::ifstream in(folder / std::string(view::kMenuFileNames[i]), std::ios::binary);
      files[i].assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    }
    std::array<float, view::kMenuFiles> ascents{};
    for (std::size_t i = 0; i < files.size(); ++i) {
      std::vector<abi::FaceWidth> widths =
          abi::face_widths(files[i].data(), files[i].size(), view::kMenuRanges, ascents[i]);
      if (widths.empty()) {
        why = "the fonts folder has no " + std::string(view::kMenuFileNames[i]) + ", or it is not a font";
        return false;
      }
      if (!view::has_arrows(static_cast<view::MenuFile>(i))) {
        const auto& mono = files[view::noto_mono];
        float ascent = 0;
        for (const abi::FaceWidth& w : abi::face_widths(mono.data(), mono.size(), kArrows, ascent)) {
          widths.push_back(w);
        }
      }
      std::sort(widths.begin(), widths.end(),
                [](const abi::FaceWidth& a, const abi::FaceWidth& b) { return a.code_point < b.code_point; });
      for (const abi::FaceWidth& w : widths) {
        if (!glyphs_[i].empty() && glyphs_[i].back().code_point == w.code_point) {
          continue;  // the file's own before the mono's
        }
        view::Glyph glyph;
        glyph.code_point = w.code_point;
        glyph.advance = w.advance * kBake;
        glyph.x1 = w.drawn ? glyph.advance : 0;
        glyph.y1 = kBake;
        glyphs_[i].push_back(glyph);
      }
      faces_[i] = view::Face{kBake, ascents[i] * kBake, (ascents[i] - 1) * kBake, 1, glyphs_[i]};
    }
    for (std::size_t role = 0; role < fonts_.by_role.size(); ++role) {
      const tokens::Type& type = tokens::kTypes[role];
      fonts_.by_role[role] = &faces_[plain && view::serif_role(type) ? view::plain_file(type) : view::menu_file(type)];
    }
    fonts_.generation = 1;
    return true;
  }
  const view::Fonts& fonts() const noexcept { return fonts_; }

 private:
  std::array<std::vector<view::Glyph>, view::kMenuFiles> glyphs_;
  std::array<view::Face, view::kMenuFiles> faces_{};
  view::Fonts fonts_;
};

}  // namespace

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
  view::StructureData data;
  data.topics = protocol::Json::object();
  for (const auto& [topic, body] : space.fixtures.items()) {
    data.topics[topic] = body.is_array() ? protocol::Json::object({{"rows", body}}) : body;  // a stream's rows (D262)
  }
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
