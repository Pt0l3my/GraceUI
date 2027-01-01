// SPDX-License-Identifier: MIT
// depth.cpp: the game's depth pictures, heard of by its own calls (D552; depth.h).
#include "grace/draw/depth.h"

#include <algorithm>
#include <cstdarg>
#include <cstdio>

namespace grace::draw {
namespace {

constexpr std::uint32_t kAliveFrames = 8;  // a list recorded and not handed in for so many frames is given up

// A name's place among the sieve's 512 bits: the low bits, which an allocator lines up, are left out.
std::uint64_t sieve_place(DepthName name) noexcept { return ((name >> 6) ^ (name >> 15) ^ (name >> 24)) & 511; }

// A line being written: what does not fit is left off, and the line always ends.
class Line {
 public:
  Line(char* out, std::size_t size) noexcept : out_(out), size_(size) {
    if (size_ != 0) {
      out_[0] = '\0';
    }
  }
#if defined(__GNUC__)
  __attribute__((format(printf, 2, 3)))
#endif
  void
  add(const char* format, ...) noexcept {
    if (length_ + 1 >= size_) {
      return;
    }
    std::va_list args;
    va_start(args, format);
    const int wrote = std::vsnprintf(out_ + length_, size_ - length_, format, args);
    va_end(args);
    if (wrote > 0) {
      length_ = std::min(length_ + static_cast<std::size_t>(wrote), size_ - 1);
    }
  }
  std::size_t length() const noexcept { return length_; }

