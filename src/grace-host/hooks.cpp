// hooks.cpp: GraceUI's hooks (D102), the one place that installs any (invariant 16). The init thread (D71) waits for a
// window of the game's, reads the render half's five targets from the vtables of a short-lived device, queue and swap
// chain of its own (hooks_vtable.c) and the input half's from the DirectInput and XInput DLLs already loaded
// (hooks_input.cpp), installs them all with MinHook from one table, at once, then filters the game's window procedure
// (D125); nothing is ever removed (D107). Where another mod stands in D3D12CreateDevice (an upscaler, a frame
// generator: G50, D457) it makes no device: it hooks the DXGI factory's two functions that make a swap chain, DXGI's own
// under whatever the mod laid over them (hooks_dxgi.cpp, D459), and installs the rest from the first swap chain of
// DXGI's own made for the game, the one shown, and its queue. It then stays as GraceUI's own thread, asleep until
// woken: it bakes the shared atlas (draw.cpp), moves the filter to the bound swap chain's window when that is another,
// and passes the log to the debugger, none of which a game thread may wait on. Then the render half's detours: Present
// and Present1 drive the render path (draw.cpp), ResizeBuffers and ResizeBuffers1 keep it off the buffers they replace,
// and ExecuteCommandLists notes which queues execute, to find the present queue (D116). The input half's are
// hooks_input.cpp's.
//
// SAFETY: every function here that the game reaches is a detour: noexcept, with its own work in a catch-all, and the
// original called with the arguments it was given, exactly once. The pointers the game hands the detours are used only
// for the length of the call, except two kinds, held as below: a bound swap chain, which its tag (SetPrivateDataInterface)
// tells us has ended before its memory can be reused (D118), and a queue, which is used only while it is being executed
// on, or with a reference of our own. The casts below turn function addresses into the void pointers MinHook takes.
#include "hooks.h"

#include <d3d12.h>
#include <dxgi1_4.h>

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <cwchar>

#include "MinHook.h"
#include "counters.h"
#include "depth_read.h"
#include "draw.h"
#include "draw_alloc.h"
#include "draw_atlas.h"
#include "draw_capture.h"
#include "folder.h"
#include "frame_times.h"
#include "hooks_depth.h"
#include "hooks_dxgi.h"
#include "hooks_input.h"
#include "hooks_lead.h"
#include "hooks_vtable.h"
#include "input.h"
#include "lists.h"
#include "log.h"
#include "menu.h"
#include "session.h"
#include "standing.h"
#include "spaces.h"
#include "state.h"
#include "steam.h"

namespace grace::host::hooks {
namespace {

// ---- The one table (D102, D120): every hook GraceUI installs is an entry of it, named from D102's published list
// (tools/check_safety.py reads these names): the render half's five that draw, whose order is hooks_vtable.h's
// (GRACE_HOST_HOOK_*), then the input half's. The window procedure's is a filter, not a MinHook hook (D125), made once
// after the others are enabled.
enum class HookName : int {
  present = 0,
  present1 = 1,
  resize_buffers = 2,
  resize_buffers1 = 3,
  execute_command_lists = 4,
  window_procedure = 5,
  get_device_state = 6,
  xinput_get_state = 7,
  create_swap_chain = 8,           // these two beside a mod that stands in D3D12CreateDevice alone (G50, D457)
  create_swap_chain_for_hwnd = 9,
  set_color_space1 = 10,           // the game's word on how its picture is encoded: listened to, never changed (G51)
  create_depth_stencil_view = 11,  // these two only while the player has the depth trial on, and listened to alone
  resource_barrier = 12,           // (G59, D552; hooks_depth.h)
};
constexpr const char* kHookNames[] = {"IDXGISwapChain::Present", "IDXGISwapChain1::Present1",
                                      "IDXGISwapChain::ResizeBuffers", "IDXGISwapChain3::ResizeBuffers1",
                                      "ID3D12CommandQueue::ExecuteCommandLists", "the game's window procedure",
                                      "IDirectInputDevice8::GetDeviceState", "XInputGetState",
                                      "IDXGIFactory::CreateSwapChain", "IDXGIFactory2::CreateSwapChainForHwnd",
                                      "IDXGISwapChain3::SetColorSpace1", "ID3D12Device::CreateDepthStencilView",
                                      "ID3D12GraphicsCommandList::ResourceBarrier"};

constexpr int kRenderHooks = GRACE_HOST_RENDER_HOOKS;
constexpr int kFactoryHooks = 2 * GRACE_HOST_FACTORY_HOOKS;  // DXGI's own two, then a mod's before them (D459)
constexpr int kDepthHooks = GRACE_HOST_DEPTH_HOOKS;
constexpr int kMaxHooks =
    kRenderHooks + hooks_input::kDirectInputTargets + hooks_input::kXInputDlls + kFactoryHooks + kDepthHooks;

struct Hook {
  HookName name;
  void* target;
  void* detour;
  void** original;
  const char* module;  // where it was found, for the log: an XInput DLL's name, or null
};

const char* name_of(HookName name) noexcept { return kHookNames[static_cast<int>(name)]; }

// What install() made, in order, the window procedure's filter last: for the log and the test exports.
constinit Hook g_installed[kMaxHooks + 1] = {};
constinit std::atomic<int> g_installed_count{0};
constinit std::atomic<std::uint32_t> g_present_prologue{0};  // 0 unknown, 1 plain, 2 a jump (D86)

using PresentFn = HRESULT(STDMETHODCALLTYPE*)(IDXGISwapChain*, UINT, UINT);
using Present1Fn = HRESULT(STDMETHODCALLTYPE*)(IDXGISwapChain1*, UINT, UINT, const DXGI_PRESENT_PARAMETERS*);
using ResizeBuffersFn = HRESULT(STDMETHODCALLTYPE*)(IDXGISwapChain*, UINT, UINT, UINT, DXGI_FORMAT, UINT);
using ResizeBuffers1Fn = HRESULT(STDMETHODCALLTYPE*)(IDXGISwapChain3*, UINT, UINT, UINT, DXGI_FORMAT, UINT,
                                                     const UINT*, IUnknown* const*);
using ExecuteCommandListsFn = void(STDMETHODCALLTYPE*)(ID3D12CommandQueue*, UINT, ID3D12CommandList* const*);

// The originals (MinHook's trampolines). MH_CreateHook writes each before MH_EnableHook makes any detour reachable.
constinit PresentFn g_present = nullptr;
constinit Present1Fn g_present1 = nullptr;
constinit ResizeBuffersFn g_resize_buffers = nullptr;
constinit ResizeBuffers1Fn g_resize_buffers1 = nullptr;
constinit ExecuteCommandListsFn g_execute_command_lists = nullptr;

using SetColorSpace1Fn = HRESULT(STDMETHODCALLTYPE*)(IDXGISwapChain3*, DXGI_COLOR_SPACE_TYPE);
constinit SetColorSpace1Fn g_set_color_space1 = nullptr;

using CreateSwapChainFn = HRESULT(STDMETHODCALLTYPE*)(IDXGIFactory*, IUnknown*, DXGI_SWAP_CHAIN_DESC*,
                                                      IDXGISwapChain**);
using CreateSwapChainForHwndFn = HRESULT(STDMETHODCALLTYPE*)(IDXGIFactory2*, IUnknown*, HWND,
                                                             const DXGI_SWAP_CHAIN_DESC1*,
                                                             const DXGI_SWAP_CHAIN_FULLSCREEN_DESC*, IDXGIOutput*,
                                                             IDXGISwapChain1**);
// Each twice: DXGI's own, and another mod's that stands before it (D459).
enum class Layer : int { dxgi = 0, mods = 1 };
constinit CreateSwapChainFn g_create_swap_chain[2] = {};
constinit CreateSwapChainForHwndFn g_create_swap_chain_for_hwnd[2] = {};

// Per thread: how deep in Present calls it is (DXGI may implement one present by calling the other, and only the
// outermost draws) and which swap chain's original Present is running on it (D116's third way).
constinit thread_local int t_present_depth = 0;
constinit thread_local IDXGISwapChain* t_original_present = nullptr;

// The render path runs on one thread at a time; a Present on another thread meanwhile passes through: never a wait.
constinit std::atomic_flag g_busy{};

class Busy {
 public:
  Busy() noexcept : owned_(!g_busy.test_and_set(std::memory_order_acquire)) {}
  ~Busy() {
    if (owned_) {
      g_busy.clear(std::memory_order_release);
    }
  }
  Busy(const Busy&) = delete;
  Busy& operator=(const Busy&) = delete;
  bool owned() const noexcept { return owned_; }

 private:
  bool owned_;
};

// ---- Swap chain tags (D118). A tag is a COM object of ours that a swap chain holds as private data: DXGI releases it
// when the swap chain ends, which tells the host the swap chain is gone before its memory can be reused. A swap chain is
// classified once, at its first Present: bound (the one GraceUI draws on) or passed through.
enum class TagKind : std::uint32_t { free = 0, bound = 1, passed = 2 };

// {6b3f8c2e-91d4-4a57-b6e0-3c9d1f7a2e58}: GraceUI's own private-data id.
constexpr GUID kTagId = {0x6b3f8c2e, 0x91d4, 0x4a57, {0xb6, 0xe0, 0x3c, 0x9d, 0x1f, 0x7a, 0x2e, 0x58}};

class SwapChainTag final : public IUnknown {
 public:
  constexpr SwapChainTag() = default;

  HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void** object) override {
    if (object == nullptr) {
      return E_POINTER;
    }
    if (id == __uuidof(IUnknown)) {
      AddRef();
      *object = static_cast<IUnknown*>(this);
      return S_OK;
    }
    *object = nullptr;
    return E_NOINTERFACE;
  }
  ULONG STDMETHODCALLTYPE AddRef() override { return refs_.fetch_add(1, std::memory_order_relaxed) + 1; }
  ULONG STDMETHODCALLTYPE Release() override {
    const ULONG left = refs_.fetch_sub(1, std::memory_order_acq_rel) - 1;
    if (left == 0) {
      alive_.store(false, std::memory_order_release);  // the swap chain has let go of it: it has ended
      if (kind_.load(std::memory_order_relaxed) == TagKind::bound) {
        frame_times::ending();  // D487
      }
    }
    return left;
  }

  bool usable() const noexcept { return !alive_.load(std::memory_order_acquire); }
  bool tags(IDXGISwapChain* chain) const noexcept {
    return alive_.load(std::memory_order_acquire) && chain_.load(std::memory_order_relaxed) == chain;
  }
  bool alive() const noexcept { return alive_.load(std::memory_order_acquire); }
  TagKind kind() const noexcept { return kind_.load(std::memory_order_relaxed); }

  bool attach(IDXGISwapChain* chain, TagKind kind) noexcept {
    chain_.store(chain, std::memory_order_relaxed);
    kind_.store(kind, std::memory_order_relaxed);
    alive_.store(true, std::memory_order_release);
    if (FAILED(chain->SetPrivateDataInterface(kTagId, this))) {
      alive_.store(false, std::memory_order_release);
      return false;
    }
    return true;
  }

