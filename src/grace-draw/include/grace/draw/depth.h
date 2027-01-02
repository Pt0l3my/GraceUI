// SPDX-License-Identifier: MIT
// What the game's own calls tell of its depth pictures (D552, G59 (d)): a trial that only listens. The host hands on
// three things it hears: a view made of a depth picture, a picture changed from one use to another (a resource
// barrier), and the order in which the recorded lists are handed to the queue. From them this file says, for each
// picture, how large it is and in which format, how it is used in a frame, and in which state the frame leaves it: what
// a later copy of it, asked about separately, would have to go by.
//
// Nothing here reads or changes the game's memory, its pictures or its lists: a picture and a list are names, numbers
// the host gives (0 for none), compared and never written to a log. Pure: no Win32, no lock (the host holds one round
// every call but `has`), no allocation.
#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <span>

namespace grace::draw {

// A depth picture as the game made it: Direct3D's own numbers.
struct DepthLike {
  std::uint64_t width = 0;
  std::uint32_t height = 0;
  std::uint32_t format = 0;   // DXGI_FORMAT
  std::uint32_t samples = 1;
  std::uint32_t flags = 0;    // D3D12_RESOURCE_FLAGS
  std::uint32_t layers = 1;
  std::uint32_t mips = 1;
  bool operator==(const DepthLike&) const = default;
};

// Direct3D's states, as far as they concern a depth picture (D3D12_RESOURCE_STATES).
inline constexpr std::uint32_t kDepthWrite = 0x10;
inline constexpr std::uint32_t kDepthRead = 0x20;
inline constexpr std::uint32_t kStateUnknown = 0xFFFFFFFFu;
inline constexpr std::uint32_t kMayBeDepth = 0x2;  // D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL: without it it is none
// The whole picture, as a barrier names it. Else a part: a mip of a layer, and after all of those the stencil's; so 0 is
// the depth and 1 the stencil where there is one mip and one layer.
inline constexpr std::uint32_t kWholePicture = 0xFFFFFFFFu;

// One change of a picture's use, as a barrier says it.
struct DepthChange {
  std::uint32_t before = 0;
  std::uint32_t after = 0;
  std::uint32_t part = kWholePicture;
  bool begins = false;  // the first half of a split barrier: the change is made by its second
  bool operator==(const DepthChange&) const = default;
};

// A picture or a list, by the number the host knows it by; 0 is none. A queue too.
using DepthName = std::uint64_t;

// Who hands lists in: the queue they go to, and the thread that does it.
struct DepthHand {
  DepthName queue = 0;
  std::uint64_t thread = 0;
  bool operator==(const DepthHand&) const = default;
};

struct DepthPicture {
  DepthLike like;
  std::uint32_t views = 0;            // made of it since it was first heard of; 0: heard of by its changes alone
  std::uint32_t read_only_views = 0;
  std::uint32_t view_format = 0;      // the last view's own, 0 for the picture's
  std::uint32_t state = kStateUnknown;  // as the lists handed in so far leave it, or its first part where in_parts
  std::uint64_t changes = 0;            // in all
  std::uint64_t frames = 0;             // with a change of it
  std::uint64_t broken = 0;             // changes that did not begin where the last one ended
  std::uint64_t shared = 0;             // aliasing barriers that name it: another picture lives in its memory
  struct Kind {
    DepthChange change;
    std::uint64_t count = 0;
  };
  std::array<Kind, 8> kinds{};          // its changes by kind, the first seen first; what finds no room is in `more`
  std::uint64_t more = 0;
  struct End {
    std::uint32_t state = kStateUnknown;
    std::uint64_t frames = 0;
  };
  std::array<End, 4> ends{};            // the state each frame left it in, and how many frames did
  std::uint64_t alike = 0;              // the last frames that all left it in `end`, by one hand, nothing in doubt (D560)
  std::uint32_t end = kStateUnknown;    // where the last frame that changed it left it
  bool in_last = false;                 // the last frame changed it
  DepthHand by;                         // who handed its changes in, in that frame
  bool by_one = true;                   // and nobody else did
  DepthHand by_was;                     // ... and in the one before that changed it
  std::uint64_t born = 0;               // the frames there had been when it was first heard of
  std::uint64_t last_frame = 0;         // the last one that changed it
  bool touched = false;                 // in the frame being handed in
  bool open = false;                    // a split barrier of its depth has begun and not ended
  bool doubt = false;                   // in this frame: a change that didn't follow on, or its memory changed hands
  bool in_parts = false;                // more than one mip or layer, changed one by one: `broken` says nothing then
  bool gone = false;                    // something else was made at its name since
};

// One change as it was handed to the queue, for one frame told in order.
struct DepthStep {
  std::uint8_t picture = 0;
  std::uint8_t list = 0;  // which list of the frame it stood in, counted from 0
  DepthChange change;
};

// All of it but the lists still being recorded: copied under the host's lock, and told from the copy.
struct DepthTold {
  static constexpr int kPictures = 48;
  static constexpr int kSteps = 32;
  std::array<DepthPicture, kPictures> pictures{};
  int count = 0;
  std::uint64_t not_kept = 0;      // times one was named that there was no room for
  std::uint64_t frames = 0;
  std::uint64_t lost = 0;          // changes recorded and never handed in, or with no room to wait in
  std::array<DepthStep, kSteps> steps{};  // the last whole frame that changed any picture
  int step_count = 0;
  std::uint32_t steps_left_out = 0;
  std::uint32_t lists = 0;         // that frame's lists with a change in them
};

// The format a shader reads the depth of a picture of `format` in, which was made typeless for it; 0 if there is none.
std::uint32_t depth_read_as(std::uint32_t format) noexcept;

// One that looks like the game's own picture of the scene, as the last frame left it (D560).
struct DepthOwn {
  DepthName name = 0;  // 0: there is none
  DepthLike like;
  std::uint32_t state = kStateUnknown;
  std::uint64_t alike = 0;
  bool in_last = false;
  bool begun = false;  // the next frame's changes have begun to be handed in already
  DepthHand by;
  float wide = 1;  // the part of it, across and down, that the display's picture takes
  float high = 1;
};

class DepthWatch {
 public:
  // Changes recorded and not handed in yet: a game may make some 900 in a frame (D560; 256 of them were too few), and the
  // lists they stand in.
  static constexpr int kWaiting = 4096;
  static constexpr int kLists = 256;

