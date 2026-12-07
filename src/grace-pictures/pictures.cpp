// SPDX-License-Identifier: MIT
// pictures.cpp: a mod's pictures' checks, queue and store room (pictures.h; proposal 0021 §3, D369).
#include "grace/pictures/pictures.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace grace::pictures {
namespace {

bool key_char(char c) noexcept {
  return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-';
}

bool key_chars(std::string_view text) noexcept {
  return text.size() <= kKeyMax && std::all_of(text.begin(), text.end(), key_char);
}

// The names Windows keeps for a device, whatever follows a '.': a file "nul.jpg" would be the device.
bool device_name(std::string_view stem) noexcept {
  constexpr std::array<std::string_view, 4> kNames = {"con", "prn", "aux", "nul"};
  if (std::find(kNames.begin(), kNames.end(), stem) != kNames.end()) {
    return true;
  }
  return stem.size() == 4 && (stem.substr(0, 3) == "com" || stem.substr(0, 3) == "lpt") && stem[3] >= '0' &&
         stem[3] <= '9';
}

std::uint32_t round_to(float value, std::uint32_t limit) noexcept {
  const float clamped = std::clamp(value, 0.0f, static_cast<float>(limit));
  return std::min(limit, static_cast<std::uint32_t>(std::lround(clamped)));
}

}  // namespace

bool valid_key(std::string_view key) noexcept {
  if (key.empty() || !key_chars(key)) {
    return false;
  }
  return !device_name(key.substr(0, key.find('.')));
}

bool valid_prefix(std::string_view prefix) noexcept { return key_chars(prefix); }

bool valid_crop(const Crop& crop) noexcept {
  constexpr float kLeeway = 0.001f;
  for (const float v : {crop.x, crop.y, crop.w, crop.h}) {
    if (!std::isfinite(v)) {
      return false;
    }
  }
  return crop.x >= 0.0f && crop.y >= 0.0f && crop.w >= kCropMin && crop.h >= kCropMin &&
         crop.x + crop.w <= 1.0f + kLeeway && crop.y + crop.h <= 1.0f + kLeeway;
}

Rect crop_rect(const Crop& crop, std::uint32_t width, std::uint32_t height) noexcept {
  if (width == 0 || height == 0) {
    return {};
  }
  const auto axis = [](float start, float size, std::uint32_t pixels, std::uint32_t& at, std::uint32_t& length) {
    std::uint32_t from = round_to(start * static_cast<float>(pixels), pixels);
    std::uint32_t to = round_to((start + size) * static_cast<float>(pixels), pixels);
    if (from >= pixels) {
      from = pixels - 1;
    }
    to = std::max(to, from + 1);
    at = from;
    length = to - from;
  };
  Rect out;
  axis(crop.x, crop.w, width, out.x, out.w);
  axis(crop.y, crop.h, height, out.y, out.h);
  return out;
}

Size picture_size(std::uint32_t w, std::uint32_t h) noexcept {
  if (w == 0 || h == 0) {
    return {};
  }
  const std::uint32_t longer = std::max(w, h);
  if (longer <= kPictureSide) {
    return {w, h};
  }
  const auto scaled = [&](std::uint32_t side) {
    const std::uint64_t value = (static_cast<std::uint64_t>(side) * kPictureSide + longer / 2) / longer;
    return std::max<std::uint32_t>(1, static_cast<std::uint32_t>(value));
  };
  return {w == longer ? kPictureSide : scaled(w), h == longer ? kPictureSide : scaled(h)};
}

std::uint32_t Queue::count_of(std::uint64_t mod) const noexcept {
  const auto waiting = static_cast<std::uint32_t>(
      std::count_if(waiting_.begin(), waiting_.end(), [&](const Job& job) { return job.mod == mod; }));
  return waiting + (flight_.ticket != 0 && flight_.mod == mod ? 1u : 0u);
}

Ask Queue::ask(std::uint64_t mod, std::string_view key, const Crop* crop, std::uint64_t& ticket,
               std::uint32_t unread) {
  ticket = 0;
  if (!valid_key(key) || (crop != nullptr && !valid_crop(*crop))) {
    return Ask::refused;
  }
  if (count_of(mod) + unread >= kWaitingMax + 1) {
    return Ask::busy;
  }
  Job job;
  job.ticket = next_ticket_++;
  job.mod = mod;
  job.cropped = crop != nullptr;
  job.crop = crop != nullptr ? *crop : Crop{};
  job.key.assign(key);
  ticket = job.ticket;
  waiting_.push_back(std::move(job));
  return Ask::ok;
}

bool Queue::start(Job& out) {
  if (flight_.ticket != 0 || waiting_.empty()) {
    return false;
  }
  flight_ = std::move(waiting_.front());
  waiting_.pop_front();
  out = flight_;
  return true;
}

bool Queue::finish(std::uint64_t ticket) noexcept {
  if (ticket == 0 || flight_.ticket != ticket) {
    return false;
  }
  flight_ = Job{};
  return true;
}

std::vector<std::uint64_t> Queue::drop_prefix(std::uint64_t mod, std::string_view prefix) {
  std::vector<std::uint64_t> dropped;
  const auto matches = [&](const Job& job) {
    return job.mod == mod && std::string_view(job.key).substr(0, prefix.size()) == prefix;
  };
  for (const Job& job : waiting_) {
    if (matches(job)) {
      dropped.push_back(job.ticket);
    }
  }
  waiting_.erase(std::remove_if(waiting_.begin(), waiting_.end(), matches), waiting_.end());
  return dropped;
}

void Queue::drop_mod(std::uint64_t mod) {
  waiting_.erase(std::remove_if(waiting_.begin(), waiting_.end(), [&](const Job& job) { return job.mod == mod; }),
                 waiting_.end());
}

void Store::put(std::string_view key, std::uint64_t bytes) {
  const auto found = sizes_.find(key);
  if (found != sizes_.end()) {
    bytes_ -= found->second.bytes;
    found->second = Kept{bytes, ++stamped_};
  } else {
    sizes_.emplace(std::string(key), Kept{bytes, ++stamped_});
  }
  bytes_ += bytes;
}

std::vector<std::string> Store::forget(std::string_view prefix) {
  std::vector<std::string> gone;
  for (auto at = sizes_.lower_bound(prefix); at != sizes_.end() && at->first.compare(0, prefix.size(), prefix) == 0;) {
    bytes_ -= at->second.bytes;
    gone.push_back(at->first);
    at = sizes_.erase(at);
  }
  return gone;
}

bool Store::drop(std::string_view key) noexcept {
  const auto found = sizes_.find(key);
  if (found == sizes_.end()) {
    return false;
  }
  bytes_ -= found->second.bytes;
  sizes_.erase(found);
  return true;
}

bool Store::has(std::string_view key) const { return sizes_.find(key) != sizes_.end(); }

std::uint64_t Store::stamp(std::string_view key) const {
  const auto found = sizes_.find(key);
  return found == sizes_.end() ? 0 : found->second.stamp;
}

}  // namespace grace::pictures