 private:
  std::atomic<ULONG> refs_{0};
  std::atomic<bool> alive_{false};
  std::atomic<IDXGISwapChain*> chain_{nullptr};
  std::atomic<TagKind> kind_{TagKind::free};
};

constexpr int kTags = 8;
constinit SwapChainTag g_tags[kTags];
constinit SwapChainTag* g_bound_tag = nullptr;  // touched only under Busy

SwapChainTag* find_tag(IDXGISwapChain* chain) noexcept {
  for (SwapChainTag& tag : g_tags) {
    if (tag.tags(chain)) {
      return &tag;
    }
  }
  return nullptr;
}

SwapChainTag* free_tag() noexcept {
  for (SwapChainTag& tag : g_tags) {
    if (tag.usable()) {
      return &tag;
    }
  }
  return nullptr;
}

// ---- Finding the present queue (D116).

// Queues seen executing command lists: identities only, never dereferenced, except a queue in the middle of its own
// ExecuteCommandLists call. A queue joins the table at its first call and stays.
struct SeenQueue {
  std::atomic<ID3D12CommandQueue*> queue;
  std::atomic<std::uint32_t> kind;  // 0 while its entry is filled in, 1 direct, 2 another type
  std::atomic<ID3D12Device*> device;
  std::atomic<std::uint64_t> last_present;  // the present count when it last executed
};

constexpr int kSeenQueues = 16;
constinit SeenQueue g_seen[kSeenQueues]{};
constinit std::atomic<bool> g_seen_full{false};

constexpr std::uint32_t kDirect = 1;
constexpr std::uint32_t kOtherType = 2;

void fill_seen(SeenQueue& seen, ID3D12CommandQueue* queue, std::uint64_t now) noexcept {
  const D3D12_COMMAND_QUEUE_DESC desc = queue->GetDesc();
  ID3D12Device* device = nullptr;
  if (SUCCEEDED(queue->GetDevice(IID_PPV_ARGS(&device)))) {
    seen.device.store(device, std::memory_order_relaxed);
    device->Release();  // identity only
  }
  seen.last_present.store(now, std::memory_order_relaxed);
  const bool direct = desc.Type == D3D12_COMMAND_LIST_TYPE_DIRECT;
  seen.kind.store(direct ? kDirect : kOtherType, std::memory_order_release);
  if (direct) {
    state::direct_queues_seen.fetch_add(1, std::memory_order_relaxed);
  }
}

// Called from ExecuteCommandLists, on any thread, inside the call on `queue`: never waits, never allocates.
void note_queue(ID3D12CommandQueue* queue) noexcept {
  const std::uint64_t now = state::presents.load(std::memory_order_relaxed);
  for (SeenQueue& seen : g_seen) {
    ID3D12CommandQueue* current = seen.queue.load(std::memory_order_acquire);
    if (current == nullptr) {
      if (seen.queue.compare_exchange_strong(current, queue, std::memory_order_acq_rel)) {
        fill_seen(seen, queue, now);
        return;
      }
      // Another thread has just taken this entry; `current` now holds its queue.
    }
    if (current == queue) {
      seen.last_present.store(now, std::memory_order_relaxed);
      return;
    }
  }
  if (!g_seen_full.exchange(true, std::memory_order_relaxed)) {
    log_line("more than %d command queues executed; later ones are not noted", kSeenQueues);
  }
}

// Answers whether `queue` is a direct queue of `device`.
bool direct_queue_of(ID3D12CommandQueue* queue, ID3D12Device* device) noexcept {
  if (queue->GetDesc().Type != D3D12_COMMAND_LIST_TYPE_DIRECT) {
    return false;
  }
  ID3D12Device* own = nullptr;
  if (FAILED(queue->GetDevice(IID_PPV_ARGS(&own)))) {
    return false;
  }
  const bool same = dxgi::same_device(own, device);
  own->Release();
  return same;
}

// The queue a ResizeBuffers1 call named, with a reference of ours, and the swap chain it was for (D116's second way).
constinit std::atomic<ID3D12CommandQueue*> g_named_queue{nullptr};
constinit std::atomic<IDXGISwapChain*> g_named_chain{nullptr};

// The direct queue last seen executing inside the original Present of a swap chain, with a reference of ours (D116's
// third way).
constinit std::atomic<ID3D12CommandQueue*> g_present_queue{nullptr};
constinit std::atomic<IDXGISwapChain*> g_present_chain{nullptr};

void hold_queue(std::atomic<ID3D12CommandQueue*>& slot, std::atomic<IDXGISwapChain*>& chain_slot,
                ID3D12CommandQueue* queue, IDXGISwapChain* chain) noexcept {
  queue->AddRef();
  chain_slot.store(chain, std::memory_order_relaxed);
  if (ID3D12CommandQueue* older = slot.exchange(queue, std::memory_order_acq_rel)) {
    older->Release();
  }
}

ID3D12CommandQueue* take_queue(std::atomic<ID3D12CommandQueue*>& slot, std::atomic<IDXGISwapChain*>& chain_slot,
                               IDXGISwapChain* chain) noexcept {
  if (slot.load(std::memory_order_acquire) == nullptr || chain_slot.load(std::memory_order_relaxed) != chain) {
    return nullptr;
  }
  return slot.exchange(nullptr, std::memory_order_acq_rel);
}

// Beside a mod in D3D12CreateDevice: the last swap chains made, each with the queue it was made with, with a reference of
// ours (D457). A start makes several and lets most go at once, and a frame generator's own, the one shown, need not be
// the first or the last (D459); so each is kept by its identity until the bound swap chain's queue is found.
struct MadeWith {
  const IUnknown* chain = nullptr;  // an identity only
  ID3D12CommandQueue* queue = nullptr;
  std::uint64_t order = 0;
};
constinit MadeWith g_made_with[4]{};
constinit std::atomic<std::uint64_t> g_made_order{0};
constinit std::atomic_flag g_made_with_held{};  // held for a few instructions; a Present that finds it held goes on

const IUnknown* identity_of(IUnknown* object) noexcept {
  IUnknown* same = nullptr;
  if (FAILED(object->QueryInterface(IID_PPV_ARGS(&same)))) {
    return nullptr;
  }
  same->Release();  // an identity only: the caller's own reference keeps it for the call
  return same;
}

// `before`: g_made_order as the call that made it began: a later entry for the same swap chain came from a call inside
// this one, which was given the queue DXGI itself has, and stays.
void keep_made(IDXGISwapChain* chain, ID3D12CommandQueue* queue, std::uint64_t before) noexcept {
  const IUnknown* const identity = identity_of(chain);
  if (identity == nullptr) {
    return;
  }
  queue->AddRef();
  ID3D12CommandQueue* let_go = queue;
  while (g_made_with_held.test_and_set(std::memory_order_acquire)) {
    YieldProcessor();
  }
  MadeWith* entry = &g_made_with[0];
  for (MadeWith& made : g_made_with) {
    if (made.chain == identity) {
      entry = &made;
      break;
    }
    if (made.order < entry->order) {
      entry = &made;
    }
  }
  if (entry->chain != identity || entry->order <= before) {
    let_go = entry->queue;
    *entry = {identity, queue, g_made_order.fetch_add(1, std::memory_order_relaxed) + 1};
  }
  g_made_with_held.clear(std::memory_order_release);
  if (let_go != nullptr) {
    let_go->Release();
  }
}

ID3D12CommandQueue* take_made(IDXGISwapChain* chain) noexcept {
  const IUnknown* const identity = identity_of(chain);
  if (identity == nullptr || g_made_with_held.test_and_set(std::memory_order_acquire)) {
    return nullptr;
  }
  ID3D12CommandQueue* queue = nullptr;
  for (MadeWith& made : g_made_with) {
    if (made.chain == identity) {
      queue = made.queue;
      made = {};
      break;
    }
  }
  g_made_with_held.clear(std::memory_order_release);
  return queue;
}

// Once a queue is found, or nothing will be drawn: no reference of GraceUI's keeps the others, or their device, alive.
void drop_made() noexcept {
  ID3D12CommandQueue* held[4] = {};
  if (g_made_with_held.test_and_set(std::memory_order_acquire)) {
    return;
  }
  for (int i = 0; i < 4; ++i) {
    held[i] = g_made_with[i].queue;
    g_made_with[i] = {};
  }
  g_made_with_held.clear(std::memory_order_release);
  for (ID3D12CommandQueue* queue : held) {
    if (queue != nullptr) {
      queue->Release();
    }
  }
}

// Presents within which a queue counts as one the game still uses (EST): a queue the game released, or replaced on a
// resize, falls out of D116's fourth way once it has not executed for this long, rather than standing for the session.
constexpr std::uint64_t kQueueSeenPresents = 120;

// The only direct queue of `device` seen executing lately, provided it executed since the previous Present and at
// least one whole frame has been watched: an identity only, never dereferenced, for no reference of ours keeps it (it
// may have been released since its last call). Two or more: none, for this way never guesses.
ID3D12CommandQueue* only_direct_queue(ID3D12Device* device) noexcept {
  const std::uint64_t now = state::presents.load(std::memory_order_relaxed);
  if (now < 3) {
    return nullptr;
  }
  ID3D12CommandQueue* found = nullptr;
  int count = 0;
  bool recent = false;
  for (const SeenQueue& seen : g_seen) {
    const std::uint64_t last = seen.last_present.load(std::memory_order_relaxed);
    if (seen.kind.load(std::memory_order_acquire) != kDirect || seen.device.load(std::memory_order_relaxed) != device ||
        last + kQueueSeenPresents < now) {
      continue;
    }
    ++count;
    found = seen.queue.load(std::memory_order_relaxed);
    recent = last + 1 >= now;
  }
  static constinit bool told = false;
  if (count > 1 && !told) {
    told = true;
    log_line("%d direct queues execute on the swap chain's device: nothing is drawn until the game names one "
             "(ResizeBuffers1)",
             count);
  }
  return count == 1 && recent ? found : nullptr;
}

// D116's fourth way, made sound (L7): way 4 names a candidate by identity; the ExecuteCommandLists detour takes a
// reference to it inside the candidate's own call, when it certainly lives, and the next Present takes that.
constinit std::atomic<ID3D12CommandQueue*> g_candidate{nullptr};
constinit std::atomic<ID3D12CommandQueue*> g_confirmed{nullptr};

ID3D12CommandQueue* take_confirmed(ID3D12CommandQueue* candidate) noexcept {
  ID3D12CommandQueue* queue = g_confirmed.exchange(nullptr, std::memory_order_acq_rel);
  if (queue != nullptr && queue != candidate) {
    queue->Release();
    return nullptr;
  }
  return queue;
}

void offer_queue(ID3D12CommandQueue* queue, ID3D12Device* device, QueueMethod method) noexcept {
  if (direct_queue_of(queue, device)) {
    draw::set_queue(queue, method);
  } else {
    queue->Release();
    static constinit bool told = false;
    if (!told) {
      told = true;
      log_line("a queue was named that is no direct queue of the swap chain's device: another way is tried");
    }
  }
}

// Once in the session, after two seconds or so of frames with no queue: what the log would otherwise only show as frames
// GraceUI never drew (the owner's run beside ERSS, 2026-12-24).
void tell_no_queue(IDXGISwapChain* chain, ID3D12Device* device) noexcept {
  constexpr std::uint32_t kFrames = 120;  // EST
  static constinit std::uint32_t frames = 0;
  if (frames >= kFrames || ++frames < kFrames) {
    return;
  }
  int direct = 0;
  int of_device = 0;
  for (const SeenQueue& seen : g_seen) {
    if (seen.kind.load(std::memory_order_acquire) == kDirect) {
      ++direct;
      of_device += seen.device.load(std::memory_order_relaxed) == device ? 1 : 0;
    }
  }
  log_line("nothing is drawn yet: no present queue found in %u frames (the swap chain is %s; direct queues seen: %d, on "
           "its buffers' device: %d)",
           kFrames, dxgi::dxgis_own(chain) ? "DXGI's own" : "another mod's", direct, of_device);
}

void find_present_queue(IDXGISwapChain* chain) noexcept {
  ID3D12Device* device = draw::device();
  if (device == nullptr) {
    return;
  }
  // 1. The swap chain itself: a Direct3D 12 swap chain's "device" is the queue it was created with, where the runtime
  //    keeps it so (Wine 9.0's and vkd3d-proton's answer with the device instead).
  ID3D12CommandQueue* queue = nullptr;
  if (SUCCEEDED(chain->GetDevice(IID_PPV_ARGS(&queue))) && queue != nullptr) {
    offer_queue(queue, device, QueueMethod::swap_chain);
    if (draw::has_queue()) {
      return;
    }
  }
  // 2. The game's own word: the queue it named in ResizeBuffers1.
  if ((queue = take_queue(g_named_queue, g_named_chain, chain)) != nullptr) {
    offer_queue(queue, device, QueueMethod::resize1);
    if (draw::has_queue()) {
      return;
    }
  }
  // Beside a mod in D3D12CreateDevice: the queue given to the call that made this swap chain (D457).
  if ((queue = take_made(chain)) != nullptr) {
    offer_queue(queue, device, QueueMethod::made);
    if (draw::has_queue()) {
      return;
    }
  }
  // 3. A direct queue the runtime executed inside the original Present of this swap chain, on its thread.
  if ((queue = take_queue(g_present_queue, g_present_chain, chain)) != nullptr) {
    offer_queue(queue, device, QueueMethod::present);
    if (draw::has_queue()) {
      return;
    }
  }
  // 4. The device's only direct queue seen executing, once a call of its own has given GraceUI a reference.
  ID3D12CommandQueue* const candidate = only_direct_queue(device);
  g_candidate.store(candidate, std::memory_order_release);
  if (candidate != nullptr && (queue = take_confirmed(candidate)) != nullptr) {
    offer_queue(queue, device, QueueMethod::only_direct);
    if (draw::has_queue()) {
      return;
    }
  }
  tell_no_queue(chain, device);
}

// The queues held for D116's ways, let go once nothing will be drawn (L3).
void drop_held_queues() noexcept {
  drop_made();
  for (std::atomic<ID3D12CommandQueue*>* slot : {&g_named_queue, &g_present_queue, &g_confirmed}) {
    if (ID3D12CommandQueue* held = slot->exchange(nullptr, std::memory_order_acq_rel)) {
      held->Release();
    }
  }
  g_candidate.store(nullptr, std::memory_order_release);
}

// ---- How the game's picture is encoded (G51, D463). DXGI has no function that says it; the game's own call does, and a
// swap chain for which none was made is in SDR. The word is kept on the swap chain itself, as private data, so that it
// ends with it: 0 for one watched from its making, else the colour space named, plus one.

// {2f0c7a51-6d38-4e9b-8c14-a7e35b90d162}: GraceUI's own private-data id.
constexpr GUID kColourId = {0x2f0c7a51, 0x6d38, 0x4e9b, {0x8c, 0x14, 0xa7, 0xe3, 0x5b, 0x90, 0xd1, 0x62}};
constinit std::atomic<bool> g_colour_live{false};   // the hook is in: no call is missed from here on
constinit std::atomic<bool> g_colour_said{false};   // a call since the last look
constinit std::atomic<ULONGLONG> g_colour_since{0};  // when the hook went in

void keep_colour(IDXGISwapChain* chain, std::uint32_t word) noexcept {
  chain->SetPrivateData(kColourId, sizeof word, &word);
}

// One seen as it is made, whose every word is heard from here on: nothing said yet, unless a mod that stands between
// GraceUI and DXGI named its colour space inside the very call that made it (D475).
void begin_colour(IDXGISwapChain* chain) noexcept {
  std::uint32_t word = 0;
  UINT size = sizeof word;
  if (FAILED(chain->GetPrivateData(kColourId, &size, &word))) {
    keep_colour(chain, 0);
  }
}

// A swap chain first seen at its first Present, where the factory's hooks could not go in (D468; with them, one they did
// not see made is older than they are): watched from its making if nothing was presented on it before and the hook has
// been in for longer than a game takes from making a swap chain to its first frame (EST; the owner's: 2 s).
void watch_colour(IDXGISwapChain* chain) noexcept {
  constexpr ULONGLONG kMadeToShown = 3'000;  // ms
  std::uint32_t word = 0;
  UINT size = sizeof word;
  if (state::factory_hooks.load(std::memory_order_acquire) != 0 || !g_colour_live.load(std::memory_order_acquire) ||
      SUCCEEDED(chain->GetPrivateData(kColourId, &size, &word))) {
    return;
  }
  UINT presented = 0;
  if (GetTickCount64() - g_colour_since.load(std::memory_order_relaxed) >= kMadeToShown &&
      SUCCEEDED(chain->GetLastPresentCount(&presented)) && presented == 0) {
    keep_colour(chain, 0);
  }
}

HRESULT STDMETHODCALLTYPE set_color_space1_detour(IDXGISwapChain3* chain, DXGI_COLOR_SPACE_TYPE space) noexcept {
  const HRESULT set = g_set_color_space1(chain, space);
  if (SUCCEEDED(set)) {
    keep_colour(chain, static_cast<std::uint32_t>(space) + 1);
    g_colour_said.store(true, std::memory_order_release);
  }
  return set;
}

// ---- Classifying a swap chain at its first Present.

bool window_of_this_process(HWND window) noexcept {
  const HWND root = GetAncestor(window, GA_ROOT);
  DWORD process = 0;
  GetWindowThreadProcessId(root != nullptr ? root : window, &process);
  return process == GetCurrentProcessId();
}

// The bound swap chain's window (its top-level window) is the game's, whatever the init thread guessed when it looked
// first (D120: a console, a splash or a loader window may have come first, M2): when it is not the window filtered,
// GraceUI's thread moves the filter there. Present thread; never waits.
constinit std::atomic<HWND> g_window_wanted{nullptr};

void want_window(HWND window) noexcept {
  const HWND root = GetAncestor(window, GA_ROOT);
  const HWND top = root != nullptr ? root : window;
  if (top != input::window() || !input::window_filtered()) {
    g_window_wanted.store(top, std::memory_order_release);
    wake();
  }
}

SwapChainTag* pass_through(SwapChainTag* tag, IDXGISwapChain* chain, const char* why) noexcept {
  state::passed_through.fetch_add(1, std::memory_order_relaxed);
  log_line("a swap chain passes through untouched: %s", why);
  return tag->attach(chain, TagKind::passed) ? tag : nullptr;
}

// Once the host has failed (give_up), the hooks that are live anyway pass everything through (L1): MinHook enables its
// hooks one by one and stops at the first that fails, leaving the earlier ones enabled, and GraceUI never unhooks.
bool host_failed() noexcept { return state::host.load(std::memory_order_acquire) == HostState::failed; }

// Log lines that would otherwise repeat on every frame, each written once.
constinit bool g_told_second_chain = false;
constinit bool g_told_tag_refused = false;

SwapChainTag* classify(IDXGISwapChain* chain) {
  if (g_bound_tag != nullptr) {
    // Not tagged: once the bound swap chain ends, this one may be the game's, and is looked at again.
    if (!g_told_second_chain) {
      g_told_second_chain = true;
      log_line("a second Direct3D 12 swap chain passes through while one is bound");
    }
    return nullptr;
  }
  SwapChainTag* tag = free_tag();
  if (tag == nullptr) {
    return nullptr;  // every tag is in use: this swap chain passes through and is looked at again next time
  }
  IDXGISwapChain3* chain3 = nullptr;
  if (FAILED(chain->QueryInterface(IID_PPV_ARGS(&chain3)))) {
    return pass_through(tag, chain, "no IDXGISwapChain3");
  }
  chain3->Release();  // the interface lives as long as the swap chain, which its tag watches
  ID3D12Resource* buffer = nullptr;
  if (FAILED(chain->GetBuffer(0, IID_PPV_ARGS(&buffer)))) {
    return pass_through(tag, chain, "not Direct3D 12");
  }
  ID3D12Device* device = nullptr;
  const HRESULT got_device = buffer->GetDevice(IID_PPV_ARGS(&device));
  buffer->Release();
  if (FAILED(got_device)) {
    return pass_through(tag, chain, "its buffer names no device");
  }
  DXGI_SWAP_CHAIN_DESC1 desc{};
  HWND window = nullptr;
  if (FAILED(chain3->GetDesc1(&desc)) || FAILED(chain3->GetHwnd(&window)) || !window_of_this_process(window)) {
    device->Release();
    return pass_through(tag, chain, "not on a window of this process");
  }
  watch_colour(chain);
  if (!tag->attach(chain, TagKind::bound)) {
    device->Release();
    if (!g_told_tag_refused) {
      g_told_tag_refused = true;
      log_line("a swap chain refused GraceUI's tag: it is not drawn on");
    }
    return nullptr;
  }
  g_bound_tag = tag;
  draw::bind(chain3, device, desc, window);  // which reads the game's colour space (game_space)
  state::reach_frame_step(2);  // D230
  want_window(window);
  return tag;
}

// ---- The detours.

// GraceUI's work before the original Present: under Busy, never waiting; answers whether `chain` is the bound swap
// chain (its frames are the ones whose cost the harness measures).
bool before_present(IDXGISwapChain* chain) {
  if (g_bound_tag != nullptr && !g_bound_tag->alive()) {
    g_bound_tag = nullptr;
    draw::unbind();
  }
  SwapChainTag* tag = find_tag(chain);
  if (tag == nullptr) {
    tag = classify(chain);
  }
  if (tag == nullptr || tag->kind() != TagKind::bound) {
    return false;
  }
  if (ID3D12CommandQueue* named = take_queue(g_named_queue, g_named_chain, chain)) {
    if (ID3D12Device* device = draw::device()) {
      offer_queue(named, device, QueueMethod::resize1);  // the game's word replaces any other way's answer
    } else {
      named->Release();
    }
  }
  if (!draw::has_queue()) {
    find_present_queue(chain);
    if (draw::has_queue()) {
      drop_made();
    }
  }
  draw::render();
  if (state::render_off.load(std::memory_order_relaxed)) {
    drop_held_queues();  // L3: no reference of GraceUI's keeps a queue, or its device, alive once nothing is drawn
  }
  input::tick();  // the player's exit and the watchdog, once a frame as well as on every input
  return true;
}

// What a frame of the bound swap chain was made of (D487), read while it is this thread's (Busy): another thread may
// present another swap chain at the same time, or this one next.
struct FrameParts {
  std::int64_t driver_ticks = 0;
  std::int64_t mods_ticks = 0;
  std::uint32_t menu = 0;  // the generation of the holder whose menu it drew, 0 for none
  bool panels = false;
};

FrameParts take_parts() noexcept {
  return {frame_times::driver_ticks.exchange(0, std::memory_order_relaxed),
          frame_times::mods_ticks.exchange(0, std::memory_order_relaxed), menu::drawing_generation(),
          frame_times::drew_panels.exchange(false, std::memory_order_relaxed)};
}

bool guarded_before_present(IDXGISwapChain* chain, UINT flags, FrameParts& parts) noexcept {
  state::presents.fetch_add(1, std::memory_order_relaxed);
  state::reach_frame_step(1);  // D230
  if ((flags & DXGI_PRESENT_TEST) != 0) {
    return false;  // a test present shows nothing, so nothing is drawn
  }
  if (host_failed()) {
    return false;  // MinHook enabled some hooks before one failed (L1): they pass every call through, untouched
  }
  const counters::CountingScope counting;
  const Busy busy;
  if (!busy.owned()) {
    return false;
  }
  try {
    const bool bound = before_present(chain);
    if (bound) {
      parts = take_parts();
      hooks_depth::frame(draw::own_device());  // the depth trial's (D552): a look at two flags while it is off
      draw::Shown shown{};
      draw::shown(shown);
      depth_read::frame(shown.device, shown.queue, shown.width, shown.height);  // the depth test's (D560): likewise
    }
    return bound;
  } catch (const ImGuiAssertion& failed) {
    log_line("a Dear ImGui assertion failed at line %d: %.80s", failed.line, failed.expression);
    draw::turn_off("a Dear ImGui assertion failed");
  } catch (...) {
    draw::turn_off("an exception in GraceUI's frame");
  }
  return false;
}

// What the frame cost (D487): `own_ticks` in GraceUI's part of the Present that began at `start`, the driver's among
// them. The menu's frames are counted apart (D338), and the panels' with the menu not drawn (D340).
void record_cost(std::int64_t start, std::int64_t own_ticks, const FrameParts& parts) noexcept {
  frame_times::count(start, own_ticks, parts.driver_ticks, parts.mods_ticks, parts.menu, parts.panels,
                     state::renderer_ready.load(std::memory_order_relaxed) &&
                         state::atlas_ready.load(std::memory_order_relaxed));
#if defined(GRACEUI_TEST_EXPORTS)
  counters::record_cost(frame_times::ns_of(own_ticks), frame_times::ns_of(parts.driver_ticks), parts.menu,
                        parts.panels);
#endif
}

// What every Present detour does around the original call.
class PresentCall {
 public:
  PresentCall(IDXGISwapChain* chain, UINT flags) noexcept
      : outermost_(t_present_depth++ == 0), start_(frame_times::ticks()), previous_(t_original_present) {
    if (outermost_) {
      bound_ = guarded_before_present(chain, flags, parts_);
    }
    own_ = frame_times::ticks() - start_;
    t_original_present = chain;
  }
  ~PresentCall() {
    t_original_present = previous_;
    --t_present_depth;
    if (outermost_ && bound_) {
      record_cost(start_, own_, parts_);
      if (state::frame_step.load(std::memory_order_relaxed) == 10) {
        state::reach_frame_step(11);  // the game's Present returned after GraceUI's first frame (D230)
      }
    }
  }
  PresentCall(const PresentCall&) = delete;
  PresentCall& operator=(const PresentCall&) = delete;

