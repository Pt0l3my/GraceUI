// SPDX-License-Identifier: MIT
// widths.cpp: GraceUI's faces by their widths alone (widths.h).
#include "widths.h"

#include <algorithm>
#include <cstdint>
#include <fstream>
#include <iterator>

#include "grace/abi/font_check.h"
#include "grace/tokens.h"

namespace grace::dev {
namespace {

constexpr float kBake = 100;  // the widths are kept at 100 px a line and scaled, as the menu scales its nearest bake

}  // namespace

bool Widths::load(const std::filesystem::path& folder, bool plain, std::string& why) {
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

}  // namespace grace::dev
