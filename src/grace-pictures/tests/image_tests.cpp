// SPDX-License-Identifier: MIT
// image_tests.cpp: a readback's rows, the thumbnail and its file, the JPEG, and the capture pass's arithmetic, held to
// grace-view's HDR maths, which it undoes (proposal 0021 §3.2, D369).
#include <doctest/doctest.h>

#include <cmath>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "grace/pictures/image.h"
#include "grace/view/hdr.h"

namespace pic = grace::pictures;
using pic::Image;
using pic::Rgb;
using pic::Source;

namespace {

Image filled(std::uint32_t w, std::uint32_t h, std::uint8_t r, std::uint8_t g, std::uint8_t b) {
  Image out;
  out.width = w;
  out.height = h;
  out.rgb.resize(std::size_t{w} * h * 3);
  for (std::size_t i = 0; i < out.rgb.size(); i += 3) {
    out.rgb[i] = r;
    out.rgb[i + 1] = g;
    out.rgb[i + 2] = b;
  }
  return out;
}

const std::uint8_t* at(const Image& image, std::uint32_t x, std::uint32_t y) {
  return image.rgb.data() + (std::size_t{y} * image.width + x) * 3;
}

}  // namespace

TEST_CASE("a readback's rows become RGB, its padding and alpha let go of") {
  const std::uint32_t w = 3;
  const std::size_t pitch = 256;  // Direct3D 12's row alignment
  std::vector<std::uint8_t> rows(pitch * 2, 0xEE);
  for (std::uint32_t y = 0; y < 2; ++y) {
    for (std::uint32_t x = 0; x < w; ++x) {
      std::uint8_t* px = rows.data() + y * pitch + x * 4;
      px[0] = static_cast<std::uint8_t>(10 * x);
      px[1] = static_cast<std::uint8_t>(100 + y);
      px[2] = 7;
      px[3] = 255;
    }
  }
  const Image image = pic::from_rgba_rows(rows.data(), pitch, w, 2);
  REQUIRE(image.rgb.size() == 18);
  CHECK(at(image, 2, 1)[0] == 20);
  CHECK(at(image, 2, 1)[1] == 101);
  CHECK(at(image, 2, 1)[2] == 7);
}

TEST_CASE("a thumbnail is the picture's square middle at 96 by 96") {
  // 512 by 288: a red band on each side outside the middle square, blue inside.
  Image picture = filled(512, 288, 0, 0, 255);
  for (std::uint32_t y = 0; y < 288; ++y) {
    for (std::uint32_t x = 0; x < 112; ++x) {
      auto* l = picture.rgb.data() + (std::size_t{y} * 512 + x) * 3;
      auto* r = picture.rgb.data() + (std::size_t{y} * 512 + 511 - x) * 3;
      l[0] = r[0] = 255;
      l[2] = r[2] = 0;
    }
  }
  const Image thumb = pic::thumbnail(picture);
  REQUIRE(thumb.width == 96);
  REQUIRE(thumb.height == 96);
  for (const auto& [x, y] : {std::pair{0u, 0u}, std::pair{95u, 95u}, std::pair{48u, 10u}}) {
    CAPTURE(x);
    CHECK(at(thumb, x, y)[0] == 0);
    CHECK(at(thumb, x, y)[2] == 255);
  }
}

TEST_CASE("a thumbnail averages in linear light") {
  // A checkerboard of black and white at full size: a mid grey in linear light, sRGB 188, not 128.
  Image picture = filled(192, 192, 0, 0, 0);
  for (std::uint32_t y = 0; y < 192; ++y) {
    for (std::uint32_t x = (y & 1); x < 192; x += 2) {
      auto* px = picture.rgb.data() + (std::size_t{y} * 192 + x) * 3;
      px[0] = px[1] = px[2] = 255;
    }
  }
  const Image thumb = pic::thumbnail(picture);
  CHECK(at(thumb, 40, 40)[0] == doctest::Approx(188).epsilon(0.01));
  CHECK(pic::thumbnail(Image{}).width == 0);
}