 private:
  bool outermost_;
  bool bound_ = false;
  std::int64_t start_;
  std::int64_t own_ = 0;
  FrameParts parts_;
  IDXGISwapChain* previous_;
};

HRESULT STDMETHODCALLTYPE present_detour(IDXGISwapChain* chain, UINT sync_interval, UINT flags) noexcept {
  const PresentCall call(chain, flags);
  return g_present(chain, sync_interval, flags);
}

HRESULT STDMETHODCALLTYPE present1_detour(IDXGISwapChain1* chain, UINT sync_interval, UINT flags,
                                          const DXGI_PRESENT_PARAMETERS* parameters) noexcept {
  const PresentCall call(chain, flags);
  return g_present1(chain, sync_interval, flags, parameters);
}

void before_resize(IDXGISwapChain* chain) noexcept {
  const SwapChainTag* tag = find_tag(chain);
  if (tag != nullptr && tag->kind() == TagKind::bound) {
    state::resizes.fetch_add(1, std::memory_order_relaxed);
    draw::mark_buffers_stale();
  }
}

HRESULT STDMETHODCALLTYPE resize_buffers_detour(IDXGISwapChain* chain, UINT count, UINT width, UINT height,
                                                DXGI_FORMAT format, UINT flags) noexcept {
  before_resize(chain);
  return g_resize_buffers(chain, count, width, height, format, flags);
}

// D116's second way: the queues the game names for the swap chain's buffers. One queue for every buffer is a present
// queue GraceUI can draw on; queues that differ (several adapters' nodes) are not taken.
void note_named_queues(IDXGISwapChain3* chain, UINT count, IUnknown* const* queues) noexcept {
  if (queues == nullptr || queues[0] == nullptr || host_failed() || state::render_off.load(std::memory_order_relaxed)) {
    return;  // nothing will be drawn: no queue is held (L1, L3)
  }
  if (count == 0) {
    DXGI_SWAP_CHAIN_DESC1 desc{};
    if (FAILED(chain->GetDesc1(&desc))) {
      return;
    }
    count = desc.BufferCount;
  }
  for (UINT i = 1; i < count; ++i) {
    if (queues[i] != queues[0]) {
      return;
    }
  }
  ID3D12CommandQueue* queue = nullptr;
  if (FAILED(queues[0]->QueryInterface(IID_PPV_ARGS(&queue)))) {
    return;
  }
  hold_queue(g_named_queue, g_named_chain, queue, chain);
  queue->Release();  // hold_queue took its own reference
}

HRESULT STDMETHODCALLTYPE resize_buffers1_detour(IDXGISwapChain3* chain, UINT count, UINT width, UINT height,
                                                 DXGI_FORMAT format, UINT flags, const UINT* node_masks,
                                                 IUnknown* const* queues) noexcept {
  note_named_queues(chain, count, queues);
  before_resize(chain);
  return g_resize_buffers1(chain, count, width, height, format, flags, node_masks, queues);
}

void STDMETHODCALLTYPE execute_command_lists_detour(ID3D12CommandQueue* queue, UINT count,
                                                    ID3D12CommandList* const* lists) noexcept {
  {
    const counters::CountingScope counting;
    note_queue(queue);
    if (state::queue_method.load(std::memory_order_relaxed) == QueueMethod::none && !host_failed() &&
        !state::render_off.load(std::memory_order_relaxed)) {
      IDXGISwapChain* const presenting = t_original_present;
      if (presenting != nullptr && queue->GetDesc().Type == D3D12_COMMAND_LIST_TYPE_DIRECT) {
        hold_queue(g_present_queue, g_present_chain, queue, presenting);
      }
      if (queue == g_candidate.load(std::memory_order_acquire)) {
        // Inside its own call the candidate lives: the reference taken here is sound (L7).
        queue->AddRef();
        if (ID3D12CommandQueue* older = g_confirmed.exchange(queue, std::memory_order_acq_rel)) {
          older->Release();
        }
      }
    }
    hooks_depth::submitted(queue, count, lists);
  }
  g_execute_command_lists(queue, count, lists);
}

// ---- Beside another mod in D3D12CreateDevice (G50, D457): the swap chains made, handed to GraceUI's own thread.

// What one creation showed. A mod between the game and DXGI makes swap chains of its own inside the game's call and
// hands the game a stand-in; the frames that reach the screen go through one that is DXGI's own, so the functions to
// hook are that one's (D459).
struct Made {
  std::atomic<bool> ready;
  bool usable;  // Direct3D 12's, with an IDXGISwapChain3, on a window of this process: its functions are in `targets`
  bool own;     // `targets` are of a swap chain of DXGI's own: the one answered, or the one it says it stands before
  bool stands_before;  // it said so (hooks_vtable.h, grace_host_under)
  grace_host_fn targets[kRenderHooks];
  std::uintptr_t caller;  // where the call came from
  std::uint32_t depth;    // 1 for the outermost call on its thread
  UINT width;
  UINT height;
  UINT buffers;
  DXGI_FORMAT format;
};
constexpr std::uint32_t kMadeKept = 16;
constinit Made g_made[kMadeKept]{};
constinit std::atomic<std::uint32_t> g_made_count{0};  // slots taken, the detours'
constinit std::uint32_t g_made_read = 0;               // GraceUI's own thread's
constinit std::atomic<bool> g_watch_made{false};       // from the factory's hooks until the rest are installed
constinit thread_local std::uint32_t t_making = 0;
constinit std::atomic<bool> g_beside{false};           // such a mod is there: from here on, for the session

// A swap chain seen as it is made is one of which every word on its colour space is heard, however soon the game
// shows its first frame (G52, D468): without such a mod, the factory's hooks have this one use. The owner's game
// makes its own within a tenth of a second of GraceUI's hooks, so a start could go either way before; and beside a
// mod GraceUI reads SetColorSpace1 from the first swap chain made, so that one was always there before the hook
// (D471).
constexpr DWORD kColourSoon = 1'000;                // ms at most that the game's creating call is held for it (EST)
constinit HANDLE g_colour_settled = nullptr;        // set once SetColorSpace1's hook is in, or will not be; never closed
constinit thread_local bool t_probing = false;      // GraceUI's own swap chain, made to read the functions from
constinit std::atomic<bool> g_made_told{false};
constinit std::atomic<std::uintptr_t> g_colour_function{0};  // the function hooked, as a number to compare

// Whether SetColorSpace1's hook is in, for a swap chain just made. While GraceUI still reads its functions, a few
// tenths of a second at the start, the call that made it is held until it is, so that no word on that swap chain is
// missed: once in a session, whether or not the time was enough, and never on a Present.
bool colour_live_by_now() noexcept {
  if (!g_colour_live.load(std::memory_order_acquire) && g_colour_settled != nullptr && !host_failed() &&
      WaitForSingleObject(g_colour_settled, kColourSoon) == WAIT_TIMEOUT) {
    SetEvent(g_colour_settled);
  }
  return g_colour_live.load(std::memory_order_acquire);
}

void note_colour_of(IDXGISwapChain* chain) noexcept {
  DXGI_SWAP_CHAIN_DESC desc{};
  if (t_probing || FAILED(chain->GetDesc(&desc)) || desc.OutputWindow == nullptr ||
      !window_of_this_process(desc.OutputWindow)) {
    return;
  }
  const bool live = colour_live_by_now();
  // SAFETY: the function as a number, compared with the one hooked: another layer's own would not be heard.
  const auto function = reinterpret_cast<std::uintptr_t>(grace_host_set_color_space1_of(chain));
  const bool heard = live && function != 0 && function == g_colour_function.load(std::memory_order_relaxed);
  if (heard) {
    begin_colour(chain);
  }
  if (!g_made_told.exchange(true, std::memory_order_relaxed)) {
    log_line("the game's swap chain was seen as it was made: %u x %u, %u buffers, format %u; its colour space is %s",
             desc.BufferDesc.Width, desc.BufferDesc.Height, desc.BufferCount,
             static_cast<unsigned>(desc.BufferDesc.Format), heard ? "followed from there" : "not followed");
  }
}

// On the thread that made it, inside the factory's detour: read, waited on only for SetColorSpace1's hook, once in a
// session, and no reference kept but the queue's, which the swap chain's first Present takes.
void note_made(IUnknown* device, IDXGISwapChain* chain, std::uintptr_t caller, std::uint32_t depth,
               std::uint64_t before) noexcept {
  if (!g_beside.load(std::memory_order_acquire)) {
    note_colour_of(chain);
    return;
  }
  const std::uint32_t slot = g_made_count.load(std::memory_order_relaxed) < kMadeKept
                                 ? g_made_count.fetch_add(1, std::memory_order_acq_rel)
                                 : kMadeKept;
  unsigned over_chain = 0;
  unsigned over_queue = 0;
  auto* const under = static_cast<IUnknown*>(grace_host_under(chain, &over_chain));
  auto* const queue_under = device != nullptr ? static_cast<IUnknown*>(grace_host_under(device, &over_queue)) : nullptr;
  ID3D12CommandQueue* queue = nullptr;
  // A stand-in's queue is the game's, and never the one its frames are shown with.
  if (over_chain == 0 && !host_failed() && !state::render_off.load(std::memory_order_relaxed) && device != nullptr &&
      SUCCEEDED(device->QueryInterface(IID_PPV_ARGS(&queue)))) {
    keep_made(chain, queue, before);
    queue->Release();  // keep_made took its own reference
  }
  bool gives_hooks = false;  // GraceUI's thread takes its functions from this one, or has them
  if (slot < kMadeKept) {
    Made& made = g_made[slot];
    made.caller = caller;
    made.depth = depth;
    DXGI_SWAP_CHAIN_DESC desc{};
    bool ours = false;
    if (SUCCEEDED(chain->GetDesc(&desc))) {
      made.width = desc.BufferDesc.Width;
      made.height = desc.BufferDesc.Height;
      made.buffers = desc.BufferCount;
      made.format = desc.BufferDesc.Format;
      ours = desc.OutputWindow != nullptr && window_of_this_process(desc.OutputWindow);
    }
    made.usable = grace_host_targets_of(queue_under, under, made.targets) != 0 && ours;
    made.own = dxgi::dxgis_own(under);
    made.stands_before = over_chain != 0;
    gives_hooks = made.usable && made.own;
    made.ready.store(true, std::memory_order_release);
    wake();
  }
  // DXGI's own, which nobody else has yet: every word on it will be heard. The first of them is the one GraceUI's
  // thread takes the hook's place from, so its call waits for it here (D471).
  if (dxgi::dxgis_own(chain) &&
      (gives_hooks ? colour_live_by_now() : g_colour_live.load(std::memory_order_acquire))) {
    begin_colour(chain);
  }
  under->Release();
  if (queue_under != nullptr) {
    queue_under->Release();
  }
}

class Making {
 public:
  Making() noexcept : depth_(++t_making), before_(g_made_order.load(std::memory_order_relaxed)) {}
  ~Making() { --t_making; }
  Making(const Making&) = delete;
  Making& operator=(const Making&) = delete;
  std::uint32_t depth() const noexcept { return depth_; }
  std::uint64_t before() const noexcept { return before_; }

