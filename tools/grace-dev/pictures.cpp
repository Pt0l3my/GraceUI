// pictures.cpp: grace-dev's pictures (D370). See pictures.h.
#include "pictures.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <iterator>
#include <system_error>

#include "grace/pictures/image.h"
#include "grace/serve/pictures.h"

namespace grace::dev {

namespace {

std::uint32_t fnv1a(std::string_view text) {
  std::uint32_t h = 2166136261u;
  for (const char ch : text) {
    h = (h ^ static_cast<std::uint8_t>(ch)) * 16777619u;
  }
  return h;
}

std::uint8_t channel(double v) { return static_cast<std::uint8_t>(std::clamp(std::lround(v), 0L, 255L)); }

}  // namespace

std::string demo_picture(std::string_view key) {
  constexpr unsigned kWidth = 256;
  constexpr unsigned kHeight = 192;
  const std::uint32_t h = fnv1a(key);
  const double lamp_x = 0.2 + 0.6 * static_cast<double>(h & 0xFFu) / 255.0;
  const double lamp_y = 0.30 + 0.25 * static_cast<double>((h >> 8) & 0xFFu) / 255.0;
  const double warmth = static_cast<double>((h >> 16) & 0xFFu) / 255.0;
  constexpr double kHorizon = 0.62;
  pictures::Image picture;
  picture.width = kWidth;
  picture.height = kHeight;
  picture.rgb.resize(static_cast<std::size_t>(kWidth) * kHeight * 3);
  for (unsigned y = 0; y < kHeight; ++y) {
    for (unsigned x = 0; x < kWidth; ++x) {
      const double u = (x + 0.5) / kWidth;
      const double v = (y + 0.5) / kHeight;
      double r = 0;
      double g = 0;
      double b = 0;
      if (v < kHorizon) {  // the dusk sky, violet at the top to a warm band at the horizon
        const double t = v / kHorizon;
        r = 40 + 120 * t * t;
        g = 30 + 60 * t * t;
        b = 70 + 40 * t;
      } else {  // the sea, darker away from the shore, the lamp's light lying across it
        const double t = (v - kHorizon) / (1 - kHorizon);
        r = 18 + 10 * t;
        g = 30 + 14 * t;
        b = 52 + 20 * t;
        const double streak = std::exp(-std::pow((u - lamp_x) / 0.03, 2)) * (1 - t) * 0.8;
        r += 200 * streak;
        g += (140 + 50 * warmth) * streak;
        b += 60 * streak;
      }
      const double dx = (u - lamp_x) * (static_cast<double>(kWidth) / kHeight);
      const double dy = v - lamp_y;
      const double glow = std::exp(-(dx * dx + dy * dy) / 0.004);
      r += 255 * glow;
      g += (170 + 60 * warmth) * glow;
      b += (70 + 30 * warmth) * glow;
      const std::size_t at = (static_cast<std::size_t>(y) * kWidth + x) * 3;
      picture.rgb[at] = channel(r);
      picture.rgb[at + 1] = channel(g);
      picture.rgb[at + 2] = channel(b);
    }
  }
  const std::vector<std::uint8_t> jpeg = pictures::encode_jpeg(picture);
  return std::string(jpeg.begin(), jpeg.end());
}

std::string folder_picture(const std::filesystem::path& folder, std::string_view key) {
  if (!serve::picture_key(key)) {
    return {};
  }
  const std::filesystem::path file = folder / "pictures" / (std::string(key) + ".jpg");
  std::error_code error;
  const std::uintmax_t size = std::filesystem::file_size(file, error);
  if (error || size == 0 || size > serve::kMaxPictureBytes) {
    return {};
  }
  std::ifstream in(file, std::ios::binary);
  std::string bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  return bytes.size() == size ? bytes : std::string();
}

}  // namespace grace::dev