TEST_CASE("a small picture's thumbnail is enlarged, never empty") {
  const Image thumb = pic::thumbnail(filled(20, 30, 9, 99, 199));
  REQUIRE(thumb.width == 96);
  CHECK(at(thumb, 95, 95)[1] == 99);
}

TEST_CASE("a thumbnail's file is written and read back, and a damaged one is refused") {
  Image thumb = filled(96, 96, 1, 2, 3);
  thumb.rgb[500] = 77;
  const auto file = pic::encode_thumb(thumb);
  REQUIRE(file.size() == pic::kThumbFile);
  CHECK(file[0] == 'G');
  CHECK(file[3] == 'B');
  Image back;
  REQUIRE(pic::decode_thumb(file.data(), file.size(), back));
  CHECK(back.rgb == thumb.rgb);
  auto damaged = file;
  damaged[pic::kThumbHeader + 1000] ^= 1;
  CHECK_FALSE(pic::decode_thumb(damaged.data(), damaged.size(), back));
  CHECK(back.rgb.empty());
  auto marked = file;
  marked[1] = 'X';
  CHECK_FALSE(pic::decode_thumb(marked.data(), marked.size(), back));
  auto versioned = file;
  versioned[4] = 2;
  CHECK_FALSE(pic::decode_thumb(versioned.data(), versioned.size(), back));
  CHECK_FALSE(pic::decode_thumb(file.data(), file.size() - 1, back));
  CHECK_FALSE(pic::decode_thumb(nullptr, 0, back));
  CHECK(pic::encode_thumb(filled(95, 96, 0, 0, 0)).empty());
}

TEST_CASE("a picture kept for a panel is written and read back whole, and a damaged one is refused (D434)") {
  Image picture = filled(512, 288, 1, 2, 3);
  picture.rgb[7000] = 77;
  const auto file = pic::encode_panel(picture);
  REQUIRE(file.size() == pic::kThumbHeader + 512u * 288 * 3);
  CHECK(std::string(file.begin(), file.begin() + 4) == "GUPP");
  Image back;
  REQUIRE(pic::decode_panel(file.data(), file.size(), back));
  CHECK(back.width == 512);
  CHECK(back.height == 288);
  CHECK(back.rgb == picture.rgb);
  const auto refused = [&](std::size_t at, std::uint8_t value) {
    auto damaged = file;
    damaged[at] = value;
    const bool read = pic::decode_panel(damaged.data(), damaged.size(), back);
    return !read && back.rgb.empty();
  };
  CHECK(refused(3, 'B'));           // a thumbnail's mark
  CHECK(refused(4, 2));             // another version
  CHECK(refused(6, 255));           // other sides than its pixels
  CHECK(refused(9, 255));           // a side past the largest
  CHECK(refused(9000, 9));          // its pixels
  CHECK_FALSE(pic::decode_panel(file.data(), file.size() - 1, back));
  CHECK_FALSE(pic::decode_panel(file.data(), pic::kThumbHeader, back));
  CHECK_FALSE(pic::decode_panel(nullptr, 0, back));
  CHECK(pic::encode_panel(filled(513, 1, 0, 0, 0)).empty());
  CHECK(pic::encode_panel(Image{}).empty());
  const auto thumb = pic::encode_thumb(filled(96, 96, 1, 2, 3));
  CHECK_FALSE(pic::decode_panel(thumb.data(), thumb.size(), back));
}

TEST_CASE("a picture scaled whole keeps its shape, and one small enough stays as it is (D434)") {
  const Image wide = filled(512, 256, 10, 200, 90);
  const Image half = pic::scaled(wide, 300);
  CHECK(half.width == 300);
  CHECK(half.height == 150);
  CHECK(half.rgb.size() == 300u * 150 * 3);
  CHECK(at(half, 299, 149)[1] == 200);
  CHECK(pic::scaled(wide, 512).rgb == wide.rgb);
  CHECK(pic::scaled(wide, 2000).width == 512);  // never enlarged
  CHECK(pic::scaled(Image{}, 300).rgb.empty());
  CHECK(pic::scaled(wide, 0).rgb.empty());
  const auto texture = pic::to_rgba(filled(3, 2, 1, 2, 3));
  REQUIRE(texture.size() == 24);
  CHECK(texture[20] == 1);
  CHECK(texture[22] == 3);
  CHECK(texture[23] == 255);
  CHECK(pic::to_rgba(Image{}).empty());
}