 private:
  std::uint32_t depth_;
  std::uint64_t before_;
};

template <Layer L>
HRESULT STDMETHODCALLTYPE create_swap_chain_detour(IDXGIFactory* factory, IUnknown* device, DXGI_SWAP_CHAIN_DESC* desc,
                                                   IDXGISwapChain** chain) noexcept {
  // SAFETY: the caller's address as a number, for the log to name the DLL it lies in.
  const auto caller = reinterpret_cast<std::uintptr_t>(__builtin_return_address(0));
  const Making making;
  const HRESULT made = g_create_swap_chain[static_cast<int>(L)](factory, device, desc, chain);
  if (SUCCEEDED(made) && chain != nullptr && *chain != nullptr) {
    note_made(device, *chain, caller, making.depth(), making.before());
  }
  return made;
}

template <Layer L>
HRESULT STDMETHODCALLTYPE create_swap_chain_for_hwnd_detour(IDXGIFactory2* factory, IUnknown* device, HWND window,
                                                            const DXGI_SWAP_CHAIN_DESC1* desc,
                                                            const DXGI_SWAP_CHAIN_FULLSCREEN_DESC* fullscreen,
                                                            IDXGIOutput* output, IDXGISwapChain1** chain) noexcept {
  // SAFETY: the caller's address as a number, for the log to name the DLL it lies in.
  const auto caller = reinterpret_cast<std::uintptr_t>(__builtin_return_address(0));
  const Making making;
  const HRESULT made =
      g_create_swap_chain_for_hwnd[static_cast<int>(L)](factory, device, window, desc, fullscreen, output, chain);
  if (SUCCEEDED(made) && chain != nullptr && *chain != nullptr) {
    note_made(device, *chain, caller, making.depth(), making.before());
  }
  return made;
}

// ---- The init thread.

// A line of the start, in the file before the step it names (D457): a start that takes the game down leaves its log.
#define GRACE_SAY(...) (log_line(__VA_ARGS__), log_drain())

void give_up(const char* why) noexcept {
  state::host.store(HostState::failed, std::memory_order_release);
  log_line("the host stays idle: %s", why);
  // Any hook already live passes everything through (L1), and the input half lets every key reach the game, the menu
  // key included (L4): nothing could open a menu now.
  input::turn_off("the host stays idle");
}

struct WindowSearch {
  DWORD process;
  HWND best;
  LONG best_area;
};

// A console's window: conhost names the console's client as its window's owning process, so a mod loader's console
// would otherwise pass for the game's (M2); a pseudo-console's is hidden, and checked all the same.
bool console_window(HWND window) noexcept {
  if (window == GetConsoleWindow()) {
    return true;
  }
  wchar_t name[32] = {};
  const int length = GetClassNameW(window, name, static_cast<int>(sizeof name / sizeof name[0]));
  return length > 0 && (std::wcscmp(name, L"ConsoleWindowClass") == 0 || std::wcscmp(name, L"PseudoConsoleWindow") == 0);
}

BOOL CALLBACK consider_window(HWND window, LPARAM context) {
  // SAFETY: `context` is the WindowSearch that find_game_window passes to EnumWindows, alive for the whole call.
  WindowSearch* search = reinterpret_cast<WindowSearch*>(context);
  DWORD process = 0;
  GetWindowThreadProcessId(window, &process);
  if (process != search->process || !IsWindowVisible(window) || GetWindow(window, GW_OWNER) != nullptr ||
      console_window(window)) {
    return TRUE;
  }
  RECT client{};
  if (!GetClientRect(window, &client)) {
    return TRUE;
  }
  const LONG area = (client.right - client.left) * (client.bottom - client.top);
  if (area > search->best_area) {
    search->best = window;
    search->best_area = area;
  }
  return TRUE;
}

// The game's window, game-agnostically: this process's largest visible top-level window that no other window owns.
HWND find_game_window() noexcept {
  WindowSearch search{GetCurrentProcessId(), nullptr, 0};
  // SAFETY: EnumWindows hands the pointer back to consider_window only, during this call.
  EnumWindows(&consider_window, reinterpret_cast<LPARAM>(&search));
  return search.best;
}

HWND wait_for_game_window() noexcept {
  constexpr int kAttempts = 1200;  // 100 ms apart: 120 s (EST)
  for (int attempt = 0; attempt < kAttempts; ++attempt) {
    if (const HWND window = find_game_window()) {
      return window;
    }
    log_drain();
    Sleep(100);
  }
  return nullptr;
}

// MinHook, started once; every hook of `table` made, answered with null, or none left, with why.
const char* make_hooks(const Hook* table, int count) noexcept {
  if (const MH_STATUS started = MH_Initialize(); started != MH_OK && started != MH_ERROR_ALREADY_INITIALIZED) {
    return "MinHook could not start";
  }
  int created = 0;
  for (; created < count; ++created) {
    if (MH_CreateHook(table[created].target, table[created].detour, table[created].original) != MH_OK) {
      log_line("MinHook refused %s", name_of(table[created].name));
      break;
    }
  }
  if (created != count) {
    // None of these is enabled yet: removing the ones created unhooks nothing.
    for (int i = 0; i < created; ++i) {
      MH_RemoveHook(table[i].target);
    }
    return "not every hook could be created";
  }
  // All at once, with the process's other threads held still by MinHook while their code is patched. Never undone.
  for (int i = 0; i < count; ++i) {
    MH_QueueEnableHook(table[i].target);
  }
  if (MH_ApplyQueued() == MH_OK) {
    return nullptr;
  }
  // MinHook stops at the first it could not enable. Each of the rest by itself; one refused is not live, and is taken off
  // MinHook's list, where it would stand in the way of every later hook (D475).
  int refused = 0;
  for (int i = 0; i < count; ++i) {
    if (const MH_STATUS enabled = MH_EnableHook(table[i].target); enabled != MH_OK && enabled != MH_ERROR_ENABLED) {
      log_line("MinHook could not enable %s", name_of(table[i].name));
      MH_RemoveHook(table[i].target);
      ++refused;
    }
  }
  return refused == 0 ? nullptr : "MinHook could not enable the hooks";
}

constinit Hook g_factory[kFactoryHooks] = {};  // the factory's, once made: listed with the rest at the install
constinit Hook g_colour = {};                  // SetColorSpace1's likewise, made before the rest
constinit bool g_colour_tried = false;

// SetColorSpace1's hook, by itself and first: beside a frame generator the swap chain shown is made, and its colour
// space named, within a tenth of a second of the first one (D463). Without it the colours go by the display, as before,
// so a refusal ends nothing.
void hook_colour(const grace_host_fn (&render)[kRenderHooks]) noexcept {
  g_colour_tried = true;
  const grace_host_fn function = render[GRACE_HOST_HOOK_SET_COLOR_SPACE1];
  int same = 0;
  for (const grace_host_fn other : render) {
    same += other == function ? 1 : 0;
  }
  if (function == nullptr || same != 1) {
    log_line("SetColorSpace1 is not hooked: it is no function of its own here");
    return;
  }
  // SAFETY: as in install(): the detour has its target's exact signature, and the target is the runtime's.
  const Hook hook = {HookName::set_color_space1, reinterpret_cast<void*>(function),
                     reinterpret_cast<void*>(&set_color_space1_detour), reinterpret_cast<void**>(&g_set_color_space1),
                     nullptr};
  hooks_input::pin_module_of(hook.target);
  lead::tell(name_of(hook.name), lead::of(hook.target));
  if (const char* const why = make_hooks(&hook, 1)) {
    log_line("%s: on Automatic, HDR goes by the display", why);
    return;
  }
  g_colour_since.store(GetTickCount64(), std::memory_order_relaxed);
  // SAFETY: the function's address as a number, compared with a swap chain's own (note_colour_of).
  g_colour_function.store(reinterpret_cast<std::uintptr_t>(hook.target), std::memory_order_relaxed);
  g_colour_live.store(true, std::memory_order_release);
  g_colour = hook;
}

void install(const grace_host_fn (&render)[kRenderHooks], const hooks_input::Targets& input_targets,
             HWND window) noexcept {
  if (state::hook_install_runs.fetch_add(1, std::memory_order_acq_rel) != 0) {
    return;  // once per process: D72's mutex lets one copy here, and this guard lets it here once
  }
  if (!g_colour_tried) {
    hook_colour(render);
  }
  constexpr int kDrawHooks = kRenderHooks - 1;  // without SetColorSpace1's, made by itself just now
  // SAFETY: each detour has its target's exact signature; MinHook stores each trampoline in the matching original, a
  // function-pointer variable of the right type.
  const Hook render_hooks[kDrawHooks] = {
      {HookName::present, nullptr, reinterpret_cast<void*>(&present_detour), reinterpret_cast<void**>(&g_present),
       nullptr},
      {HookName::present1, nullptr, reinterpret_cast<void*>(&present1_detour), reinterpret_cast<void**>(&g_present1),
       nullptr},
      {HookName::resize_buffers, nullptr, reinterpret_cast<void*>(&resize_buffers_detour),
       reinterpret_cast<void**>(&g_resize_buffers), nullptr},
      {HookName::resize_buffers1, nullptr, reinterpret_cast<void*>(&resize_buffers1_detour),
       reinterpret_cast<void**>(&g_resize_buffers1), nullptr},
      {HookName::execute_command_lists, nullptr, reinterpret_cast<void*>(&execute_command_lists_detour),
       reinterpret_cast<void**>(&g_execute_command_lists), nullptr}};
  Hook table[kMaxHooks] = {};
  int count = 0;
  for (int i = 0; i < kDrawHooks; ++i) {
    if (render[i] == nullptr) {
      give_up("a hook target was not found");
      return;
    }
    table[count] = render_hooks[i];
    // SAFETY: the target is a function of the runtime's, read from a vtable by hooks_vtable.c.
    table[count++].target = reinterpret_cast<void*>(render[i]);
    // Its module stays loaded for the session (L8), as the input half's do: ExecuteCommandLists lives in the runtime's
    // core DLL, which d3d12.dll loads itself and could otherwise unload and load again elsewhere.
    hooks_input::pin_module_of(table[count - 1].target);
  }
  for (int slot = 0; slot < hooks_input::kDirectInputTargets; ++slot) {
    if (input_targets.get_device_state[slot] != nullptr) {
      table[count++] = Hook{HookName::get_device_state, input_targets.get_device_state[slot],
                            hooks_input::get_device_state_detour(slot), hooks_input::get_device_state_original(slot),
                            nullptr};
    }
  }
  for (int slot = 0; slot < hooks_input::kXInputDlls; ++slot) {
    if (input_targets.xinput_get_state[slot] != nullptr) {
      table[count++] = Hook{HookName::xinput_get_state, input_targets.xinput_get_state[slot],
                            hooks_input::xinput_detour(slot), hooks_input::xinput_original(slot),
                            hooks_input::kXInputNamesNarrow[slot]};
    }
  }
  for (int i = 0; i < count; ++i) {
    for (int j = 0; j < i; ++j) {
      if (table[i].target == table[j].target) {
        give_up("two hook targets share one address");
        return;
      }
    }
  }
  for (int i = 0; i < count; ++i) {
    lead::tell(name_of(table[i].name), lead::of(table[i].target));  // who is there before GraceUI (D86, D457)
  }
  log_drain();
  for (int i = 0; i < count; ++i) {
    if (table[i].name == HookName::present) {
      const bool jump = lead::starts_with_jump(table[i].target);
      g_present_prologue.store(jump ? 2u : 1u, std::memory_order_relaxed);
      if (jump) {
        log_line("Present already starts with a jump: another overlay may have hooked it first (D86); GraceUI hooks "
                 "it all the same");
      }
    }
  }
  if (const char* const why = make_hooks(table, count)) {
    give_up(why);
    return;
  }
  std::uint32_t dinput_hooks = 0;
  std::uint32_t xinput_hooks = 0;
  for (int i = 0; i < count; ++i) {
    g_installed[i] = table[i];
    dinput_hooks += table[i].name == HookName::get_device_state ? 1u : 0u;
    xinput_hooks += table[i].name == HookName::xinput_get_state ? 1u : 0u;
  }
  std::uint32_t factory_hooks = 0;
  for (const Hook& hook : g_factory) {
    if (hook.target != nullptr) {
      g_installed[count++] = hook;
      ++factory_hooks;
    }
  }
  const int colour = g_colour.target != nullptr ? 1 : 0;
  if (colour != 0) {
    g_installed[count++] = g_colour;
  }
  // The filter on the game's window procedure, once (D125). Without it the render half still runs, but no holder can
  // have input (the input half answers not_now).
  const bool filtered = hooks_input::filter_window(window);
  if (filtered) {
    g_installed[count++] = Hook{HookName::window_procedure, nullptr, nullptr, nullptr, nullptr};
  }
  g_installed_count.store(count, std::memory_order_release);
  state::render_hooks.store(static_cast<std::uint32_t>(kDrawHooks + colour), std::memory_order_relaxed);
  state::dinput_hooks.store(dinput_hooks, std::memory_order_relaxed);
  state::xinput_hooks.store(xinput_hooks, std::memory_order_relaxed);
  state::hooks_installed.store(static_cast<std::uint32_t>(count), std::memory_order_relaxed);
  state::init_step.store(7, std::memory_order_release);  // done (D220), before the host reads as hooked
  state::host.store(HostState::hooked, std::memory_order_release);
  log_line("%d hooks installed: the render half's %d, GetDeviceState %u, XInputGetState %u, the window procedure %u, the "
           "DXGI factory's %u",
           count, kDrawHooks + colour, dinput_hooks, xinput_hooks, filtered ? 1u : 0u, factory_hooks);
  for (int i = 0; i < count; ++i) {
    if (g_installed[i].module != nullptr) {
      log_line("XInputGetState hooked in %s", g_installed[i].module);
    }
  }
}

// ---- GraceUI's own thread, after the init (D120 as amended).

constinit HANDLE g_wake = nullptr;  // an auto-reset event, made before the thread starts; never closed

// The window filter follows the bound swap chain's window (M2), if that is not the one filtered.
void move_filter() noexcept {
  if (state::host.load(std::memory_order_acquire) != HostState::hooked) {
    return;  // the install is not done (a Present may come between the hooks' enabling and the filter): left for later
  }
  if (state::render_off.load(std::memory_order_acquire)) {
    g_window_wanted.store(nullptr, std::memory_order_release);
    return;  // nothing is drawn, and input is off: no window needs the filter now
  }
  const HWND wanted = g_window_wanted.exchange(nullptr, std::memory_order_acq_rel);
  if (wanted == nullptr || (wanted == input::window() && input::window_filtered()) || !IsWindow(wanted) ||
      !window_of_this_process(wanted)) {
    return;
  }
  const bool first = !input::window_filtered();
  if (!hooks_input::filter_window(wanted) || !first) {
    return;
  }
  // The first filter could not be made (a console's window, M2): this one is the window procedure's hook.
  const int count = g_installed_count.load(std::memory_order_acquire);
  if (count < kMaxHooks + 1) {
    g_installed[count] = Hook{HookName::window_procedure, nullptr, nullptr, nullptr, nullptr};
    g_installed_count.store(count + 1, std::memory_order_release);
    state::hooks_installed.fetch_add(1, std::memory_order_relaxed);
  }
}

// ---- The depth trial's two hooks (G59, D552; hooks_depth.h): made the first time the player has it on and a frame is
// shown, by the same one loop, and then there for good like the rest; null, or why there are none.
constinit bool g_depth_hooked = false;

const char* hook_depth(ID3D12Device* device) noexcept {
  if (beside_mod()) {
    return "another mod stands between the game and Direct3D";  // its objects are not the ones to listen to (D457)
  }
  if (g_depth_hooked) {
    return nullptr;
  }
  grace_host_fn targets[GRACE_HOST_DEPTH_HOOKS] = {};
  if (grace_host_read_depth_targets(device, targets) == 0) {
    return "Direct3D made no command list to read its functions from";
  }
  const grace_host_fn view = targets[GRACE_HOST_HOOK_CREATE_DEPTH_STENCIL_VIEW];
  const grace_host_fn barrier = targets[GRACE_HOST_HOOK_RESOURCE_BARRIER];
  // SAFETY: as in install(): each detour has its target's exact signature, and the targets are the runtime's.
  const Hook table[kDepthHooks] = {{HookName::create_depth_stencil_view, reinterpret_cast<void*>(view),
                                    reinterpret_cast<void*>(&hooks_depth::create_depth_stencil_view_detour),
                                    reinterpret_cast<void**>(&hooks_depth::create_depth_stencil_view), nullptr},
                                   {HookName::resource_barrier, reinterpret_cast<void*>(barrier),
                                    reinterpret_cast<void*>(&hooks_depth::resource_barrier_detour),
                                    reinterpret_cast<void**>(&hooks_depth::resource_barrier), nullptr}};
  for (const Hook& hook : table) {
    hooks_input::pin_module_of(hook.target);
    lead::tell(name_of(hook.name), lead::of(hook.target));
  }
  const int count = g_installed_count.load(std::memory_order_acquire);
  if (view == nullptr || barrier == nullptr || view == barrier || count + kDepthHooks > kMaxHooks + 1) {
    return "its two functions are not functions of their own here";
  }
  if (const char* const why = make_hooks(table, kDepthHooks)) {
    return why;
  }
  g_depth_hooked = true;
  for (int i = 0; i < kDepthHooks; ++i) {
    g_installed[count + i] = table[i];
  }
  g_installed_count.store(count + kDepthHooks, std::memory_order_release);
  state::hooks_installed.fetch_add(kDepthHooks, std::memory_order_relaxed);
  return nullptr;
}

void follow_depth() noexcept {
  if (ID3D12Device* const device = hooks_depth::take_device()) {
    hooks_depth::begin(hook_depth(device));
    device->Release();
  }
  hooks_depth::serve();
  depth_read::serve();
}

// ---- Beside another mod in D3D12CreateDevice: GraceUI's own thread's part (G50, D457).

constinit HWND g_beside_window = nullptr;       // the game's window, as the init found it
constinit ULONGLONG g_beside_since = 0;         // when the wait for the swap chain began, then when it was hooked
constinit std::uint32_t g_beside_told = 0;      // lines said since
constinit ULONGLONG g_beside_other_at = 0;      // when another mod's swap chain was first made, until said or passed
constexpr ULONGLONG kBesideLate = 30'000;       // ms without a swap chain before the log says what that means (EST)
constexpr ULONGLONG kBesideOwn = 2'000;         // ms after another mod's in which one of DXGI's own should come (EST)
constexpr ULONGLONG kBesideStep = 5'000;        // ms between the first minute's lines (EST)
constexpr std::uint32_t kBesideLines = 12;
constinit std::atomic<NoPicture> g_no_picture{NoPicture::none};

// The factory's two functions hooked: null, or why they could not be. DXGI's
// own, which every swap chain on a window comes of, whoever asks for it (D459); and, where another mod's stand before
// them, those too, as 0.2.168 had them: they show who asked, and what they answer may say what it stands before.
const char* hook_factory() noexcept {
  dxgi::FactoryFunctions functions;
  if (!dxgi::read_factory(functions)) {
    return "the DXGI factory's functions could not be read";
  }
  // SAFETY: each detour has its target's exact signature, as in install(): a COM method of the factory's.
  const Hook detours[2][GRACE_HOST_FACTORY_HOOKS] = {
      {{HookName::create_swap_chain, nullptr, reinterpret_cast<void*>(&create_swap_chain_detour<Layer::dxgi>),
        reinterpret_cast<void**>(&g_create_swap_chain[0]), nullptr},
       {HookName::create_swap_chain_for_hwnd, nullptr,
        reinterpret_cast<void*>(&create_swap_chain_for_hwnd_detour<Layer::dxgi>),
        reinterpret_cast<void**>(&g_create_swap_chain_for_hwnd[0]), nullptr}},
      {{HookName::create_swap_chain, nullptr, reinterpret_cast<void*>(&create_swap_chain_detour<Layer::mods>),
        reinterpret_cast<void**>(&g_create_swap_chain[1]), nullptr},
       {HookName::create_swap_chain_for_hwnd, nullptr,
        reinterpret_cast<void*>(&create_swap_chain_for_hwnd_detour<Layer::mods>),
        reinterpret_cast<void**>(&g_create_swap_chain_for_hwnd[1]), nullptr}}};
  Hook table[kFactoryHooks] = {};
  int count = 0;
  const auto add = [&](const Hook& detour, grace_host_fn function) {
    // SAFETY: the target is a function of the runtime's or the mod's, read from a vtable by hooks_vtable.c, or of
    // dxgi.dll's by its own file.
    void* const target = reinterpret_cast<void*>(function);
    for (int i = 0; i < count; ++i) {
      if (table[i].target == target) {
        return;
      }
    }
    table[count] = detour;
    table[count++].target = target;
    hooks_input::pin_module_of(target);
    lead::tell(name_of(detour.name), lead::of(target));
  };
  const bool found = functions.own[0] != nullptr;
  if (found) {
    log_line("DXGI's own functions that make a swap chain: %s", functions.own_from);
    for (int i = 0; i < GRACE_HOST_FACTORY_HOOKS; ++i) {
      add(detours[0][i], functions.own[i]);
    }
  } else {
    log_line("DXGI's own functions that make a swap chain were not found: another mod's stand before them");
  }
  for (int i = 0; i < GRACE_HOST_FACTORY_HOOKS; ++i) {
    if (functions.called[i] == nullptr || (i > 0 && functions.called[i] == functions.called[i - 1])) {
      if (found) {
        break;  // DXGI's own are enough
      }
      return "the DXGI factory's functions could not be told apart";
    }
    add(detours[1][i], functions.called[i]);
  }
  log_drain();
  if (const char* const why = make_hooks(table, count)) {
    return why;
  }
  for (int i = 0; i < count; ++i) {
    g_factory[i] = table[i];
  }
  state::factory_hooks.store(static_cast<std::uint32_t>(count), std::memory_order_release);
  return nullptr;
}

void install_from(const Made& made) noexcept {
  g_watch_made.store(false, std::memory_order_release);
  g_no_picture.store(NoPicture::none, std::memory_order_relaxed);
  hook_colour(made.targets);  // before all else: the call that made this swap chain waits for it (D471)
  if (g_colour_settled != nullptr) {
    SetEvent(g_colour_settled);
  }
  hooks_input::Targets input_targets;
  state::init_step.store(5, std::memory_order_release);
  hooks_input::find_targets(input_targets);
  state::init_step.store(6, std::memory_order_release);
  install(made.targets, input_targets, g_beside_window);
  g_beside_since = GetTickCount64();
  g_beside_told = 0;
}

// The swap chains made since the last look, each said, also once the hooks are in; the first of DXGI's own that is
// usable gives them. Another mod's never does: what is drawn on a stand-in may never be seen, and a menu that opened
// there would hold the player's input unseen (the owner's run of 2026-12-25, 00:11).
void follow_made() noexcept {
  if (g_beside_since == 0) {
    return;
  }
  for (; g_made_read < kMadeKept && g_made[g_made_read].ready.load(std::memory_order_acquire); ++g_made_read) {
    const Made& made = g_made[g_made_read];
    char caller[lead::kNameBytes];
    lead::module_of(made.caller, caller, sizeof caller);
    log_line("a swap chain was made: %u x %u, %u buffers, format %u, asked for by %s, call %u deep; %s%s", made.width,
             made.height, made.buffers, static_cast<unsigned>(made.format), caller[0] != '\0' ? caller : "no DLL",
             made.depth,
             made.stands_before ? (made.own ? "a stand-in before DXGI's own" : "a stand-in before another")
                                : (made.own ? "DXGI's own" : "another mod's"),
             made.usable ? "" : "; not for GraceUI");
    log_drain();
    if (!made.usable || !g_watch_made.load(std::memory_order_acquire)) {
      continue;
    }
    if (made.own) {
      g_beside_other_at = 0;
      install_from(made);
    } else if (g_beside_other_at == 0) {
      g_beside_other_at = GetTickCount64();
    }
  }
}

// How long GraceUI's thread may sleep beside such a mod: until its next line, for the first minute; INFINITE otherwise.
DWORD beside_wait_ms() noexcept {
  if (g_beside_since == 0) {
    return INFINITE;
  }
  if (g_beside_other_at != 0 && g_beside_told == 0) {
    const ULONGLONG waited = GetTickCount64() - g_beside_other_at;
    return waited >= kBesideOwn ? 1 : static_cast<DWORD>(kBesideOwn - waited);
  }
  const ULONGLONG next = g_watch_made.load(std::memory_order_relaxed) ? (g_beside_told == 0 ? kBesideLate : 0)
                         : g_beside_told < kBesideLines               ? (g_beside_told + 1) * kBesideStep
                                                                      : 0;
  if (next == 0) {
    return INFINITE;
  }
  const ULONGLONG passed = GetTickCount64() - g_beside_since;
  return passed >= next ? 1 : static_cast<DWORD>(next - passed);
}

// The lines that say how the start goes on, so that a log that stops says when (D457).
void tell_beside() noexcept {
  if (g_beside_since == 0) {
    return;
  }
  const ULONGLONG passed = GetTickCount64() - g_beside_since;
  if (g_watch_made.load(std::memory_order_relaxed)) {
    if (g_beside_told == 0 && g_beside_other_at != 0) {
      if (GetTickCount64() - g_beside_other_at >= kBesideOwn) {
        g_beside_told = 1;
        g_no_picture.store(NoPicture::hidden, std::memory_order_relaxed);
        log_line("the game's swap chain is another mod's stand-in, and none of DXGI's own was seen under it: GraceUI "
                 "shows nothing in game");
      }
    } else if (g_beside_told == 0 && passed >= kBesideLate) {
      g_beside_told = 1;
      g_no_picture.store(NoPicture::not_seen, std::memory_order_relaxed);
      log_line("no swap chain of the game's was made in %llu s: if the game made it before GraceUI started, GraceUI "
               "shows nothing in game until it makes another",
               static_cast<unsigned long long>(passed / 1000));
    }
    return;
  }
  if (g_beside_told < kBesideLines && passed >= (g_beside_told + 1) * kBesideStep) {
    ++g_beside_told;
    log_line("%llu s after the hooks: %llu Present calls (generated frames count too), %llu frames GraceUI drew, %llu "
             "left out while the GPU had its last ones",
             static_cast<unsigned long long>(passed / 1000),
             static_cast<unsigned long long>(state::presents.load(std::memory_order_relaxed)),
             static_cast<unsigned long long>(state::frames_drawn.load(std::memory_order_relaxed)),
             static_cast<unsigned long long>(state::frames_skipped_busy.load(std::memory_order_relaxed)));
  }
}

[[noreturn]] void serve() noexcept {
  for (;;) {
    if (g_wake != nullptr) {
      // About once a second by itself while the browser view's server runs: its commands' deadlines (D169); in a test
      // build, at least once in each of the heap guard's periods (D235).
#if defined(GRACEUI_TEST_EXPORTS)
      const DWORD idle = draw_alloc::check_period_ms();
#else
      const DWORD idle = INFINITE;
#endif
      // While the menu waits on a deadline of the open page's (D274), until then.
      const DWORD timer = menu::wants_timer() ? menu::timer_wait_ms() : 1000;
      // A capture under way (D369): every 16 ms, to follow its phases and its fence.
      const DWORD wait = capture::busy() ? 16 : spaces::wants_timer() || menu::wants_timer() ? timer : idle;
      // The game's cursor looked at while a holder has the mouse (D442).
      const DWORD look = input::cursor_wait_ms();
      const DWORD pad = lists::wait_ms();  // a list's sticks and held directions (D520)
      WaitForSingleObject(g_wake, std::min({look != 0 ? std::min(wait, look) : wait, pad != 0 ? pad : INFINITE, beside_wait_ms(),
                                            frame_times::wait_ms(), hooks_depth::wait_ms(), depth_read::wait_ms()}));
    } else {
      Sleep(50);
    }
#if defined(GRACEUI_TEST_EXPORTS)
    draw_alloc::check_heap_when_due();
#endif
    log_drain();
    follow_made();  // beside another mod (D457): the rest of the hooks, once the game has made its swap chain
    tell_beside();
    frame_times::serve();
    follow_depth();
    session::begin_notices();
    input::follow_cursor();  // first: a grant's or a close's confinement, in the order they came (G46 §3.5)
    draw::serve_bake();
    standing::serve();  // the room a panel in the world is drawn in, at its first place (D519)
    draw::make_maps();      // the maps', the pictures' and the sheets' textures (D525)
    draw::serve_present();  // the mods whose on_present callbacks the present thread suspended (D259)
    capture::serve();       // the mods' pictures: their objects made, their pixels read and written (D369)
    move_filter();
    spaces::serve();  // the spaces and the browser view's server (D169), before the menu reads GraceUI's settings
    menu::serve();    // the menu's layout and commands (D167)
    lists::serve();   // the lists drawn on the mods' panels, and their holder's input (D520)
    steam::follow_holder();  // a Steam keyboard closes once its holder no longer holds input (D276, invariant 7)
    log_drain();
  }
}

// GraceUI's thread where there is no game (D408): the pages' service, the pictures their mods forget and the log,
// until stop_serving ends it, after which it does nothing more for the life of the process.
[[noreturn]] void serve_alone() noexcept {
  while (!spaces::stopped()) {
    if (g_wake != nullptr) {
#if defined(GRACEUI_TEST_EXPORTS)
      const DWORD idle = draw_alloc::check_period_ms();
#else
      const DWORD idle = INFINITE;
#endif
      WaitForSingleObject(g_wake, spaces::wants_timer() ? 1000 : idle);
    } else {
      Sleep(50);
    }
#if defined(GRACEUI_TEST_EXPORTS)
    draw_alloc::check_heap_when_due();
#endif
    log_drain();
    capture::serve();
    spaces::serve();
    log_drain();
  }
  spaces::tell_stopped();
  for (;;) {
    Sleep(INFINITE);
  }
}

double seconds_since_start() noexcept {
  FILETIME created{};
  FILETIME exited{};
  FILETIME kernel{};
  FILETIME user{};
  FILETIME now{};
  if (!GetProcessTimes(GetCurrentProcess(), &created, &exited, &kernel, &user)) {
    return 0;
  }
  GetSystemTimeAsFileTime(&now);
  const auto of = [](const FILETIME& t) { return (static_cast<std::int64_t>(t.dwHighDateTime) << 32) | t.dwLowDateTime; };
  return static_cast<double>(of(now) - of(created)) / 1e7;
}

void run_init() noexcept {
  // The anti-cheat check ran in the first request, before this thread started (D133); in its notice-only mode the
  // hooks go in all the same, input off from the start (D88).
  const auto step = [](std::uint32_t n) { state::init_step.store(n, std::memory_order_release); };
  step(1);
  if (state::serve_only()) {
    folder::check();
    log_line("GraceUI serves its mods' pages alone: this process is not the game (D408)");
    state::host.store(HostState::serving, std::memory_order_release);
    step(7);
    return;
  }
  GRACE_SAY("the start: %.1f s after the game's process began", seconds_since_start());
  folder::check();          // GraceUI's own files against graceui.toml, before any is read (§2.9's table, D335)
  atlas::load_own_fonts();  // GraceUI's notices' face, read here so that warm-up reads no file (§3.16)
  step(2);
  GRACE_SAY("the start: waiting for the game's window");
  const HWND window = wait_for_game_window();
  if (window == nullptr) {
    give_up("no window of this process appeared within 120 s");
    return;
  }
  step(3);
  GRACE_SAY("the start: the game has a window, %.1f s after its process began", seconds_since_start());
  lead::tell_modules();
  log_drain();
  if (!grace_host_bind_d3d()) {
    give_up("Direct3D 12, DXGI or the shader compiler (d3dcompiler_47.dll) could not be found in System32");
    return;
  }
  // SAFETY: the two functions as addresses, to see where they lead; neither is called through them.
  const lead::Lead device = lead::of(reinterpret_cast<const void*>(grace_host_create_device_function()));
  lead::tell("D3D12CreateDevice", device);
  lead::tell("CreateDXGIFactory1", lead::of(reinterpret_cast<const void*>(grace_host_create_factory_function())));
  if (lead::another_stands_in(device)) {
    // G50, D457: a device of GraceUI's own would set that mod up a second time, perhaps while the game's own device is
    // being made (the owner's crash beside ERSS): none is made, now or later.
    GRACE_SAY("the start: another mod stands in D3D12CreateDevice, so GraceUI makes no device of its own and waits for "
              "the game's swap chain");
    g_beside.store(true, std::memory_order_release);
    g_beside_window = window;
    g_colour_settled = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    g_watch_made.store(true, std::memory_order_release);  // before a detour can run
    if (const char* const why = hook_factory()) {
      give_up(why);
      g_watch_made.store(false, std::memory_order_release);
      return;
    }
    g_beside_since = GetTickCount64();
    step(8);
    GRACE_SAY("the start: watching for the game's swap chain");
    return;  // follow_made() goes on from here, on this same thread
  }
  // The factory's first, which need no device (G52, D468): the game may make its swap chain at any moment from here.
  g_colour_settled = CreateEventW(nullptr, TRUE, FALSE, nullptr);
  if (const char* const why = hook_factory()) {
    log_line("%s: the game's swap chain is not seen as it is made", why);
  }
  grace_host_fn render[kRenderHooks] = {};
  step(4);
  GRACE_SAY("the start: reading the hook targets from a device and swap chain of GraceUI's own");
  t_probing = true;
  const bool found = grace_host_read_hook_targets(render) != 0;
  t_probing = false;
  if (found) {
    hook_colour(render);  // before all else: a call of the game's may be waiting for it
  }
  if (g_colour_settled != nullptr) {
    SetEvent(g_colour_settled);
  }
  if (!found) {
    long result = 0;
    const char* const made = grace_host_probe_step(&result);
    log_line("the start: %s could not be made (0x%08lx)", made, static_cast<unsigned long>(result));
    give_up("the hook targets could not be read from a Direct3D 12 swap chain of GraceUI's own");
    return;
  }
  hooks_input::Targets input_targets;
  step(5);
  GRACE_SAY("the start: reading the input half's");
  hooks_input::find_targets(input_targets);
  step(6);
  GRACE_SAY("the start: installing the hooks");
  install(render, input_targets, window);  // 7 once it has hooked; a give-up in it leaves 6
}

}  // namespace

