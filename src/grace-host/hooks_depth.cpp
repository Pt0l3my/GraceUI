// The depth trial's two detours, which only listen, and the lines it writes (hooks_depth.h).
//
// SAFETY: the casts here turn interface pointers into numbers, the names DepthWatch compares; none is turned back. A
// resource is asked for its description only inside the game's own call that names it, where it lives.
#include "hooks_depth.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <new>
#include <span>

#include "frame_times.h"
#include "grace/draw/depth.h"
#include "hooks.h"
#include "log.h"

namespace grace::host::hooks_depth {

constinit CreateDepthStencilViewFn create_depth_stencil_view = nullptr;
constinit ResourceBarrierFn resource_barrier = nullptr;

namespace {

using grace::draw::DepthHand;
using grace::draw::DepthLike;
using grace::draw::DepthName;
using grace::draw::DepthTold;
using grace::draw::DepthWatch;

constexpr int kSpins = 200;            // tries for the lock before a call is passed on unheard, and counted so
constexpr std::uint32_t kTimed = 64;   // one call in so many is timed
constexpr int kTellPictures = 10;      // told of by name; the rest are counted
constexpr std::array<std::uint64_t, 4> kTellAfter = {20'000, 60'000, 180'000, 600'000};  // the last one ends it

// Made as the first trial begins, before anyone listens, and never freed.
struct Book {
  DepthWatch watch;
  DepthTold told;  // GraceUI's own thread's copy, for the lines
  std::array<char, 4096> text{};  // and its room for one of them, before it is broken to the log's length
};
constinit Book* g_book = nullptr;
constinit SRWLOCK g_lock = SRWLOCK_INIT;  // round the watch, but for its has()
constinit std::atomic<bool> g_waiting{false};  // a list not handed in yet has changed a picture
constinit std::atomic<std::uint64_t> g_calls{0};
constinit std::atomic<std::uint64_t> g_barriers{0};
constinit std::atomic<std::uint64_t> g_views{0};
constinit std::atomic<std::uint64_t> g_unnamed{0};
constinit std::atomic<bool> g_unnamed_now{false};  // since the last frame: any picture's memory may be another's now
constinit std::atomic<std::uint64_t> g_missed{0};
constinit std::atomic<std::uint64_t> g_timed{0};
constinit std::atomic<std::int64_t> g_timed_ticks{0};
constinit std::atomic<std::uint32_t> g_threads{0};
constinit std::atomic<std::uint32_t> g_round{0};  // which trial it is, counted from 1
constinit thread_local std::uint32_t t_heard_in = 0;  // the last one this thread was heard in
constinit std::atomic<ID3D12Device*> g_device{nullptr};  // with a reference, from the frame to take_device()
constinit std::uint64_t g_missed_before = 0;               // the presenting thread's: g_missed at the last frame,
constinit bool g_frame_told = false;                       // and whether this frame was told to the book

// The picture the depth test reads (D560): which one is wanted, as the presenting thread chose it; and it itself, with a
// reference, taken the next time the game names it in a call of its own, where it lives.
constinit std::atomic<DepthName> g_keep{0};
constinit std::atomic<ID3D12Resource*> g_kept{nullptr};

// GraceUI's own thread's alone.
constinit bool g_wanted = false;
constinit bool g_switch = false;  // the listening's own switch: g_wanted is either's
constinit bool g_over = false;  // told to its end, or refused: until the switch goes off and on again
constinit std::uint64_t g_since = 0;
constinit std::size_t g_told = 0;  // how many times the lines were written
constinit bool g_reading = false;  // the depth test goes by it
constexpr const char* kTimeIsUp = "its time is up; turn it off and on again for another";

class Hold {
 public:
  // `heard`: what comes is a word of the game's, which is counted as missed if the lock can't be had.
  explicit Hold(bool heard = true) noexcept {
    for (int i = 0; i < kSpins && !held_; ++i) {
      held_ = TryAcquireSRWLockExclusive(&g_lock) != 0;
      if (!held_) {
        YieldProcessor();
      }
    }
    if (!held_ && heard) {
      g_missed.fetch_add(1, std::memory_order_relaxed);
    }
  }
  ~Hold() {
    if (held_) {
      ReleaseSRWLockExclusive(&g_lock);
    }
  }
  Hold(const Hold&) = delete;
  Hold& operator=(const Hold&) = delete;
  explicit operator bool() const noexcept { return held_; }