 private:
  char* out_;
  std::size_t size_;
  std::size_t length_ = 0;
};

struct Named {
  std::uint32_t value;
  const char* words;
};

// Direct3D's names for the formats a depth picture has (DXGI_FORMAT), in our spelling.
constexpr Named kFormats[] = {{19, "R32G8X24 typeless"}, {20, "D32 S8X24"}, {21, "R32 X8X24 typeless"},
                              {39, "R32 typeless"},      {40, "D32"},       {41, "R32"},
                              {44, "R24G8 typeless"},    {45, "D24 S8"},    {46, "R24 X8 typeless"},
                              {53, "R16 typeless"},      {55, "D16"},       {56, "R16"}};

// The states, each a bit of D3D12_RESOURCE_STATES.
constexpr Named kStates[] = {{0x4, "render target"},   {0x8, "unordered"},    {kDepthWrite, "write"},
                             {kDepthRead, "depth read"}, {0x40, "shader read"}, {0x80, "pixel read"},
                             {0x400, "copy to"},       {0x800, "copy from"},  {0x1000, "resolve to"},
                             {0x2000, "resolve from"}};

void add_state(Line& line, std::uint32_t state) noexcept {
  if (state == kStateUnknown) {
    line.add("unknown");
    return;
  }
  if (state == 0) {
    line.add("common");
    return;
  }
  const char* between = "";
  std::uint32_t rest = state;
  for (const Named& named : kStates) {
    if ((state & named.value) != 0) {
      line.add("%s%s", between, named.words);
      between = "+";
      rest &= ~named.value;
    }
  }
  if (rest != 0) {
    line.add("%s0x%x", between, rest);
  }
}

void add_change(Line& line, const DepthChange& change) noexcept {
  add_state(line, change.before);
  line.add(" > ");
  add_state(line, change.after);
  if (change.part != kWholePicture) {
    line.add(" (part %u)", change.part);
  }
  if (change.begins) {
    line.add(" (begun)");
  }
}

unsigned long long number(std::uint64_t n) noexcept { return n; }

}  // namespace

bool DepthWatch::has(DepthName picture) const noexcept {
  const std::uint64_t place = sieve_place(picture);
  return (sieve_[place / 64].load(std::memory_order_acquire) >> (place % 64) & 1) != 0 && find(picture) >= 0;
}

int DepthWatch::find(DepthName picture) const noexcept {
  if (picture == 0) {
    return -1;
  }
  const auto at = std::find_if(names_.begin(), names_.end(), [picture](const std::atomic<DepthName>& name) {
    return name.load(std::memory_order_acquire) == picture;
  });
  return at != names_.end() ? static_cast<int>(at - names_.begin()) : -1;
}

int DepthWatch::keep(DepthName picture, const DepthLike& like) noexcept {
  if (picture == 0) {
    return -1;
  }
  int at = find(picture);
  if (at >= 0) {
    DepthPicture& known = told_.pictures[static_cast<std::size_t>(at)];
    if (!(known.like == like)) {
      known = {};  // the old one is gone, and this one was made where it had been
      known.like = like;
    }
    return at;
  }
  if (told_.count < DepthTold::kPictures) {
    at = told_.count++;
  } else {  // the place of one that is gone, if any is
    const auto gone = std::find_if(told_.pictures.begin(), told_.pictures.end(),
                                   [](const DepthPicture& p) { return p.gone; });
    if (gone == told_.pictures.end()) {
      ++told_.not_kept;
      return -1;
    }
    at = static_cast<int>(gone - told_.pictures.begin());
  }
  told_.pictures[static_cast<std::size_t>(at)] = {};
  told_.pictures[static_cast<std::size_t>(at)].like = like;
  names_[static_cast<std::size_t>(at)].store(picture, std::memory_order_release);
  const std::uint64_t place = sieve_place(picture);
  sieve_[place / 64].fetch_or(std::uint64_t{1} << (place % 64), std::memory_order_release);
  return at;
}

void DepthWatch::viewed(DepthName picture, const DepthLike& like, std::uint32_t view_format,
                        bool read_only) noexcept {
  const int at = keep(picture, like);
  if (at < 0) {
    return;
  }
  DepthPicture& kept = told_.pictures[static_cast<std::size_t>(at)];
  ++kept.views;
  kept.read_only_views += read_only ? 1 : 0;
  kept.view_format = view_format;
}

void DepthWatch::changed(DepthName list, DepthName picture, const DepthLike& like,
                         const DepthChange& change) noexcept {
  if ((like.flags & kMayBeDepth) == 0) {
    if (const int old = find(picture); old >= 0) {
      names_[static_cast<std::size_t>(old)].store(0, std::memory_order_release);
      told_.pictures[static_cast<std::size_t>(old)].gone = true;
    }
    return;
  }
  const int at = keep(picture, like);
  if (at < 0) {
    return;
  }
  if (waiting_count_ == kWaiting) {
    ++told_.lost;
    return;
  }
  waiting_[static_cast<std::size_t>(waiting_count_++)] = {list, static_cast<std::uint8_t>(at), change, told_.frames};
}

void DepthWatch::aliased(DepthName before, DepthName after) noexcept {
  for (const DepthName side : {before, after}) {
    if (const int at = find(side); at >= 0) {
      ++told_.pictures[static_cast<std::size_t>(at)].shared;
    }
  }
}

void DepthWatch::done(const Waiting& waiting, std::uint8_t list) noexcept {
  DepthPicture& picture = told_.pictures[waiting.picture];
  const DepthChange& change = waiting.change;
  ++picture.changes;
  if (!picture.touched) {
    picture.touched = true;
    ++picture.frames;
  }
  const auto kind = std::find_if(picture.kinds.begin(), picture.kinds.end(), [&change](const DepthPicture::Kind& k) {
    return k.count == 0 || k.change == change;
  });
  if (kind != picture.kinds.end()) {
    kind->change = change;
    ++kind->count;
  } else {
    ++picture.more;
  }
  // The stencil's own changes leave the depth as it was, and another mip's or layer's the first one's; and a split change
  // is made by its second half.
  picture.in_parts = picture.in_parts || (change.part != kWholePicture && (picture.like.layers > 1 || picture.like.mips > 1));
  const bool first = change.part == kWholePicture || change.part == 0;
  if (first && !change.begins) {
    picture.broken += picture.state != kStateUnknown && picture.state != change.before ? 1 : 0;
    picture.state = change.after;
  }
  if (step_count_ < DepthTold::kSteps) {
    steps_[static_cast<std::size_t>(step_count_++)] = {waiting.picture, list, change};
  } else {
    ++steps_left_out_;
  }
}

void DepthWatch::submitted(std::span<const DepthName> lists) noexcept {
  for (const DepthName list : lists) {
    if (waiting_count_ == 0) {
      return;
    }
    int kept = 0;
    bool any = false;
    for (int i = 0; i < waiting_count_; ++i) {
      const Waiting& waiting = waiting_[static_cast<std::size_t>(i)];
      if (waiting.list == list) {
        done(waiting, static_cast<std::uint8_t>(std::min(lists_, 255u)));
        any = true;
      } else {
        waiting_[static_cast<std::size_t>(kept++)] = waiting;
      }
    }
    waiting_count_ = kept;
    lists_ += any ? 1 : 0;
  }
}

void DepthWatch::presented() noexcept {
  ++told_.frames;
  for (int i = 0; i < told_.count; ++i) {
    DepthPicture& picture = told_.pictures[static_cast<std::size_t>(i)];
    if (picture.touched) {
      const auto end = std::find_if(picture.ends.begin(), picture.ends.end(), [&picture](const DepthPicture::End& e) {
        return e.frames == 0 || e.state == picture.state;
      });
      if (end != picture.ends.end()) {
        end->state = picture.state;
        ++end->frames;
      }
      picture.touched = false;
    }
  }
  if (step_count_ != 0) {
    told_.steps = steps_;
    told_.step_count = step_count_;
    told_.steps_left_out = steps_left_out_;
    told_.lists = lists_;
  }
  step_count_ = 0;
  steps_left_out_ = 0;
  lists_ = 0;
  // A list recorded and thrown away is never handed in: its changes wait for nothing.
  int kept = 0;
  for (int i = 0; i < waiting_count_; ++i) {
    if (told_.frames - waiting_[static_cast<std::size_t>(i)].frame <= kAliveFrames) {
      waiting_[static_cast<std::size_t>(kept++)] = waiting_[static_cast<std::size_t>(i)];
    } else {
      ++told_.lost;
    }
  }
  waiting_count_ = kept;
}

void DepthWatch::clear() noexcept {
  for (std::atomic<DepthName>& name : names_) {
    name.store(0, std::memory_order_release);
  }
  for (std::atomic<std::uint64_t>& bits : sieve_) {
    bits.store(0, std::memory_order_release);
  }
  for (DepthPicture& picture : told_.pictures) {
    picture = {};
  }
  told_.count = told_.step_count = 0;
  told_.not_kept = told_.frames = told_.lost = 0;
  told_.steps_left_out = told_.lists = 0;
  waiting_count_ = step_count_ = 0;
  steps_left_out_ = lists_ = 0;
}

// ---- In words.

std::size_t depth_state_words(std::uint32_t state, char* out, std::size_t size) noexcept {
  Line line(out, size);
  add_state(line, state);
  return line.length();
}

std::size_t depth_picture_words(const DepthTold& told, int picture, char* out, std::size_t size) noexcept {
  Line line(out, size);
  if (picture < 0 || picture >= told.count) {
    return 0;
  }
  const DepthPicture& p = told.pictures[static_cast<std::size_t>(picture)];
  line.add("%d: %llux%u", picture + 1, number(p.like.width), p.like.height);
  const auto add_format = [&line](std::uint32_t format) {
    const auto named = std::find_if(std::begin(kFormats), std::end(kFormats),
                                    [format](const Named& f) { return f.value == format; });
    if (named != std::end(kFormats)) {
      line.add("%s", named->words);
    } else {
      line.add("format %u", format);
    }
  };
  line.add(", ");
  add_format(p.like.format);
  if (p.like.samples > 1) {
    line.add(", %u samples", p.like.samples);
  }
  if (p.like.layers > 1) {
    line.add(", %u layers", p.like.layers);
  }
  if (p.like.mips > 1) {
    line.add(", %u mips", p.like.mips);
  }
  constexpr std::uint32_t kNoShader = 0x8;  // D3D12_RESOURCE_FLAG_DENY_SHADER_RESOURCE
  line.add("%s", (p.like.flags & kNoShader) != 0 ? ", no shader may read it" : ", a shader may read it");
  if (p.views == 0) {
    line.add("; made before GraceUI listened");
  } else {
    line.add("; %u view%s as ", p.views, p.views == 1 ? "" : "s");
    add_format(p.view_format != 0 ? p.view_format : p.like.format);
    if (p.read_only_views != 0) {
      line.add(", %u for reading alone", p.read_only_views);
    }
  }
  if (p.gone) {
    line.add("; gone since, its memory another picture's");
  }
  return line.length();
}

std::size_t depth_use_words(const DepthTold& told, int picture, char* out, std::size_t size) noexcept {
  Line line(out, size);
  if (picture < 0 || picture >= told.count) {
    return 0;
  }
  const DepthPicture& p = told.pictures[static_cast<std::size_t>(picture)];
  if (p.changes == 0) {
    line.add("%d: never changed from one use to another in %llu frames", picture + 1, number(told.frames));
  } else {
    line.add("%d: changed in %llu of %llu frames, %llu times: ", picture + 1, number(p.frames), number(told.frames),
             number(p.changes));
    const char* between = "";
    for (const DepthPicture::Kind& kind : p.kinds) {
      if (kind.count != 0) {
        line.add("%s%llu ", between, number(kind.count));
        add_change(line, kind.change);
        between = ", ";
      }
    }
    if (p.more != 0) {
      line.add(", %llu of other kinds", number(p.more));
    }
    line.add(p.in_parts ? "; a frame leaves its first part in " : "; a frame leaves it in ");
    between = "";
    for (const DepthPicture::End& end : p.ends) {
      if (end.frames != 0) {
        line.add("%s", between);
        add_state(line, end.state);
        line.add(" (%llu)", number(end.frames));
        between = ", ";
      }
    }
    if (p.broken != 0 && !p.in_parts) {
      line.add("; %llu did not follow on", number(p.broken));
    }
  }
  if (p.shared != 0) {
    line.add("; its memory changed hands %llu times", number(p.shared));
  }
  return line.length();
}

std::size_t depth_order_words(const DepthTold& told, char* out, std::size_t size) noexcept {
  Line line(out, size);
  if (told.step_count == 0) {
    return 0;
  }
  line.add("one frame in order, %u list%s: ", told.lists, told.lists == 1 ? "" : "s");
  const char* between = "";
  for (int i = 0; i < told.step_count; ++i) {
    const DepthStep& step = told.steps[static_cast<std::size_t>(i)];
    line.add("%s[%u] %u ", between, step.list, step.picture + 1u);
    add_change(line, step.change);
    between = ", ";
  }
  if (told.steps_left_out != 0) {
    line.add(", and %u more", told.steps_left_out);
  }
  return line.length();
}

}  // namespace grace::draw