DWORD WINAPI init_thread_main(LPVOID) noexcept {
  try {
    run_init();
  } catch (...) {
    give_up("an exception in the init thread");
  }
  if (state::serve_only()) {
    serve_alone();
  }
  serve();  // whatever the init's outcome: the log still reaches the debugger
}

bool prepare_wake() noexcept {
  g_wake = CreateEventW(nullptr, FALSE, FALSE, nullptr);
  return g_wake != nullptr;
}

grace::view::GameSpace game_space(IDXGISwapChain3* chain) noexcept {
  std::uint32_t word = 0;
  UINT size = sizeof word;
  if (chain == nullptr || FAILED(chain->GetPrivateData(kColourId, &size, &word)) || size != sizeof word) {
    return grace::view::GameSpace::unknown;
  }
  // PQ over BT.2020, full or studio range: HDR10. Every other colour space of a 10-bit buffer is drawn in SDR.
  return word == DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020 + 1u ||
                 word == DXGI_COLOR_SPACE_RGB_STUDIO_G2084_NONE_P2020 + 1u
             ? grace::view::GameSpace::hdr10
             : grace::view::GameSpace::sdr;
}

bool take_game_space_said() noexcept {
  return g_colour_said.load(std::memory_order_relaxed) && g_colour_said.exchange(false, std::memory_order_acq_rel);
}