  // Any thread, without the lock: whether `picture` is one of them. Wrong only for the moment another thread adds it.
  bool has(DepthName picture) const noexcept;

  // A view of `picture` made, in `view_format`, which may be for reading alone. A picture of the same name and
  // another make is a new one in the old one's place, here and in changed().
  void viewed(DepthName picture, const DepthLike& like, std::uint32_t view_format, bool read_only) noexcept;
  // `list` records a change of `picture`, which is `like` this now. If that is no depth picture, the one of its name is
  // gone, and its memory another's.
  void changed(DepthName list, DepthName picture, const DepthLike& like, const DepthChange& change) noexcept;
  // An aliasing barrier, either side of which may be 0 (it doesn't say).
  void aliased(DepthName before, DepthName after) noexcept;
  // The lists handed to a queue, in order: what they recorded is now done. One handed in after it was given up puts the
  // frame in doubt. One handed in twice can't be told from one that was recorded anew with nothing in it: a limit.
  void submitted(std::span<const DepthName> lists, const DepthHand& by = {}) noexcept;
  bool waiting() const noexcept { return list_count_ != given_up_; }
  // Whether submitted() has anything to look for.
  bool heeds() const noexcept { return list_count_ != 0; }
  // The game shows a frame. `missed`: a change may have gone unheard since the last.
  void presented(bool missed = false) noexcept;
  // The game's own picture of the scene, on a display of this size: one a shader may read, changed in most frames since it
  // is there and in the last second, and either of the display's shape, no higher and at least a quarter as high, or the
  // display's size up to the next 16. Of several the largest, then the one changed the most; `after` so many others, for
  // who has looked at those.
  DepthOwn own(std::uint32_t width, std::uint32_t height, int after = 0) const noexcept;
  // Everything forgotten, for a trial that begins anew.
  void clear() noexcept;

  const DepthTold& told() const noexcept { return told_; }

 private:
  static constexpr std::uint16_t kNone = 0xFFFF;
  struct Waiting {
    DepthChange change;
    std::uint16_t next = kNone;  // of its list; or of those that are free
    std::uint8_t picture = 0;
  };
  struct List {
    DepthName name = 0;
    std::uint64_t frame = 0;  // the last one it was recorded in
    std::uint16_t first = kNone;
    std::uint16_t last = kNone;
    bool given_up = false;  // recorded long ago and never handed in: its name alone is kept, for a while
  };
  int find(DepthName picture) const noexcept;
  int keep(DepthName picture, const DepthLike& like) noexcept;
  List* list_of(DepthName list) noexcept;
  std::uint32_t free_places(List& list) noexcept;  // how many they were
  void forget(List& list) noexcept;                // its places free, and itself gone
  void done(const Waiting& change, std::uint8_t list, const DepthHand& by) noexcept;
  void no_more_waiting() noexcept;

  std::array<std::atomic<DepthName>, DepthTold::kPictures> names_{};
  std::array<std::atomic<std::uint64_t>, 8> sieve_{};  // a bit for each name: what is none of them is told at once
  DepthTold told_{};
  std::array<Waiting, kWaiting> waiting_{};
  std::array<List, kLists> lists_waiting_{};
  int list_count_ = 0;
  int given_up_ = 0;              // of those
  int list_last_ = 0;             // the one asked for last: a thread records many changes in one
  std::uint16_t free_ = kNone;    // the first free place of those used before
  std::uint16_t used_ = 0;        // and how many were ever used
  bool lost_now_ = false;         // a change had no room in this frame
  std::array<DepthStep, DepthTold::kSteps> steps_{};
  int step_count_ = 0;
  std::uint32_t steps_left_out_ = 0;
  std::uint32_t lists_ = 0;
};

// ---- In words, for the log: never an address. Each writes a line of at most `size` bytes, ended, and answers its
// length.
std::size_t depth_state_words(std::uint32_t state, char* out, std::size_t size) noexcept;
// "1: 1280x720, R32G8X24 typeless, one sample, a shader may read it; 2 views, 1 for reading alone"
std::size_t depth_picture_words(const DepthTold& told, int picture, char* out, std::size_t size) noexcept;
// "1: changed in 600 of 600 frames, 1200 times: 600 write > pixel read, 600 pixel read > write; a frame leaves it in
// write (600)"
std::size_t depth_use_words(const DepthTold& told, int picture, char* out, std::size_t size) noexcept;
// "one frame in order, 2 lists: [0] 1 write > pixel read, [1] 1 pixel read > write"
std::size_t depth_order_words(const DepthTold& told, char* out, std::size_t size) noexcept;

}  // namespace grace::draw