TEST_CASE("a picture's JPEG is a JPEG") {
  const Image picture = filled(512, 288, 200, 120, 40);
  const auto jpeg = pic::encode_jpeg(picture);
  REQUIRE(jpeg.size() > 100);
  CHECK(jpeg.size() < 512 * 288 * 3 / 10);  // a flat picture compresses well
  CHECK(jpeg[0] == 0xFF);
  CHECK(jpeg[1] == 0xD8);  // start of image
  CHECK(jpeg[jpeg.size() - 2] == 0xFF);
  CHECK(jpeg[jpeg.size() - 1] == 0xD9);  // end of image
  CHECK(pic::encode_jpeg(Image{}).empty());
  CHECK(pic::encode_jpeg(picture, 0).empty());
}

TEST_CASE("sRGB's decode and encode are each other's inverse") {
  for (int i = 0; i <= 255; ++i) {
    const float c = static_cast<float>(i) / 255.0f;
    CHECK(pic::linear_to_srgb(pic::srgb_to_linear(c)) == doctest::Approx(c).epsilon(1e-4));
    CHECK(pic::srgb_to_linear(c) == doctest::Approx(grace::view::srgb_to_linear(c)).epsilon(1e-5));
  }
}

TEST_CASE("PQ's decode undoes the composite's encode") {
  for (const float nits : {0.0f, 1.0f, 80.0f, 203.0f, 1000.0f, 4000.0f, 10000.0f}) {
    CAPTURE(nits);
    CHECK(pic::pq_to_nits(grace::view::pq_encode(nits)) == doctest::Approx(nits).epsilon(1e-3));
  }
}

TEST_CASE("an SDR frame comes back as it was, below the roll") {
  for (const float c : {0.0f, 0.2f, 0.5f, 0.85f}) {
    const Rgb lin = pic::decoded({c, c, c}, Source::srgb, pic::source_factor(Source::srgb, 203.0f));
    const Rgb out = pic::picture_of(lin);
    CHECK(out.r == doctest::Approx(c).epsilon(1e-4));
  }
  // White is rolled a little: 1.0 becomes 0.8 + 0.2 x (1 - e^-1).
  const Rgb white = pic::picture_of(pic::decoded({1, 1, 1}, Source::srgb, 1.0f));
  CHECK(white.r < 1.0f);
  CHECK(white.r > 0.95f);
}

TEST_CASE("GraceUI's own HDR composite, captured, is its sRGB again") {
  // A grey the composite writes at paper white, in each HDR path, comes back to the grey it started as.
  for (const auto path : {grace::view::HdrPath::scrgb, grace::view::HdrPath::hdr10}) {
    grace::view::HdrChoice choice;
    choice.path = path;
    choice.paper_white = 203.0f;
    const grace::view::Texel written = grace::view::composite({0.5f, 0.5f, 0.5f, 1.0f}, choice);
    const Source source = path == grace::view::HdrPath::scrgb ? Source::scrgb : Source::hdr10;
    const Rgb lin = pic::decoded({written.r, written.g, written.b}, source, pic::source_factor(source, 203.0f));
    const Rgb out = pic::picture_of(lin);
    CAPTURE(static_cast<int>(path));
    CHECK(out.r == doctest::Approx(0.5f).epsilon(2e-3));
    CHECK(out.g == doctest::Approx(0.5f).epsilon(2e-3));
    CHECK(out.b == doctest::Approx(0.5f).epsilon(2e-3));
  }
}

TEST_CASE("a highlight brighter than paper white is rolled below 1, its hue kept") {
  const Rgb out = pic::picture_of({4.0f, 2.0f, 1.0f});
  CHECK(out.r < 1.0f);
  CHECK(out.r > out.g);
  CHECK(out.g > out.b);
  const float lr = pic::srgb_to_linear(out.r);
  const float lg = pic::srgb_to_linear(out.g);
  CHECK(lr / lg == doctest::Approx(2.0f).epsilon(1e-3));
  const Rgb black = pic::picture_of({0, 0, 0});
  CHECK(black.r == 0.0f);
}