bool beside_mod() noexcept { return g_beside.load(std::memory_order_acquire); }

NoPicture no_picture() noexcept { return g_no_picture.load(std::memory_order_relaxed); }

void wake() noexcept {
  if (g_wake != nullptr) {
    SetEvent(g_wake);
  }
}

// Whether Present and Present1 still lead to this copy's detours, as installed (proposal 0021 §3.2, D369): a hook put
// on either after GraceUI's runs before it, and may have drawn into the frame a capture would take. On GraceUI's own
// thread, at each capture; it reads code, as MinHook does, and never waits on the game.
bool present_leads_here() noexcept {
  const int count = g_installed_count.load(std::memory_order_acquire);
  bool seen = false;
  for (int i = 0; i < count; ++i) {
    const Hook& hook = g_installed[i];
    if (hook.name != HookName::present && hook.name != HookName::present1) {
      continue;
    }
    std::uint32_t jumps = 0;
    bool here = false;
    // SAFETY: the hook's target and detour as numbers: code addresses MinHook was given, read for their jumps only.
    lead::follow(reinterpret_cast<std::uintptr_t>(hook.target), reinterpret_cast<std::uintptr_t>(hook.detour), jumps,
                 here);
    if (!here) {
      return false;
    }
    seen = true;
  }
  return seen;
}