 private:
  bool held_ = false;
};

// SAFETY: interface pointers as numbers, names to compare; never turned back.
DepthName name_of(ID3D12Resource* picture) noexcept { return reinterpret_cast<std::uintptr_t>(picture); }
DepthName name_of(ID3D12CommandList* list) noexcept { return reinterpret_cast<std::uintptr_t>(list); }
DepthName name_of(ID3D12CommandQueue* queue) noexcept { return reinterpret_cast<std::uintptr_t>(queue); }

// The game names the picture wanted: from here on it lives until let_go, whatever the game does with it.
void keep(ID3D12Resource* picture) noexcept {
  picture->AddRef();
  ID3D12Resource* none = nullptr;
  if (g_kept.compare_exchange_strong(none, picture, std::memory_order_acq_rel)) {
    g_keep.store(0, std::memory_order_release);
  } else {
    picture->Release();  // never the last one: the game names it in this very call
  }
}

DepthLike like_of(ID3D12Resource* picture) noexcept {
  const D3D12_RESOURCE_DESC desc = picture->GetDesc();
  return {desc.Width,
          desc.Height,
          static_cast<std::uint32_t>(desc.Format),
          desc.SampleDesc.Count,
          static_cast<std::uint32_t>(desc.Flags),
          desc.DepthOrArraySize,
          desc.MipLevels};
}

void hear_change(ID3D12CommandList* list, const D3D12_RESOURCE_BARRIER& barrier) noexcept {
  const D3D12_RESOURCE_TRANSITION_BARRIER& change = barrier.Transition;
  const auto before = static_cast<std::uint32_t>(change.StateBefore);
  const auto after = static_cast<std::uint32_t>(change.StateAfter);
  const DepthName name = name_of(change.pResource);
  const bool known = g_book->watch.has(name);
  // Only a depth picture can be in one of the two states.
  if (name == 0 || (!known && ((before | after) & (grace::draw::kDepthWrite | grace::draw::kDepthRead)) == 0)) {
    return;
  }
  // Asked of a known one too: another picture, of any kind, may have been made where it was.
  const DepthLike like = like_of(change.pResource);
  if (name == g_keep.load(std::memory_order_acquire)) {
    keep(change.pResource);
  }
  if (const Hold hold; hold) {
    g_book->watch.changed(name_of(list), name, like,
                    {before, after, change.Subresource, (barrier.Flags & D3D12_RESOURCE_BARRIER_FLAG_BEGIN_ONLY) != 0});
    g_waiting.store(g_book->watch.heeds(), std::memory_order_relaxed);
  }
}

void hear(ID3D12CommandList* list, std::span<const D3D12_RESOURCE_BARRIER> barriers) noexcept {
  const bool timed = g_calls.fetch_add(1, std::memory_order_relaxed) % kTimed == 0;
  const std::int64_t start = timed ? frame_times::ticks() : 0;
  g_barriers.fetch_add(barriers.size(), std::memory_order_relaxed);
  if (const std::uint32_t round = g_round.load(std::memory_order_relaxed); t_heard_in != round) {
    t_heard_in = round;
    g_threads.fetch_add(1, std::memory_order_relaxed);
  }
  for (const D3D12_RESOURCE_BARRIER& barrier : barriers) {
    if (barrier.Type == D3D12_RESOURCE_BARRIER_TYPE_TRANSITION) {
      hear_change(list, barrier);
    } else if (barrier.Type == D3D12_RESOURCE_BARRIER_TYPE_ALIASING) {
      const DepthName before = name_of(barrier.Aliasing.pResourceBefore);
      const DepthName after = name_of(barrier.Aliasing.pResourceAfter);
      if (g_book->watch.has(before) || g_book->watch.has(after)) {
        if (const Hold hold; hold) {
          g_book->watch.aliased(before, after);
        }
      } else if (before == 0 || after == 0) {  // it doesn't say whose the memory was, or whose it is now
        g_unnamed.fetch_add(1, std::memory_order_relaxed);
        g_unnamed_now.store(true, std::memory_order_release);
      }
    }
  }
  if (timed) {
    g_timed_ticks.fetch_add(frame_times::ticks() - start, std::memory_order_relaxed);
    g_timed.fetch_add(1, std::memory_order_relaxed);
  }
}

// ---- The lines.

void say(const char* text) noexcept { hooks_depth::say("the depth trial", text); }

// When lines are due; in a test build, GRACEUI_TEST_DEPTH_MS apart.
std::uint64_t due_ms(std::size_t told) noexcept {
#if defined(GRACEUI_TEST_EXPORTS)
  static const unsigned long every = [] {
    wchar_t text[16] = {};
    const DWORD length = GetEnvironmentVariableW(L"GRACEUI_TEST_DEPTH_MS", text, 16);
    const unsigned long ms = length > 0 && length < 16 ? std::wcstoul(text, nullptr, 10) : 0;
    return ms >= 200 && ms <= 600'000 ? ms : 0;
  }();
  if (every != 0) {
    return every * (told + 1);
  }
#endif
  return kTellAfter[told];
}

// The largest and the most used first: the game's own picture is among them.
std::array<int, DepthTold::kPictures> by_use(const DepthTold& told) noexcept {
  std::array<int, DepthTold::kPictures> order{};
  for (int i = 0; i < told.count; ++i) {
    order[static_cast<std::size_t>(i)] = i;
  }
  std::sort(order.begin(), order.begin() + told.count, [&told](int a, int b) {
    const grace::draw::DepthPicture& one = told.pictures[static_cast<std::size_t>(a)];
    const grace::draw::DepthPicture& other = told.pictures[static_cast<std::size_t>(b)];
    // One used in most frames before one used now and then; then by size; then as they came.
    const bool often = one.frames * 2 > told.frames;
    const bool other_often = other.frames * 2 > told.frames;
    const std::uint64_t size = one.like.width * one.like.height;
    const std::uint64_t other_size = other.like.width * other.like.height;
    return often != other_often ? often : size != other_size ? size > other_size : a < b;
  });
  return order;
}

void tell(std::uint64_t passed_ms) noexcept {
  DepthTold& told = g_book->told;
  AcquireSRWLockExclusive(&g_lock);
  told = g_book->watch.told();
  ReleaseSRWLockExclusive(&g_lock);
  const std::uint64_t frames = std::max<std::uint64_t>(told.frames, 1);
  const std::uint64_t calls = g_calls.load(std::memory_order_relaxed);
  const std::uint64_t timed = std::max<std::uint64_t>(g_timed.load(std::memory_order_relaxed), 1);
  const double each_ns =
      static_cast<double>(frame_times::ns_of(g_timed_ticks.load(std::memory_order_relaxed))) /
      static_cast<double>(timed);
  const auto number = [](std::uint64_t n) { return static_cast<unsigned long long>(n); };
  std::array<char, 4096>& text = g_book->text;
  std::snprintf(text.data(), text.size(),
                "after %llu s, %llu frames: %llu depth views made; %llu barriers a frame in %llu calls, on %u threads; "
                "listening cost %.3f ms a frame; %llu unheard, %llu never handed in",
                number((passed_ms + 500) / 1000), number(told.frames), number(g_views.load(std::memory_order_relaxed)),
                number(g_barriers.load(std::memory_order_relaxed) / frames), number(calls / frames),
                g_threads.load(std::memory_order_relaxed),
                each_ns * static_cast<double>(calls) / static_cast<double>(frames) / 1e6,
                number(g_missed.load(std::memory_order_relaxed)), number(told.lost));
  say(text.data());
  if (told.count == 0) {
    say("no depth picture was heard of");
    return;
  }
  const std::array<int, DepthTold::kPictures> order = by_use(told);
  for (int i = 0; i < std::min(told.count, kTellPictures); ++i) {
    const int picture = order[static_cast<std::size_t>(i)];
    grace::draw::depth_picture_words(told, picture, text.data(), text.size());
    say(text.data());
    grace::draw::depth_use_words(told, picture, text.data(), text.size());
    say(text.data());
    log_drain();
  }
  if (told.count > kTellPictures || told.not_kept != 0) {
    std::snprintf(text.data(), text.size(),
                  "%d smaller or seldom used ones are left out, and %llu times one was named there was no room for",
                  std::max(told.count - kTellPictures, 0), number(told.not_kept));
    say(text.data());
  }
  if (const std::uint64_t unnamed = g_unnamed.load(std::memory_order_relaxed); unnamed != 0) {
    std::snprintf(text.data(), text.size(),
                  "memory changed hands %llu times without a word on whose it was or is, perhaps one of these",
                  number(unnamed));
    say(text.data());
  }
  if (grace::draw::depth_order_words(told, text.data(), text.size()) != 0) {
    say(text.data());
  }
}

void end(std::uint64_t passed_ms, const char* why) noexcept {
  tell(passed_ms);
  listening.store(false, std::memory_order_release);
  log_line("the depth trial is over: %s", why);
  g_over = true;
}

}  // namespace

void say(const char* what, const char* text) noexcept {
  const char* lead = ": ";
  while (*text != '\0') {
    const std::size_t room = kLogTextBytes - 1 - std::strlen(what) - std::strlen(lead);
    std::size_t take = std::strlen(text);
    if (take > room) {
      take = room;
      while (take > 1 && text[take] != ' ') {
        --take;
      }
    }
    log_line("%s%s%.*s", what, lead, static_cast<int>(take), text);
    text += take;
    while (*text == ' ') {
      ++text;
    }
    lead = ", on: ";
  }
}

// ---- The detours.

void STDMETHODCALLTYPE create_depth_stencil_view_detour(ID3D12Device* device, ID3D12Resource* picture,
                                                        const D3D12_DEPTH_STENCIL_VIEW_DESC* desc,
                                                        D3D12_CPU_DESCRIPTOR_HANDLE where) noexcept {
  if (picture != nullptr && listening.load(std::memory_order_acquire)) {
    g_views.fetch_add(1, std::memory_order_relaxed);
    const DepthLike like = like_of(picture);
    const std::uint32_t format = desc != nullptr ? static_cast<std::uint32_t>(desc->Format) : 0;
    const bool read_only = desc != nullptr && (desc->Flags & D3D12_DSV_FLAG_READ_ONLY_DEPTH) != 0;
    if (const Hold hold; hold) {
      g_book->watch.viewed(name_of(picture), like, format, read_only);
    }
  }
  create_depth_stencil_view(device, picture, desc, where);
}

void STDMETHODCALLTYPE resource_barrier_detour(ID3D12GraphicsCommandList* list, UINT count,
                                               const D3D12_RESOURCE_BARRIER* barriers) noexcept {
  if (barriers != nullptr && listening.load(std::memory_order_acquire)) {
    hear(list, std::span<const D3D12_RESOURCE_BARRIER>(barriers, count));
  }
  resource_barrier(list, count, barriers);
}

void submitted(ID3D12CommandQueue* queue, UINT count, ID3D12CommandList* const* lists) noexcept {
  if (lists == nullptr || !listening.load(std::memory_order_acquire) || !g_waiting.load(std::memory_order_relaxed)) {
    return;
  }
  std::array<DepthName, 64> names{};
  for (UINT from = 0; from < count; from += static_cast<UINT>(names.size())) {
    const UINT some = std::min<UINT>(count - from, static_cast<UINT>(names.size()));
    for (UINT i = 0; i < some; ++i) {
      names[i] = name_of(lists[from + i]);
    }
    if (const Hold hold; hold) {
      g_book->watch.submitted(std::span<const DepthName>(names.data(), some),
                              DepthHand{name_of(queue), GetCurrentThreadId()});
      g_waiting.store(g_book->watch.heeds(), std::memory_order_relaxed);
    }
  }
}

void frame(ID3D12Device* device) noexcept {
  g_frame_told = false;
  if (listening.load(std::memory_order_acquire)) {
    if (const Hold hold; hold) {
      const std::uint64_t missed = g_missed.load(std::memory_order_relaxed);
      g_book->watch.presented(g_unnamed_now.exchange(false, std::memory_order_acq_rel) || missed != g_missed_before);
      g_missed_before = missed;
      g_frame_told = true;
      g_waiting.store(g_book->watch.heeds(), std::memory_order_relaxed);
    }
  } else if (device != nullptr && wants_device.load(std::memory_order_relaxed) &&
             wants_device.exchange(false, std::memory_order_acq_rel)) {
    device->AddRef();
    if (ID3D12Device* const older = g_device.exchange(device, std::memory_order_acq_rel)) {
      older->Release();
    }
    hooks::wake();
  }
}

Own own(ID3D12CommandQueue* queue, std::uint32_t width, std::uint32_t height, int after) noexcept {
  Own out;
  if (!listening.load(std::memory_order_acquire)) {
    return out;
  }
  ID3D12Resource* const kept = g_kept.load(std::memory_order_acquire);
  out.why = Why::in_use;
  if (!g_frame_told) {
    return out;  // what the book has is the frame before's
  }
  if (const Hold hold(false); hold) {
    out.is = g_book->watch.own(width, height, after);
  } else {
    return out;
  }
  const DepthName name = out.is.name;
  out.stale = kept != nullptr && (name_of(kept) != name || !out.is.in_last);
  if (name == 0) {
    out.why = Why::none_like_it;
  } else if (!out.is.in_last) {
    out.why = Why::not_in_frame;
  } else if (out.is.begun || out.is.by != DepthHand{name_of(queue), GetCurrentThreadId()}) {
    out.why = Why::not_ours;
  } else if (out.is.alike < kSure || out.is.state == grace::draw::kStateUnknown) {
    out.why = Why::not_alike;
  } else if (out.is.state != grace::draw::kDepthWrite && (out.is.state & D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE) == 0) {
    out.why = Why::other_use;
  } else if (name_of(kept) != name) {
    out.why = Why::not_held;
    if (kept == nullptr) {
      g_keep.store(name, std::memory_order_release);
    }
  } else {
    out.why = Why::sure;
    out.picture = kept;
  }
  return out;
}

ID3D12Resource* let_go() noexcept {
  g_keep.store(0, std::memory_order_release);
  return g_kept.exchange(nullptr, std::memory_order_acq_rel);
}

// ---- GraceUI's own thread.

void want(bool on, bool reading) noexcept {
  const bool anew = on && !g_switch && g_over;  // the last one's time was up, and the depth test alone had kept it wanted
  g_switch = on;
  const bool either = on || reading;
  if (either == g_wanted) {
    if (anew) {
      g_over = false;
      wants_device.store(true, std::memory_order_release);
    }
    return;
  }
  g_wanted = either;
  if (either) {
    wants_device.store(true, std::memory_order_release);
    return;
  }
  wants_device.store(false, std::memory_order_release);
  if (listening.load(std::memory_order_relaxed)) {
    end(GetTickCount64() - g_since, "it was switched off");
  }
  g_over = false;
}

void for_reading(bool on) noexcept {
  g_reading = on;
  if (on && g_wanted && !listening.load(std::memory_order_relaxed)) {
    g_over = false;
    wants_device.store(true, std::memory_order_release);
  } else if (!on && listening.load(std::memory_order_relaxed) && g_told == kTellAfter.size()) {
    end(GetTickCount64() - g_since, kTimeIsUp);
  }
}

ID3D12Device* take_device() noexcept { return g_device.exchange(nullptr, std::memory_order_acq_rel); }

void begin(const char* refused) noexcept {
  if (!g_wanted || g_over || listening.load(std::memory_order_relaxed)) {
    return;
  }
  if (refused == nullptr && g_book == nullptr) {
    g_book = new (std::nothrow) Book;
    refused = g_book == nullptr ? "there is no memory for its book" : nullptr;
  }
  if (refused != nullptr) {
    log_line("the depth trial does not run: %s", refused);
    g_over = true;
    return;
  }
  // Each trial counts for itself: the settings may have changed since the last.
  AcquireSRWLockExclusive(&g_lock);
  g_book->watch.clear();
  ReleaseSRWLockExclusive(&g_lock);
  g_waiting.store(false, std::memory_order_relaxed);
  for (std::atomic<std::uint64_t>* const sum : {&g_calls, &g_barriers, &g_views, &g_unnamed, &g_missed, &g_timed}) {
    sum->store(0, std::memory_order_relaxed);
  }
  g_timed_ticks.store(0, std::memory_order_relaxed);
  g_threads.store(0, std::memory_order_relaxed);
  g_round.fetch_add(1, std::memory_order_relaxed);
  g_since = GetTickCount64();
  g_told = 0;
  listening.store(true, std::memory_order_release);
  log_line("the depth trial: listening to how the game uses its depth pictures; nothing is changed, copied or drawn");
}

DWORD wait_ms() noexcept {
  if (!listening.load(std::memory_order_relaxed) || g_told == kTellAfter.size()) {
    return INFINITE;
  }
  const std::uint64_t passed = GetTickCount64() - g_since;
  const std::uint64_t due = due_ms(g_told);
  return static_cast<DWORD>(due > passed ? due - passed : 0);
}

void serve() noexcept {
  if (!listening.load(std::memory_order_relaxed) || g_told == kTellAfter.size()) {
    return;
  }
  const std::uint64_t passed = GetTickCount64() - g_since;
  if (passed < due_ms(g_told)) {
    return;
  }
  if (++g_told == kTellAfter.size() && !g_reading) {
    end(passed, kTimeIsUp);
  } else {
    tell(passed);
  }
}

}  // namespace grace::host::hooks_depth