TEST_CASE("the pass reads at most 16 texels a side, spread over what each pixel covers") {
  auto s = pic::span_of(0, 1920, 512);
  CHECK(s.first == 0);
  CHECK(s.last == 3);
  CHECK(s.taps == 3);
  s = pic::span_of(511, 1920, 512);
  CHECK(s.last == 1920);
  s = pic::span_of(10, 16384, 512);  // 32 texels a pixel: 16 read, every other one
  CHECK(s.last - s.first == 32);
  CHECK(s.taps == 16);
  CHECK(pic::tap_of(s, 0) == s.first);
  CHECK(pic::tap_of(s, 15) == s.first + 30);
  s = pic::span_of(5, 400, 400);  // one to one
  CHECK(s.first == 5);
  CHECK(s.taps == 1);
}

TEST_CASE("the capture's HLSL is the arithmetic above") {
  const std::string hlsl(pic::kCaptureHlsl, pic::kCaptureHlslLength);
  CHECK(hlsl.find("float4 ps_main") != std::string::npos);
  CHECK(hlsl.find("float4 vs_main") != std::string::npos);
  CHECK(hlsl.find("1.6604910") != std::string::npos);  // BT.2020 to BT.709
  CHECK(hlsl.find("16u") != std::string::npos);        // at most 16 taps a side
  CHECK(hlsl.find("0.8 + 0.2") != std::string::npos);  // the roll from 0.8
}

TEST_CASE("the menu's batch: 210 cells of 96 pixels in 2048 by 1024, filled row by row (G47)") {
  CHECK(pic::kBatchColumns == 21);
  CHECK(pic::kBatchRows == 10);
  CHECK(pic::kBatchCells == 210);
  std::vector<std::uint8_t> batch = pic::empty_batch();
  REQUIRE(batch.size() == std::size_t{2048} * 1024 * 4);
  pic::Image thumb;
  thumb.width = pic::kThumbSide;
  thumb.height = pic::kThumbSide;
  thumb.rgb.assign(std::size_t{96} * 96 * 3, 0);
  for (std::size_t i = 0; i < thumb.rgb.size(); i += 3) {
    thumb.rgb[i] = 200;  // a red of our own
    thumb.rgb[i + 1] = 30;
    thumb.rgb[i + 2] = 60;
  }
  REQUIRE(pic::put_cell(batch, 22, thumb));  // the second row's second cell
  const auto at = [&](std::size_t x, std::size_t y) { return batch.data() + (y * 2048 + x) * 4; };
  CHECK(at(96, 96)[0] == 200);
  CHECK(at(96, 96)[3] == 255);
  CHECK(at(191, 191)[2] == 60);
  CHECK(at(95, 96)[3] == 0);   // its neighbour on the left, clear
  CHECK(at(192, 96)[3] == 0);  // and on the right
  CHECK(at(96, 192)[3] == 0);  // and below
  CHECK(pic::put_cell(batch, 209, thumb));  // the last
  CHECK(at(20 * 96 + 95, 9 * 96 + 95)[0] == 200);
  CHECK(at(2047, 0)[3] == 0);  // the 32 columns past the 21st cell, never written
  CHECK_FALSE(pic::put_cell(batch, 210, thumb));
  pic::Image small = thumb;
  small.width = 48;
  CHECK_FALSE(pic::put_cell(batch, 0, small));
  std::vector<std::uint8_t> wrong(16);
  CHECK_FALSE(pic::put_cell(wrong, 0, thumb));
  const pic::CellUv uv = pic::cell_uv(22);
  CHECK(uv.u * 2048 == doctest::Approx(96.5f));
  CHECK(uv.v * 1024 == doctest::Approx(96.5f));
  CHECK(uv.w * 2048 == doctest::Approx(95.0f));
  CHECK(uv.h * 1024 == doctest::Approx(95.0f));
  CHECK(pic::cell_uv(210).w == 0.0f);
}