#if defined(GRACEUI_TEST_EXPORTS)
bool installed_hook(std::uint32_t index, const char*& name, const char*& module) noexcept {
  if (index >= static_cast<std::uint32_t>(g_installed_count.load(std::memory_order_acquire))) {
    return false;
  }
  name = name_of(g_installed[index].name);
  module = g_installed[index].module;
  return true;
}

std::uint32_t present_prologue() noexcept { return g_present_prologue.load(std::memory_order_relaxed); }

bool hook_lead(std::uint32_t index, bool& here, std::uint32_t& jumps, std::uintptr_t& base, char* module,
               std::uint32_t capacity) noexcept {
  if (capacity == 0 || index >= static_cast<std::uint32_t>(g_installed_count.load(std::memory_order_acquire))) {
    return false;
  }
  const Hook& hook = g_installed[index];
  std::uintptr_t end = 0;
  if (hook.name == HookName::window_procedure) {
    const void* procedure = nullptr;
    if (!hooks_input::window_lead(procedure, here)) {
      here = false;
    }
    jumps = 0;
    // SAFETY: the procedure's address as a number, to find its module.
    end = reinterpret_cast<std::uintptr_t>(procedure);
  } else {
    // SAFETY: the hook's target and detour as numbers: code addresses MinHook was given, read for their jumps only.
    end = lead::follow(reinterpret_cast<std::uintptr_t>(hook.target), reinterpret_cast<std::uintptr_t>(hook.detour),
                       jumps, here);
  }
  base = lead::module_of(end, module, capacity);
  return true;
}
#endif

}  // namespace grace::host::hooks
