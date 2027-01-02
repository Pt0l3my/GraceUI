// draw.cpp: the render path (D107; invariants 10 and 11). On the first Present of the bound swap chain once its present
// queue is known, warm-up asks GraceUI's own thread for Dear ImGui's context and the font atlas, baked with every face
// registered so far (D117, D139 as amended), and draws nothing until it is done; then this thread makes Dear ImGui's
// Win32 backend for the swap chain's window and its DX12 backend for the game's device and that queue, and uploads the
// atlas once, with every mod's texture registered so far. Then, on every frame with anything to draw, one command list draws the
// frame onto the current back buffer, layer by layer (D76: the mods' hud and panel layers, GraceUI's own drawing, the
// modal layer, the notices), and is executed on the present queue before the original Present. A texture a later mod
// registers is uploaded at the frame after, on the same queue, and drawn once its copy's fence has passed. It never
// waits for the GPU: a frame slot still in use is skipped and counted (D119). After warm-up it allocates nothing per
// frame and frees nothing: each panel's newest draw list is drawn where it lies, in its triple buffer (D137).
//
// SAFETY: the raw pointers here follow three rules. (1) Every COM object this file creates or is handed with a
// reference (the device, the queue, its own heaps, fence, allocators, lists and textures) is owned by one field and
// released once, through release() below. (2) The swap chain and its back buffers are not owned (D118): hooks.cpp binds
// a swap chain only with a live tag and calls unbind() once the tag says the swap chain has ended, and
// mark_buffers_stale() before ResizeBuffers replaces the buffers, which render() takes before it touches one, so no
// pointer into them is used after them. (3) Dear ImGui's objects (context, draw data, atlas texture) are used only
// between their creation and the next call that may replace them, on this thread; the context and the atlas, and the
// atlas's texture and upload buffer, are made by GraceUI's own thread before it stores `done` (g_bake), which this
// thread loads before it touches any of them, and GraceUI's thread never touches them again. The notices it draws are read from
// the session's newest list (session.h), which no writer touches while this thread holds it. (4) A panel's draw list is
// the reader's buffer of its triple buffer (drawlist.h), which no writer touches until this thread's next read of that
// panel: this thread moves its vertices in place to where the panel lies, and lends its vertex and index arrays to an
// ImDrawList of its own for the one RenderDrawData call that copies them, taking them back before it returns; the
// vertices have Dear ImGui's ImDrawVert layout (the static_asserts below) and the indices its ImDrawIdx. (5) A mod's
// on_present callback (D259) is called through the pointer its mod set, held between the present store's begin_frame
// and end_frame, which a mod's thread that took the hook out waits for before it frees it (present.h); the list it
// gives names arrays of the mod's that hold until it returns, read here once, for the counts it gives and only after
// they are checked against the hook's room, into that room, which was reserved for them (no allocation), and the copy
// is checked and drawn as rule (4) draws a panel's list, lent and taken back within the frame. (6) While the menu fades
// (D271), its list's vertices are copied with their alpha scaled into this thread's own fade room, which is lent in
// their place for the same RenderDrawData call; the menu's list itself is never written.
#include "draw.h"

#include <d3dcompiler.h>
#include <dxgi1_6.h>

#include <algorithm>
#include <array>
#include <climits>
#include <cmath>
#include <atomic>
#include <cfloat>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <type_traits>
#include <utility>
#include <vector>

#include "counters.h"
#include "depth_read.h"
#include "desktop.h"
#include "display.h"
#include "draw_alloc.h"
#include "draw_atlas.h"
#include "draw_capture.h"
#include "frame_times.h"
#include "grace/abi/panels.h"
#include "grace/abi/present.h"
#include "grace/abi/registry.h"
#include "grace/draw/pointer.h"
#include "grace/draw/tessellate.h"
#include "grace/draw/front.h"
#include "grace/draw/world.h"
#include "grace/tokens.h"
#include "grace/view/display.h"
#include "grace/view/hdr.h"
#include "imgui.h"
#include "imgui_impl_dx12.h"
#include "imgui_impl_win32.h"
#include "imgui_internal.h"  // ImFontAtlasBuildMain: the atlas baked once, before the first frame (D117)
#include "hooks.h"
#include "hooks_dxgi.h"
#include "hooks_lead.h"
#include "hooks_vtable.h"
#include "input.h"
#include "log.h"
#include "menu.h"
#include "session.h"
#include "standing.h"

#if defined(GRACEUI_TEST_EXPORTS)
#include "graceui_test.h"
#endif

namespace grace::host {

// Dear ImGui's failed assertions end here (grace_imconfig.h, D121); hooks.cpp catches the exception at the detour.
[[noreturn]] void imgui_assert_failed(const char* expression, int line) { throw ImGuiAssertion{expression, line}; }

namespace draw {
namespace {

// Frames GraceUI may have on the GPU at once (EST, D119), as many as the DX12 backend's. A frame generator shows several
// for each of the game's, one straight after another (D459): one without the menu would be a flicker.
constexpr UINT kSlots = 8;
constexpr UINT kMaxBuffers = DXGI_MAX_SWAP_CHAIN_BUFFERS;
// The shader-visible heap: the atlas, then one descriptor for each texture slot (1 + its slot), then the DX12 backend's.
constexpr UINT kTextureDescriptors = grace::abi::kMaxTextures;
// Then two for each of GraceUI's map textures (D304) and the picture batch's (D371): the one drawn, and the next while
// it is copied.
constexpr UINT kMapDescriptors = 2 * kTextureSlots;
// Then GraceUI's own frame, read by the HDR composite (D321).
constexpr UINT kFrameDescriptor = 1 + kTextureDescriptors + kMapDescriptors;
constexpr UINT kFrontDescriptors = kFrameDescriptor + 1 + 16;  // then what stands before each screen, for each slot (D551)
constexpr UINT kSrvDescriptors = kFrontDescriptors + kSlots * grace::abi::kMaxPanels;

// A panel's vertices and indices are drawn as they lie (SAFETY (4)): GraceUI's vertex is Dear ImGui's.
static_assert(sizeof(GraceUiDrawVert) == sizeof(ImDrawVert) && offsetof(GraceUiDrawVert, x) == offsetof(ImDrawVert, pos) &&
              offsetof(GraceUiDrawVert, u) == offsetof(ImDrawVert, uv) &&
              offsetof(GraceUiDrawVert, colour) == offsetof(ImDrawVert, col));
static_assert(std::is_same_v<ImDrawIdx, std::uint16_t>, "D76's u16 indices are Dear ImGui's default ImDrawIdx");

// Notices (D134, §3.8): Grace's toasts at the top right, oldest first, above everything: a ground.2 card with a rule
// border and 4 px corners, a 3 px accent in gold, ember or rot (ember and rot with their icon, D25), and ink.hi text in
// Noto Sans 15 on 22 px lines (Dear ImGui's own font where GraceUI's fonts folder lacks it), at most 3 lines.
constexpr float kNoticeMargin = 12.0f;
constexpr float kNoticeWidth = 300.0f;
constexpr float kNoticeAccent = 3.0f;
constexpr float kNoticePadX = 12.0f;
constexpr float kNoticePadY = 8.0f;
constexpr float kNoticeGap = 6.0f;
constexpr float kNoticeRadius = grace::tokens::radius::card;
constexpr float kNoticeIcon = 12.0f;
constexpr float kNoticeIconGap = 6.0f;
constexpr int kNoticeLines = 3;
constexpr std::uint32_t kNoticesDrawn = 5;

constexpr ImU32 opaque(std::uint32_t rgb) noexcept {
  return (0xFFu << IM_COL32_A_SHIFT) | (((rgb >> 16) & 0xFFu) << IM_COL32_R_SHIFT) |
         (((rgb >> 8) & 0xFFu) << IM_COL32_G_SHIFT) | ((rgb & 0xFFu) << IM_COL32_B_SHIFT);
}
// The Grace theme's tokens (tokens/grace.toml, D157): ground.2, ink.hi, the three accents, and rule over ground.2.
constexpr const grace::tokens::Palette& kTokens = grace::tokens::kGrace.colour;
constexpr std::uint32_t kGround2 = kTokens.ground_2.rgb();
constexpr std::uint32_t kInkHigh = kTokens.ink_hi.rgb();
constexpr std::uint32_t kGold = kTokens.gold.rgb();
constexpr std::uint32_t kEmber = kTokens.ember.rgb();
constexpr std::uint32_t kRot = kTokens.rot.rgb();
constexpr std::uint32_t kRule = grace::tokens::over(kTokens.rule, kTokens.ground_2).rgb();
constexpr ImU32 kAccents[] = {opaque(kGold), opaque(kEmber), opaque(kRot)};  // by GRACEUI_TONE_*

#if defined(GRACEUI_TEST_EXPORTS)
static_assert(kNoticeMargin == GRACEUI_TEST_NOTICE_MARGIN && kNoticeWidth == GRACEUI_TEST_NOTICE_WIDTH &&
              kNoticeAccent == GRACEUI_TEST_NOTICE_ACCENT && kGround2 == GRACEUI_TEST_NOTICE_GROUND &&
              kGold == GRACEUI_TEST_NOTICE_GOLD && kEmber == GRACEUI_TEST_NOTICE_EMBER &&
              kRot == GRACEUI_TEST_NOTICE_ROT && kNoticePadY == GRACEUI_TEST_NOTICE_PAD_Y &&
              atlas::kNoticeLineHeight == GRACEUI_TEST_NOTICE_LINE,
              "graceui_test.h tells the harness where notices are drawn, and in what colours");
#endif

// The foreground draw list's room, reserved at warm-up for the most one frame draws: five notices of three lines (Dear
// ImGui reserves four vertices and six indices for every byte of a text it draws, then gives back what it did not
// use), the test panel and a holder's pointer (D178).
constexpr int kReservedVertices = 8192;
constexpr int kReservedIndices = 12288;
// The frame's draw lists, all layers, and the desktop's frames (G46): each window's, and the windowed area's.
constexpr int kFrameLists = static_cast<int>(grace::abi::kMaxPanels) + 32 + static_cast<int>(desk::kAreaChrome) + 1;

template <class T>
void release(T*& object) noexcept {
  if (object != nullptr) {
    object->Release();
    object = nullptr;
  }
}

struct Slot {
  ID3D12CommandAllocator* allocator;
  ID3D12GraphicsCommandList* list;
  UINT64 fence_value;  // the fence value signalled after this slot's last list: reusable once the fence reaches it
};

struct BackBuffer {
  ID3D12Resource* resource;  // not owned (D118)
  D3D12_CPU_DESCRIPTOR_HANDLE rtv;
};

// A mod's texture on the GPU, by its slot in the registry (registry.h): the registry holds its state, this its objects.
struct GpuTexture {
  ID3D12Resource* resource;
  ID3D12Resource* upload;  // released once its copy's fence has passed
  UINT64 copied_after;     // the fence value after its copy
  UINT64 release_after;    // once its mod has gone: the fence value after the last frame that could draw it
  bool releasing;
};

struct Renderer {
  // The bound swap chain, not owned (D118).
  IDXGISwapChain3* swap_chain;
  HWND window;
  UINT width;
  UINT height;
  UINT buffer_count;
  DXGI_FORMAT format;

  ID3D12Device* chain_device;        // one reference: the device the bound swap chain's buffers name
  ID3D12Device* device;              // one reference: the one everything here is made with, its queue's (D460)
  ID3D12CommandQueue* queue;         // one reference, once found (D116)
  ID3D12CommandQueue* retired_queue;  // a former queue, released once the fence passes retired_after
  UINT64 retired_after;

  bool ready;           // our objects, the context and both backends exist, and the atlas's upload is queued
  bool format_pending;  // the swap chain's format changed: rebuild the DX12 backend once our frames are done
  bool off;
  bool primed;          // warm-up's last frame, built and never submitted, has run (prime_frame)
  bool dx12_live;       // the DX12 backend is initialised on the device (released at the teardown, L3)
  bool teardown;        // the device was removed or changed: everything made on it is let go once no frame needs it

  ID3D12DescriptorHeap* rtv_heap;
  ID3D12DescriptorHeap* srv_heap;
  D3D12_CPU_DESCRIPTOR_HANDLE rtv_start;
  D3D12_CPU_DESCRIPTOR_HANDLE srv_cpu_start;
  D3D12_GPU_DESCRIPTOR_HANDLE srv_gpu_start;
  UINT rtv_increment;
  UINT srv_increment;
  UINT srv_used;

  ID3D12Fence* fence;
  UINT64 fence_last;
  Slot slots[kSlots];
  std::uint64_t draws;  // RenderDrawData calls since the backend's last Init: its frame index, plus one (D119)
  BackBuffer buffers[kMaxBuffers];

  ID3D12Resource* atlas;
  ID3D12Resource* atlas_upload;
  ID3D12CommandAllocator* upload_allocator;  // the atlas's upload, then each later batch of textures
  ID3D12GraphicsCommandList* upload_list;
  UINT64 upload_fence;                       // the fence value after the last batch: the list is free once it passed
  UINT64 atlas_fence;
  bool atlas_ready;
  D3D12_GPU_DESCRIPTOR_HANDLE atlas_gpu;
  GpuTexture textures[grace::abi::kMaxTextures];

  std::int64_t qpc_frequency;
  std::int64_t qpc_last;

  // The HDR path (D321): GraceUI's frame drawn into a frame of its own and composited into the back buffer.
  grace::view::DisplaySpace display;  // the colour space of the display the swap chain is on
  grace::view::GameSpace game;        // the game's picture's, as the game says (D463)
  grace::view::HdrChoice hdr;         // the path drawn now
  bool hdr_pending;                   // the path, the size or the format changed: rebuilt once our frames are done
  bool hdr_broken;                    // its shaders or objects could not be made: drawn directly for the session
  DXGI_FORMAT backend_format;         // the format the DX12 backend's pipeline states are built for
  ID3DBlob* composite_vs;
  ID3DBlob* composite_ps;
  ID3D12RootSignature* composite_root;
  ID3D12PipelineState* composite_pso;
  DXGI_FORMAT composite_format;       // the back buffer's format the composite's pipeline writes
  ID3D12Resource* frame;              // RGBA8, the back buffer's size, in PIXEL_SHADER_RESOURCE between frames
  UINT frame_width;
  UINT frame_height;
  D3D12_CPU_DESCRIPTOR_HANDLE frame_rtv;
  D3D12_GPU_DESCRIPTOR_HANDLE frame_srv;

  // What stands before a screen in the world left free of it (D551): a pipeline of GraceUI's own, whose shader is told of
  // the figure in an upload buffer, a place for each panel in each slot, mapped for good. Without one, the screen is
  // drawn whole.
  ID3DBlob* front_vs;
  ID3DBlob* front_ps;
  ID3D12RootSignature* front_root;
  ID3D12PipelineState* front_pso;
  ID3D12Resource* front_room;
  unsigned char* front_mapped;
};

constinit Renderer g{};
// The HDR path drawn now, for other threads: the menu's backdrop on GraceUI's thread (D26), and the test build.
constinit std::atomic<bool> g_hdr_now{false};
constinit std::atomic<std::uint8_t> g_hdr_path{0};
constinit std::atomic<std::uint8_t> g_display{static_cast<std::uint8_t>(grace::view::DisplaySpace::unknown)};
constinit std::atomic<std::uint8_t> g_game{static_cast<std::uint8_t>(grace::view::GameSpace::unknown)};
constinit std::atomic<float> g_paper_white{grace::view::kSrgbWhite};
constinit std::atomic<std::uint32_t> g_format{0};  // the bound swap chain's DXGI_FORMAT, for the test build

// The test build's readers see a format only with the path drawn for it: a new format waits, while its rebuild is
// pending, until the rebuild publishes both (the review of 0.2.97, D324). The menu is woken after the stores.
void publish_hdr() noexcept {
  g_hdr_path.store(static_cast<std::uint8_t>(g.hdr.path), std::memory_order_relaxed);
  g_display.store(static_cast<std::uint8_t>(g.display), std::memory_order_relaxed);
  g_game.store(static_cast<std::uint8_t>(g.game), std::memory_order_relaxed);
  g_paper_white.store(g.hdr.paper_white, std::memory_order_relaxed);
  if (!g.format_pending && !g.hdr_pending) {
    g_format.store(static_cast<std::uint32_t>(g.format), std::memory_order_relaxed);
  }
  if (g_hdr_now.exchange(g.hdr.hdr, std::memory_order_release) != g.hdr.hdr) {
    hooks::wake();  // the menu lays itself out again with its backdrop for it, if it is open (D26)
  }
}

const char* display_word(grace::view::DisplaySpace display) noexcept {
  switch (display) {
    case grace::view::DisplaySpace::hdr10: return "in HDR";
    case grace::view::DisplaySpace::sdr: return "in SDR";
    case grace::view::DisplaySpace::unknown: break;
  }
  return "unknown";
}

const char* game_word(grace::view::GameSpace game) noexcept {
  switch (game) {
    case grace::view::GameSpace::hdr10: return "HDR10";
    case grace::view::GameSpace::sdr: return "SDR";
    case grace::view::GameSpace::unknown: break;
  }
  return "not known";
}

// Warm-up's own: one ImDrawList for each panel slot, which lends itself a panel's newest list each frame, and the
// frame's draw data, which orders every list by layer. Made once, never freed.
constinit ImDrawList* g_panel_lists[grace::abi::kMaxPanels] = {};
// What stands before each panel's screen in this frame (D551), and the slot whose list is being recorded.
constinit grace::draw::FrontSeen g_fronts[grace::abi::kMaxPanels];
constinit UINT g_recording_slot = 0;
constinit ImDrawList* g_chrome_lists[desk::kAreaChrome + 1] = {};  // the desktop's frames (G46), lent as a panel's
constinit ImDrawList* g_menu_list = nullptr;  // the menu's (D167), lent its list as a panel's is
constinit ImDrawData* g_frame = nullptr;
// The menu's fade room (D271, rule 6): its vertices with their alpha scaled while it fades in or out, this thread's own,
// in the image rather than the heap. A list larger than it is not faded: shown whole as it opens, gone at once as it
// closes. Room for the longest page at the smallest Menu size (D391).
constexpr std::size_t kFadeVertices = grace::draw::kMenuVerticesMax;
constinit ImDrawVert g_fade_vertices[kFadeVertices] = {};

// The menu's vertices into the fade room, each one's alpha times the menu's, the page body's (D272) times its own too,
// what has just opened times its own and a new row's tint times its own (D325).
void fade_into(const grace::abi::DrawListData& data, const menu::Frame& frame) noexcept {
  const std::size_t count = data.vertices.size();  // within the room: build_frame checks it first
  const auto run = [count](std::uint32_t first, std::uint32_t end) {
    return std::pair<std::size_t, std::size_t>{std::min<std::size_t>(first, count),
                                               std::min<std::size_t>(std::max(end, first), count)};
  };
  const auto [body_first, body_end] = run(data.body_first, data.body_end);
  const auto [ring_first, ring_end] = run(data.ring_first, data.ring_end);  // the ring on the page, with it
  const auto [reveal_first, reveal_end] = run(data.reveal_first, data.reveal_end);
  struct Tinted {
    std::size_t first = 0;
    std::size_t end = 0;
    float alpha = 1.0f;
  };
  std::array<Tinted, grace::abi::DrawListData::kTints> tints{};
  const std::uint32_t tint_count = std::min<std::uint32_t>(data.tint_count, grace::abi::DrawListData::kTints);
  for (std::uint32_t t = 0; t < tint_count; ++t) {
    const auto [first, end] = run(data.tints[t].first, data.tints[t].end);
    tints[t] = {first, end, grace::view::tint_alpha(frame.tint_ms - data.tints[t].born_ms)};
  }
  // SAFETY: GraceUiDrawVert has ImDrawVert's layout (the static_asserts above); the list is read, never written.
  const auto* from = reinterpret_cast<const ImDrawVert*>(data.vertices.data());
  for (std::size_t i = 0; i < count; ++i) {
    ImDrawVert vertex = from[i];
    const auto a = static_cast<float>((vertex.col & IM_COL32_A_MASK) >> IM_COL32_A_SHIFT);
    const bool in_body = (i >= body_first && i < body_end) || (i >= ring_first && i < ring_end);
    float times = in_body ? frame.alpha * frame.body_alpha : frame.alpha;
    if (i >= reveal_first && i < reveal_end) {
      times *= frame.reveal_alpha;
    }
    for (std::uint32_t t = 0; t < tint_count; ++t) {
      if (i >= tints[t].first && i < tints[t].end) {
        times *= tints[t].alpha;
      }
    }
    const auto scaled = static_cast<ImU32>(a * times + 0.5f);
    vertex.col = (vertex.col & ~IM_COL32_A_MASK) | (std::min<ImU32>(scaled, 255u) << IM_COL32_A_SHIFT);
    g_fade_vertices[i] = vertex;
  }
}

// Set by the resize detours, from any thread, before ResizeBuffers replaces the bound swap chain's buffers; the render
// path takes it before it draws (mark_buffers_stale).
constinit std::atomic<bool> g_buffers_stale{false};

std::int64_t qpc_now() noexcept {
  LARGE_INTEGER now{};
  QueryPerformanceCounter(&now);
  return now.QuadPart;
}

bool fence_passed(UINT64 value) noexcept { return g.fence != nullptr && g.fence->GetCompletedValue() >= value; }

void forget_back_buffers() noexcept {
  for (BackBuffer& buffer : g.buffers) {
    buffer.resource = nullptr;
  }
}

// A present queue that is replaced is kept until GraceUI's last work on it has passed, and nothing of GraceUI's goes to
// the new queue meanwhile (render() waits, L11): one fence serves every queue (D119), and Signal sets its value rather
// than raising it, so work on two queues at once could make it read a later value before an earlier one.
void retire_queue() noexcept {
  if (g.queue == nullptr) {
    return;
  }
  if (g.retired_queue != nullptr) {
    release(g.queue);  // nothing of GraceUI's ran on it: render() has not drawn since the older one was retired
  } else {
    g.retired_queue = g.queue;
    g.retired_after = g.fence_last;
    g.queue = nullptr;
  }
  state::queue_method.store(QueueMethod::none, std::memory_order_relaxed);
}

void release_retired_queue_when_done() noexcept {
  // Before the renderer exists (no fence) nothing of GraceUI's ran on any queue.
  if (g.retired_queue != nullptr && (g.fence == nullptr || fence_passed(g.retired_after))) {
    release(g.retired_queue);
  }
}

const char* method_name(QueueMethod method) noexcept {
  switch (method) {
    case QueueMethod::swap_chain: return "the swap chain named it";
    case QueueMethod::resize1: return "the game named it in ResizeBuffers1";
    case QueueMethod::present: return "it executed inside the original Present";
    case QueueMethod::only_direct: return "the device's only direct queue seen executing";
    case QueueMethod::made: return "the call that made the swap chain gave it";
    case QueueMethod::none: break;
  }
  return "none";
}

// The DX12 backend's descriptor callbacks. The backend calls them only from its own texture path, which GraceUI never
// runs (D117), but its Init requires them; they hand out the shader-visible heap's descriptors after the atlas's.
void srv_alloc(ImGui_ImplDX12_InitInfo*, D3D12_CPU_DESCRIPTOR_HANDLE* cpu, D3D12_GPU_DESCRIPTOR_HANDLE* gpu) {
  IM_ASSERT(g.srv_used < kFrontDescriptors && "GraceUI's shader-visible heap is full");
  cpu->ptr = g.srv_cpu_start.ptr + static_cast<SIZE_T>(g.srv_used) * g.srv_increment;
  gpu->ptr = g.srv_gpu_start.ptr + static_cast<UINT64>(g.srv_used) * g.srv_increment;
  ++g.srv_used;
}

void srv_free(ImGui_ImplDX12_InitInfo*, D3D12_CPU_DESCRIPTOR_HANDLE, D3D12_GPU_DESCRIPTOR_HANDLE) {}

bool compile_shader(const char* hlsl, std::size_t length, const char* entry, const char* target, ID3DBlob** out) noexcept {
  ID3DBlob* errors = nullptr;
  const HRESULT result = D3DCompile(hlsl, length, nullptr, nullptr, nullptr, entry, target, 0, 0, out, &errors);
  release(errors);
  return SUCCEEDED(result) && *out != nullptr;
}

bool make_root(const D3D12_ROOT_SIGNATURE_DESC& desc, ID3D12RootSignature** out) noexcept {
  using Serialize = HRESULT(WINAPI*)(const D3D12_ROOT_SIGNATURE_DESC*, D3D_ROOT_SIGNATURE_VERSION, ID3DBlob**,
                                     ID3DBlob**);
  const HMODULE d3d12 = GetModuleHandleW(L"d3d12.dll");  // the game's: loaded, never loaded by GraceUI (D170)
  const FARPROC found = d3d12 != nullptr ? GetProcAddress(d3d12, "D3D12SerializeRootSignature") : nullptr;
  if (found == nullptr) {
    return false;
  }
  Serialize serialize = nullptr;
  std::memcpy(&serialize, &found, sizeof serialize);
  ID3DBlob* blob = nullptr;
  ID3DBlob* errors = nullptr;
  const HRESULT serialized = serialize(&desc, D3D_ROOT_SIGNATURE_VERSION_1, &blob, &errors);
  release(errors);
  if (FAILED(serialized) || blob == nullptr) {
    release(blob);
    return false;
  }
  const HRESULT made = g.device->CreateRootSignature(0, blob->GetBufferPointer(), blob->GetBufferSize(), IID_PPV_ARGS(out));
  release(blob);
  return SUCCEEDED(made);
}

// ---- What stands before a screen in the world (D551; grace/draw/front.h). The screen's list is drawn by a pipeline of
// GraceUI's own between two callbacks of Dear ImGui's: as the backend draws it, by the same vertices, texture and
// blending, and each pixel less solid by what of the figure covers it. Nothing of it is done for a panel with no figure
// before it. Its shaders are compiled at warm-up, its pipeline is made with the backend's own.

constexpr UINT64 kFrontBytes = (sizeof(grace::draw::FrontSeen) + 255) / 256 * 256;  // a constant buffer's own steps

bool make_front_root() noexcept {
  D3D12_DESCRIPTOR_RANGE range{};
  range.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
  range.NumDescriptors = 1;
  D3D12_DESCRIPTOR_RANGE figure{};
  figure.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_CBV;
  figure.NumDescriptors = 1;
  figure.BaseShaderRegister = 1;
  D3D12_ROOT_PARAMETER parameters[3]{};
  parameters[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;  // b0: the backend's own first two
  parameters[0].Constants.Num32BitValues = 16;
  parameters[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_VERTEX;
  parameters[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;  // t0: it sets each command's texture
  parameters[1].DescriptorTable.NumDescriptorRanges = 1;
  parameters[1].DescriptorTable.pDescriptorRanges = &range;
  parameters[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
  // b1: the figure. By a place in the heap, as the textures: a root descriptor is a ninth set of Vulkan's for Wine's own
  // Direct3D 12, which may have only eight.
  parameters[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
  parameters[2].DescriptorTable.NumDescriptorRanges = 1;
  parameters[2].DescriptorTable.pDescriptorRanges = &figure;
  parameters[2].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
  D3D12_STATIC_SAMPLER_DESC sampler{};
  sampler.Filter = D3D12_FILTER_MIN_MAG_MIP_LINEAR;
  sampler.AddressU = sampler.AddressV = sampler.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
  sampler.ComparisonFunc = D3D12_COMPARISON_FUNC_ALWAYS;
  sampler.MaxLOD = D3D12_FLOAT32_MAX;
  sampler.ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
  D3D12_ROOT_SIGNATURE_DESC desc{};
  desc.NumParameters = 3;
  desc.pParameters = parameters;
  desc.NumStaticSamplers = 1;
  desc.pStaticSamplers = &sampler;
  desc.Flags = D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT |
               D3D12_ROOT_SIGNATURE_FLAG_DENY_HULL_SHADER_ROOT_ACCESS |
               D3D12_ROOT_SIGNATURE_FLAG_DENY_DOMAIN_SHADER_ROOT_ACCESS |
               D3D12_ROOT_SIGNATURE_FLAG_DENY_GEOMETRY_SHADER_ROOT_ACCESS;
  return make_root(desc, &g.front_root);
}

bool make_front_pso() noexcept {
  const D3D12_INPUT_ELEMENT_DESC layout[] = {
      {"POSITION", 0, DXGI_FORMAT_R32G32_FLOAT, 0, offsetof(ImDrawVert, pos), D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
      {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, offsetof(ImDrawVert, uv), D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
      {"COLOR", 0, DXGI_FORMAT_R8G8B8A8_UNORM, 0, offsetof(ImDrawVert, col), D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
  };
  D3D12_GRAPHICS_PIPELINE_STATE_DESC desc{};
  desc.pRootSignature = g.front_root;
  desc.VS = {g.front_vs->GetBufferPointer(), g.front_vs->GetBufferSize()};
  desc.PS = {g.front_ps->GetBufferPointer(), g.front_ps->GetBufferSize()};
  desc.InputLayout = {layout, 3};
  // As the backend blends.
  D3D12_RENDER_TARGET_BLEND_DESC& blend = desc.BlendState.RenderTarget[0];
  blend.BlendEnable = TRUE;
  blend.SrcBlend = D3D12_BLEND_SRC_ALPHA;
  blend.DestBlend = D3D12_BLEND_INV_SRC_ALPHA;
  blend.BlendOp = D3D12_BLEND_OP_ADD;
  blend.SrcBlendAlpha = D3D12_BLEND_ONE;
  blend.DestBlendAlpha = D3D12_BLEND_INV_SRC_ALPHA;
  blend.BlendOpAlpha = D3D12_BLEND_OP_ADD;
  blend.LogicOp = D3D12_LOGIC_OP_NOOP;
  blend.RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
  desc.SampleMask = UINT_MAX;
  desc.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
  desc.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
  desc.RasterizerState.DepthClipEnable = TRUE;
  desc.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
  desc.NumRenderTargets = 1;
  desc.RTVFormats[0] = g.backend_format;
  desc.SampleDesc.Count = 1;
  return SUCCEEDED(g.device->CreateGraphicsPipelineState(&desc, IID_PPV_ARGS(&g.front_pso)));
}

bool make_front_room() noexcept {
  D3D12_HEAP_PROPERTIES heap{};
  heap.Type = D3D12_HEAP_TYPE_UPLOAD;
  D3D12_RESOURCE_DESC desc{};
  desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
  desc.Width = kFrontBytes * kSlots * grace::abi::kMaxPanels;
  desc.Height = 1;
  desc.DepthOrArraySize = 1;
  desc.MipLevels = 1;
  desc.SampleDesc.Count = 1;
  desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
  void* mapped = nullptr;
  const D3D12_RANGE none{0, 0};
  if (FAILED(g.device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc, D3D12_RESOURCE_STATE_GENERIC_READ,
                                               nullptr, IID_PPV_ARGS(&g.front_room))) ||
      FAILED(g.front_room->Map(0, &none, &mapped))) {
    return false;
  }
  g.front_mapped = static_cast<unsigned char*>(mapped);
  for (UINT i = 0; i < kSlots * grace::abi::kMaxPanels; ++i) {
    D3D12_CONSTANT_BUFFER_VIEW_DESC view{};
    view.BufferLocation = g.front_room->GetGPUVirtualAddress() + kFrontBytes * i;
    view.SizeInBytes = static_cast<UINT>(kFrontBytes);
    D3D12_CPU_DESCRIPTOR_HANDLE cpu = g.srv_cpu_start;
    cpu.ptr += static_cast<SIZE_T>(kFrontDescriptors + i) * g.srv_increment;
    g.device->CreateConstantBufferView(&view, cpu);
  }
  return true;
}

void release_front() noexcept {
  release(g.front_pso);
  release(g.front_root);
  g.front_mapped = nullptr;
  release(g.front_room);
}

// With the backend's own pipeline states, for the format they are made for; nothing of an older one is on the GPU then.
void make_front() noexcept {
  release(g.front_pso);
  if ((g.front_vs == nullptr && !compile_shader(grace::draw::kFrontHlsl, grace::draw::kFrontHlslLength, "vs_main", "vs_5_0",
                                                &g.front_vs)) ||
      (g.front_ps == nullptr && !compile_shader(grace::draw::kFrontHlsl, grace::draw::kFrontHlslLength, "ps_main", "ps_5_0",
                                                &g.front_ps)) ||
      (g.front_root == nullptr && !make_front_root()) || (g.front_room == nullptr && !make_front_room()) ||
      !make_front_pso()) {
    release_front();
    log_line("what stands before a screen in the world can't be left free of it: its drawing could not be made");
  }
}

// Between the lists of the frame, as the backend records them: a screen with something before it from here on.
void front_begins(const ImDrawList*, const ImDrawCmd* command) {
  // SAFETY: a panel's number as lend() put it there, never an address.
  const auto panel = reinterpret_cast<std::uintptr_t>(command->UserCallbackData);
  ID3D12GraphicsCommandList* const list = g.slots[g_recording_slot].list;
  const UINT64 at = UINT64{g_recording_slot} * grace::abi::kMaxPanels + panel;
  // SAFETY: the room make_front_room mapped, this slot's own part of it, which the GPU is done with (its fence).
  std::memcpy(g.front_mapped + kFrontBytes * at, &g_fronts[panel], sizeof g_fronts[panel]);
  const float w = static_cast<float>(g.width);
  const float h = static_cast<float>(g.height);
  const float projection[16] = {2 / w, 0, 0, 0, 0, -2 / h, 0, 0, 0, 0, 0.5f, 0, -1, 1, 0.5f, 1};  // the backend's
  list->SetGraphicsRootSignature(g.front_root);
  list->SetPipelineState(g.front_pso);
  list->SetGraphicsRoot32BitConstants(0, 16, projection, 0);
  D3D12_GPU_DESCRIPTOR_HANDLE figure = g.srv_gpu_start;
  figure.ptr += (kFrontDescriptors + at) * g.srv_increment;
  list->SetGraphicsRootDescriptorTable(2, figure);
}

bool init_dx12_backend() {
  ImGui_ImplDX12_InitInfo info;
  info.Device = g.device;
  info.CommandQueue = g.queue;  // used only by the backend's own texture path, which never runs (D117)
  info.NumFramesInFlight = static_cast<int>(kSlots);
  // The back buffer's format, or GraceUI's own frame's where the HDR path composites it (D321).
  g.backend_format = g.hdr.path == grace::view::HdrPath::direct ? g.format : DXGI_FORMAT_R8G8B8A8_UNORM;
  info.RTVFormat = g.backend_format;
  info.DSVFormat = DXGI_FORMAT_UNKNOWN;
  info.SrvDescriptorHeap = g.srv_heap;
  info.SrvDescriptorAllocFn = &srv_alloc;
  info.SrvDescriptorFreeFn = &srv_free;
  if (!ImGui_ImplDX12_Init(&info)) {
    return false;
  }
  g.dx12_live = true;
  // D117: the static atlas. Without this flag Dear ImGui bakes every glyph range at the build below and locks the atlas
  // during every frame (no new glyph, no new size: the nearest bake is scaled), so no texture changes during play.
  ImGui::GetIO().BackendFlags &= ~ImGuiBackendFlags_RendererHasTextures;
  // Root signatures, shaders and pipeline states now, at warm-up, rather than in a later frame's NewFrame.
  if (!ImGui_ImplDX12_CreateDeviceObjects()) {
    return false;
  }
  make_front();
  g.draws = 0;
  return true;
}

void transition(ID3D12GraphicsCommandList* list, ID3D12Resource* resource, D3D12_RESOURCE_STATES before,
                D3D12_RESOURCE_STATES after) {
  D3D12_RESOURCE_BARRIER barrier{};
  barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
  barrier.Flags = D3D12_RESOURCE_BARRIER_FLAG_NONE;
  barrier.Transition.pResource = resource;
  barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
  barrier.Transition.StateBefore = before;
  barrier.Transition.StateAfter = after;
  list->ResourceBarrier(1, &barrier);
}

// ---- HDR (DESIGN §3.14, D321; grace/view/hdr.h). Where the back buffer holds HDR, GraceUI's frame is drawn as on an
// SDR screen into a frame of its own, RGBA8 and the back buffer's size, then composited into the back buffer by one
// full-screen triangle in linear light, scaled to the player's paper white. The shaders are compiled at warm-up; the
// frame, the root signature and the pipeline are made once the path is needed, and again after a change of size or
// format, only once none of GraceUI's frames is on the GPU (rebuild). Nothing of it is made or done in SDR.

grace::view::BufferFormat buffer_format(DXGI_FORMAT format) noexcept {
  switch (format) {
    case DXGI_FORMAT_R8G8B8A8_UNORM:
    case DXGI_FORMAT_B8G8R8A8_UNORM: return grace::view::BufferFormat::rgba8;
    case DXGI_FORMAT_R10G10B10A2_UNORM: return grace::view::BufferFormat::rgb10a2;
    case DXGI_FORMAT_R16G16B16A16_FLOAT: return grace::view::BufferFormat::rgba16f;
    default: return grace::view::BufferFormat::other;
  }
}

// The output most of `window` is on, from a factory of GraceUI's own, made now: the game's factory keeps what its
// outputs said when it was made, so after Windows' HDR switch it can say SDR still (DXGI's IsCurrent; the review of
// 0.2.97, D324), and GetContainingOutput can fail outright on a laptop with two GPUs.
IDXGIOutput* fresh_output(HWND window) noexcept {
  RECT area{};
  if (window == nullptr || !GetWindowRect(window, &area)) {
    return nullptr;
  }
  IDXGIFactory1* factory = nullptr;
  if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))) || factory == nullptr) {
    return nullptr;
  }
  IDXGIOutput* best = nullptr;
  LONG best_overlap = 0;
  IDXGIAdapter1* adapter = nullptr;
  for (UINT a = 0; SUCCEEDED(factory->EnumAdapters1(a, &adapter)) && adapter != nullptr; ++a) {
    IDXGIOutput* output = nullptr;
    for (UINT o = 0; SUCCEEDED(adapter->EnumOutputs(o, &output)) && output != nullptr; ++o) {
      DXGI_OUTPUT_DESC desc{};
      LONG overlap = 0;
      if (SUCCEEDED(output->GetDesc(&desc))) {
        const RECT& d = desc.DesktopCoordinates;
        const LONG w = std::min(area.right, d.right) - std::max(area.left, d.left);
        const LONG h = std::min(area.bottom, d.bottom) - std::max(area.top, d.top);
        overlap = w > 0 && h > 0 ? w * h : 0;
      }
      if (overlap > best_overlap) {
        release(best);
        best = output;
        best_overlap = overlap;
      } else {
        output->Release();
      }
      output = nullptr;
    }
    adapter->Release();
    adapter = nullptr;
  }
  factory->Release();
  return best;
}

// The colour space of the display the swap chain is on, as its output reports it: read at a bind and after a
// ResizeBuffers, never in a frame. The swap chain's own output while its factory is current, else the window's from a
// fresh factory; unknown where DXGI cannot say (Wine reports SDR).
grace::view::DisplaySpace display_space(IDXGISwapChain3* swap_chain, HWND window) noexcept {
  if (swap_chain == nullptr) {
    return grace::view::DisplaySpace::unknown;
  }
  bool current = false;
  IDXGIFactory1* parent = nullptr;
  if (SUCCEEDED(swap_chain->GetParent(IID_PPV_ARGS(&parent))) && parent != nullptr) {
    current = parent->IsCurrent() != FALSE;
    parent->Release();
  }
  IDXGIOutput* output = nullptr;
  if (!current || FAILED(swap_chain->GetContainingOutput(&output)) || output == nullptr) {
    release(output);
    output = fresh_output(window);
  }
  if (output == nullptr) {
    return grace::view::DisplaySpace::unknown;
  }
  grace::view::DisplaySpace space = grace::view::DisplaySpace::unknown;
  IDXGIOutput6* output6 = nullptr;
  if (SUCCEEDED(output->QueryInterface(IID_PPV_ARGS(&output6))) && output6 != nullptr) {
    DXGI_OUTPUT_DESC1 desc{};
    if (SUCCEEDED(output6->GetDesc1(&desc))) {
      space = desc.ColorSpace == DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020 ? grace::view::DisplaySpace::hdr10
                                                                             : grace::view::DisplaySpace::sdr;
    }
    output6->Release();
  }
  output->Release();
  return space;
}

// The path the player's settings ask for now, on this buffer and display.
grace::view::HdrChoice wanted_hdr() noexcept {
  if (g.hdr_broken) {
    return {};
  }
  return grace::view::hdr_choice(buffer_format(g.format), g.display, g.game, menu::hdr_setting(),
                                 menu::paper_white_nits());
}

// What the game's own frame is, for a mod's capture (D378): as the buffer and the display say, or as the player says by
// turning HDR on where they do not; HDR off is GraceUI's own drawing's alone, and says nothing of the game's frame.
grace::view::HdrChoice frame_hdr() noexcept {
  const grace::view::HdrSetting asked = menu::hdr_setting();
  return grace::view::hdr_choice(buffer_format(g.format), g.display, g.game,
                                 asked == grace::view::HdrSetting::on ? asked : grace::view::HdrSetting::automatic,
                                 menu::paper_white_nits());
}

// The composite's two shaders, from grace/view/hdr.h's HLSL, by the D3DCompile bound at run time (D170). At warm-up.
bool compile_composite() noexcept {
  return compile_shader(grace::view::kCompositeHlsl, grace::view::kCompositeHlslLength, "vs_main", "vs_5_0",
                        &g.composite_vs) &&
         compile_shader(grace::view::kCompositeHlsl, grace::view::kCompositeHlslLength, "ps_main", "ps_5_0",
                        &g.composite_ps);
}

bool make_composite_root() noexcept {
  D3D12_DESCRIPTOR_RANGE range{};
  range.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
  range.NumDescriptors = 1;
  range.OffsetInDescriptorsFromTableStart = 0;
  D3D12_ROOT_PARAMETER parameters[2]{};
  parameters[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
  parameters[0].Constants.ShaderRegister = 0;  // b0: the scale and the path
  parameters[0].Constants.Num32BitValues = 4;
  parameters[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
  parameters[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
  parameters[1].DescriptorTable.NumDescriptorRanges = 1;
  parameters[1].DescriptorTable.pDescriptorRanges = &range;  // t0: GraceUI's frame
  parameters[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
  D3D12_ROOT_SIGNATURE_DESC desc{};
  desc.NumParameters = 2;
  desc.pParameters = parameters;
  desc.Flags = D3D12_ROOT_SIGNATURE_FLAG_DENY_HULL_SHADER_ROOT_ACCESS |
               D3D12_ROOT_SIGNATURE_FLAG_DENY_DOMAIN_SHADER_ROOT_ACCESS |
               D3D12_ROOT_SIGNATURE_FLAG_DENY_GEOMETRY_SHADER_ROOT_ACCESS;
  return make_root(desc, &g.composite_root);
}

bool make_composite_pso() noexcept {
  D3D12_GRAPHICS_PIPELINE_STATE_DESC desc{};
  desc.pRootSignature = g.composite_root;
  desc.VS = {g.composite_vs->GetBufferPointer(), g.composite_vs->GetBufferSize()};
  desc.PS = {g.composite_ps->GetBufferPointer(), g.composite_ps->GetBufferSize()};
  // Premultiplied over the game's pixel; the game's alpha kept.
  D3D12_RENDER_TARGET_BLEND_DESC& blend = desc.BlendState.RenderTarget[0];
  blend.BlendEnable = TRUE;
  blend.SrcBlend = D3D12_BLEND_ONE;
  blend.DestBlend = D3D12_BLEND_INV_SRC_ALPHA;
  blend.BlendOp = D3D12_BLEND_OP_ADD;
  blend.SrcBlendAlpha = D3D12_BLEND_ZERO;
  blend.DestBlendAlpha = D3D12_BLEND_ONE;
  blend.BlendOpAlpha = D3D12_BLEND_OP_ADD;
  blend.LogicOp = D3D12_LOGIC_OP_NOOP;
  blend.RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_RED | D3D12_COLOR_WRITE_ENABLE_GREEN |
                                D3D12_COLOR_WRITE_ENABLE_BLUE;
  desc.SampleMask = UINT_MAX;
  desc.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
  desc.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
  desc.RasterizerState.DepthClipEnable = TRUE;
  desc.DepthStencilState.DepthEnable = FALSE;
  desc.DepthStencilState.StencilEnable = FALSE;
  desc.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
  desc.NumRenderTargets = 1;
  desc.RTVFormats[0] = g.format;
  desc.SampleDesc.Count = 1;
  if (FAILED(g.device->CreateGraphicsPipelineState(&desc, IID_PPV_ARGS(&g.composite_pso)))) {
    return false;
  }
  g.composite_format = g.format;
  return true;
}

bool make_frame() noexcept {
  D3D12_HEAP_PROPERTIES heap{};
  heap.Type = D3D12_HEAP_TYPE_DEFAULT;
  D3D12_RESOURCE_DESC desc{};
  desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
  desc.Width = g.width;
  desc.Height = g.height;
  desc.DepthOrArraySize = 1;
  desc.MipLevels = 1;
  desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
  desc.SampleDesc.Count = 1;
  desc.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
  desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
  D3D12_CLEAR_VALUE clear{};
  clear.Format = DXGI_FORMAT_R8G8B8A8_UNORM;  // transparent: what each frame is cleared to
  if (FAILED(g.device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc,
                                               D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, &clear,
                                               IID_PPV_ARGS(&g.frame)))) {
    return false;
  }
  g.frame_width = g.width;
  g.frame_height = g.height;
  g.frame_rtv.ptr = g.rtv_start.ptr + static_cast<SIZE_T>(kMaxBuffers) * g.rtv_increment;
  g.device->CreateRenderTargetView(g.frame, nullptr, g.frame_rtv);
  D3D12_SHADER_RESOURCE_VIEW_DESC view{};
  view.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
  view.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
  view.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
  view.Texture2D.MipLevels = 1;
  D3D12_CPU_DESCRIPTOR_HANDLE cpu = g.srv_cpu_start;
  cpu.ptr += static_cast<SIZE_T>(kFrameDescriptor) * g.srv_increment;
  g.device->CreateShaderResourceView(g.frame, &view, cpu);
  g.frame_srv = g.srv_gpu_start;
  g.frame_srv.ptr += static_cast<UINT64>(kFrameDescriptor) * g.srv_increment;
  return true;
}

// The HDR path's objects for g.hdr, g.format and the size, the stale ones released first. Only once none of GraceUI's
// frames is on the GPU.
bool make_hdr_objects() noexcept {
  if (g.composite_vs == nullptr || g.composite_ps == nullptr) {
    return false;
  }
  if (g.composite_root == nullptr && !make_composite_root()) {
    return false;
  }
  if (g.composite_pso != nullptr && g.composite_format != g.format) {
    release(g.composite_pso);
  }
  if (g.composite_pso == nullptr && !make_composite_pso()) {
    return false;
  }
  if (g.frame != nullptr && (g.frame_width != g.width || g.frame_height != g.height)) {
    release(g.frame);
  }
  return g.frame != nullptr || make_frame();
}

// The frame and the pipeline, let go when the path is direct again (the shaders and the root signature stay).
void release_hdr_frame() noexcept {
  release(g.frame);
  release(g.composite_pso);
  g.frame_width = 0;
  g.frame_height = 0;
}

// Whether `wanted` needs the HDR path's objects or the backend made again: a new path, or a new size or format
// under it.
bool hdr_rebuild_needed(const grace::view::HdrChoice& wanted) noexcept {
  if (wanted.path != g.hdr.path) {
    return true;
  }
  return wanted.path != grace::view::HdrPath::direct &&
         (g.frame_width != g.width || g.frame_height != g.height || g.composite_format != g.format);
}

// What the frame's lists draw over: every command's clip rectangle, joined, in whole pixels within the back buffer.
// Only that much of GraceUI's frame is cleared and composited.
D3D12_RECT frame_bounds(const ImDrawData* data) noexcept {
  float x0 = FLT_MAX;
  float y0 = FLT_MAX;
  float x1 = -FLT_MAX;
  float y1 = -FLT_MAX;
  for (const ImDrawList* list : data->CmdLists) {
    for (const ImDrawCmd& cmd : list->CmdBuffer) {
      if (cmd.UserCallback != nullptr || cmd.ElemCount == 0) {
        continue;
      }
      x0 = std::min(x0, cmd.ClipRect.x - data->DisplayPos.x);
      y0 = std::min(y0, cmd.ClipRect.y - data->DisplayPos.y);
      x1 = std::max(x1, cmd.ClipRect.z - data->DisplayPos.x);
      y1 = std::max(y1, cmd.ClipRect.w - data->DisplayPos.y);
    }
  }
  D3D12_RECT rect{0, 0, 0, 0};
  if (x1 <= x0 || y1 <= y0) {
    return rect;
  }
  const auto within = [](float v, UINT limit) {
    return static_cast<LONG>(std::clamp(v, 0.0f, static_cast<float>(limit)));
  };
  rect.left = within(std::floor(x0), g.width);
  rect.top = within(std::floor(y0), g.height);
  rect.right = within(std::ceil(x1), g.width);
  rect.bottom = within(std::ceil(y1), g.height);
  return rect;
}

// ---- Mods' textures (D76, invariant 11): each uploaded once, on the present queue, in a batch the upload list records;
// drawn once its copy's fence has passed; released, once its mod has gone, after the last frame that could draw it.

D3D12_GPU_DESCRIPTOR_HANDLE texture_gpu(std::uint32_t slot) noexcept {
  D3D12_GPU_DESCRIPTOR_HANDLE handle = g.srv_gpu_start;
  handle.ptr += static_cast<UINT64>(1 + slot) * g.srv_increment;
  return handle;
}

// One texture's objects on `device`, its upload buffer filled with the rows; false, with none kept, if the device refused
// one. Any thread may call it: Direct3D 12's device makes its objects from any.
bool make_image(ID3D12Device* device, GpuTexture& gpu, D3D12_PLACED_SUBRESOURCE_FOOTPRINT& footprint, UINT width,
                UINT height, const unsigned char* source_rows) {
  D3D12_HEAP_PROPERTIES device_heap{};
  device_heap.Type = D3D12_HEAP_TYPE_DEFAULT;
  D3D12_RESOURCE_DESC desc{};
  desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
  desc.Width = width;
  desc.Height = height;
  desc.DepthOrArraySize = 1;
  desc.MipLevels = 1;
  desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
  desc.SampleDesc.Count = 1;
  desc.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
  if (FAILED(device->CreateCommittedResource(&device_heap, D3D12_HEAP_FLAG_NONE, &desc,
                                             D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&gpu.resource)))) {
    return false;
  }
  UINT64 upload_bytes = 0;
  device->GetCopyableFootprints(&desc, 0, 1, 0, &footprint, nullptr, nullptr, &upload_bytes);
  D3D12_HEAP_PROPERTIES upload_heap{};
  upload_heap.Type = D3D12_HEAP_TYPE_UPLOAD;
  D3D12_RESOURCE_DESC buffer_desc{};
  buffer_desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
  buffer_desc.Width = upload_bytes;
  buffer_desc.Height = 1;
  buffer_desc.DepthOrArraySize = 1;
  buffer_desc.MipLevels = 1;
  buffer_desc.Format = DXGI_FORMAT_UNKNOWN;
  buffer_desc.SampleDesc.Count = 1;
  buffer_desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
  void* mapped = nullptr;
  const D3D12_RANGE nothing_read{0, 0};
  if (FAILED(device->CreateCommittedResource(&upload_heap, D3D12_HEAP_FLAG_NONE, &buffer_desc,
                                             D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(&gpu.upload))) ||
      FAILED(gpu.upload->Map(0, &nothing_read, &mapped))) {
    release(gpu.upload);
    release(gpu.resource);
    return false;
  }
  unsigned char* const rows = static_cast<unsigned char*>(mapped) + footprint.Offset;
  const std::size_t row_bytes = static_cast<std::size_t>(width) * 4;
  for (UINT y = 0; y < height; ++y) {
    std::memcpy(rows + static_cast<std::size_t>(y) * footprint.Footprint.RowPitch, source_rows + y * row_bytes,
                row_bytes);
  }
  const D3D12_RANGE written{0, static_cast<SIZE_T>(upload_bytes)};
  gpu.upload->Unmap(0, &written);
  return true;
}

// The copy of a texture so made, recorded into the upload list, and its view in the heap's descriptor `descriptor`.
void copy_image(const GpuTexture& gpu, const D3D12_PLACED_SUBRESOURCE_FOOTPRINT& footprint, UINT descriptor) {
  D3D12_SHADER_RESOURCE_VIEW_DESC view{};
  view.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
  view.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
  view.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
  view.Texture2D.MipLevels = 1;
  D3D12_CPU_DESCRIPTOR_HANDLE cpu = g.srv_cpu_start;
  cpu.ptr += static_cast<SIZE_T>(descriptor) * g.srv_increment;
  g.device->CreateShaderResourceView(gpu.resource, &view, cpu);

  D3D12_TEXTURE_COPY_LOCATION target{};
  target.pResource = gpu.resource;
  target.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
  target.SubresourceIndex = 0;
  D3D12_TEXTURE_COPY_LOCATION source{};
  source.pResource = gpu.upload;
  source.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
  source.PlacedFootprint = footprint;
  g.upload_list->CopyTextureRegion(&target, 0, 0, 0, &source, nullptr);
  transition(g.upload_list, gpu.resource, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
}

bool record_texture(std::uint32_t slot, const grace::abi::TexturePixels& pixels) {
  D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint{};
  if (!make_image(g.device, g.textures[slot], footprint, pixels.width, pixels.height, pixels.pixels->data())) {
    return false;
  }
  copy_image(g.textures[slot], footprint, 1 + slot);
  return true;
}

// ---- GraceUI's map textures (D301, D304): composed on GraceUI's thread, handed here, uploaded in the textures' batch,
// drawn once copied, the one before released once no frame can draw it. Never waits. Their objects are made and filled
// on GraceUI's thread too (D525): a sheet of goods is up to 16 MiB, whose copying would be seen in the game's frame.

// Whose turn a slot's offer is; each store hands everything of the offer to the other thread.
enum class Phase : std::uint32_t {
  none = 0,     // GraceUI's thread's: a new offer may come
  offered = 1,  // the present thread's: it lends the game's device, or lets go of an offer nobody wants by now
  over = 2,     // GraceUI's thread's: what is left of the offer is freed
  lent = 3,     // GraceUI's thread's: it makes the texture and fills its upload buffer
  made = 4,     // the present thread's: it records the copy, or, with no texture made, says that it failed
};

struct MapSlot {
  std::atomic<Phase> phase{Phase::none};
  std::vector<std::uint8_t>* pixels = nullptr;  // GraceUI's thread's: made and freed there
  ID3D12Device* device = nullptr;               // while lent: a reference of its own
  GpuTexture made{};                            // once made: the texture and its filled upload buffer
  D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint{};
  std::uint32_t width = 0;
  std::uint32_t height = 0;
  std::uint32_t serial = 0;                  // the offer's
  std::atomic<std::uint32_t> drawable{0};    // the serial of the offer drawn now; 0, none
  std::atomic<std::uint32_t> failed{0};      // the serial of the last offer that could not be made; 0, none
  std::atomic<std::uint32_t> wanted{0};      // a panel picture's slot: the serial to draw, any other let go of (D434)
  // This thread's: the two textures, the one drawn (`shown`) and the next while it is copied.
  GpuTexture gpu[2]{};
  int shown = -1;
  int next = -1;
  std::uint32_t next_serial = 0;
  std::uint32_t next_width = 0;
  std::uint32_t next_height = 0;
};
constinit MapSlot g_maps[kTextureSlots];

UINT map_descriptor(std::uint32_t slot, int buffer) noexcept {
  return 1 + kTextureDescriptors + 2 * slot + static_cast<UINT>(buffer);
}

// Whether the slot's offer is still to be drawn: a mod may show another picture by now, or none (D434).
bool still_wanted(std::uint32_t slot, const MapSlot& map) noexcept {
  return slot < kPanelSlot || map.serial == map.wanted.load(std::memory_order_acquire);
}

// The present thread, done with an offer: GraceUI's thread frees what is left of it.
void offer_over(MapSlot& map) noexcept {
  release(map.made.upload);  // made but never copied: no frame knows it
  release(map.made.resource);
  map.made = GpuTexture{};
  map.phase.store(Phase::over, std::memory_order_release);
  hooks::wake();
}

// Lends the game's device for the offers waiting whose slot has no copy under way: GraceUI's thread makes their textures.
void lend_maps() noexcept {
  for (std::uint32_t slot = 0; slot < kTextureSlots; ++slot) {
    MapSlot& map = g_maps[slot];
    if (map.next >= 0 || map.phase.load(std::memory_order_acquire) != Phase::offered) {
      continue;
    }
    if (!still_wanted(slot, map)) {
      offer_over(map);
      continue;
    }
    map.device = g.device;
    map.device->AddRef();
    map.phase.store(Phase::lent, std::memory_order_release);
    hooks::wake();
  }
}

// The textures made whose slot has no copy under way, their copies recorded into the upload list; answers how many.
std::uint32_t record_maps() {
  std::uint32_t recorded = 0;
  for (std::uint32_t slot = 0; slot < kTextureSlots; ++slot) {
    MapSlot& map = g_maps[slot];
    if (map.next >= 0 || map.phase.load(std::memory_order_acquire) != Phase::made) {
      continue;
    }
    if (!still_wanted(slot, map)) {
      offer_over(map);
      continue;
    }
    if (map.made.resource == nullptr) {
      log_line("a map's or a picture's texture of %ux%u could not be made on the GPU: it is not drawn", map.width,
               map.height);
      map.failed.store(map.serial, std::memory_order_release);  // a mod that waits for its picture is told (D434)
      offer_over(map);
      continue;
    }
    const int buffer = map.shown == 0 ? 1 : 0;
    GpuTexture& gpu = map.gpu[buffer];
    if (gpu.releasing) {
      continue;  // the texture drawn before, which frames in flight may still sample: the offer waits for its release
    }
    release(gpu.upload);  // nothing else is ever left here; let go rather than lost if it were
    release(gpu.resource);
    gpu = map.made;
    map.made = GpuTexture{};
    copy_image(gpu, map.footprint, map_descriptor(slot, buffer));
    map.next = buffer;
    map.next_serial = map.serial;
    map.next_width = map.width;
    map.next_height = map.height;
    map.phase.store(Phase::over, std::memory_order_release);
    ++recorded;
    // G26's upload counter, G47's for the picture batch, D434's for a mod's picture and D524's for a list's sheet: each
    // counted (invariant 11).
    (slot >= kSheetSlot     ? state::sheet_uploads
     : slot >= kPanelSlot   ? state::panel_picture_uploads
     : slot == kPictureSlot ? state::picture_uploads
                            : state::map_uploads)
        .fetch_add(1, std::memory_order_relaxed);
  }
  return recorded;
}

// Once a frame: a copy that has passed is drawn from now, and the texture before it released once no frame can draw
// it; answers whether a texture made waits for the next batch.
bool update_maps() {
  lend_maps();
  bool waiting = false;
  for (std::uint32_t slot = 0; slot < kTextureSlots; ++slot) {
    MapSlot& map = g_maps[slot];
    if (map.next >= 0 && map.gpu[map.next].copied_after != 0 && fence_passed(map.gpu[map.next].copied_after)) {
      release(map.gpu[map.next].upload);
      if (map.shown >= 0) {
        GpuTexture& old = map.gpu[map.shown];
        old.releasing = true;  // no frame from now draws it: only those already submitted might
        old.release_after = g.fence_last;
      }
      map.shown = map.next;
      map.next = -1;
      map.drawable.store(map.next_serial, std::memory_order_release);
      hooks::wake();  // the menu draws it from its next layout
    }
    if (slot >= kPanelSlot && map.shown >= 0 &&
        map.drawable.load(std::memory_order_relaxed) != map.wanted.load(std::memory_order_acquire)) {
      GpuTexture& old = map.gpu[map.shown];  // its mod shows another now, or none (D434)
      old.releasing = true;
      old.release_after = g.fence_last;
      map.shown = -1;
      map.drawable.store(0, std::memory_order_release);
    }
    for (GpuTexture& gpu : map.gpu) {
      if (gpu.releasing && fence_passed(gpu.release_after)) {
        release(gpu.upload);
        release(gpu.resource);
        gpu = GpuTexture{};
      }
    }
    waiting = waiting || (map.next < 0 && map.phase.load(std::memory_order_acquire) == Phase::made);
  }
  return waiting;
}

void release_maps() noexcept {
  for (MapSlot& map : g_maps) {
    if (map.phase.load(std::memory_order_acquire) == Phase::made) {
      offer_over(map);
    }
    for (GpuTexture& gpu : map.gpu) {
      release(gpu.upload);
      release(gpu.resource);
      gpu = GpuTexture{};
    }
    map.shown = -1;
    map.next = -1;
    map.drawable.store(0, std::memory_order_release);  // the menu composes it again when it is next shown
  }
}

// Every texture waiting, recorded into the upload list (reset by the caller); answers how many.
std::uint32_t record_textures() {
  grace::abi::Registry& registry = session::registry();
  std::uint32_t recorded = 0;
  for (std::uint32_t slot = 0; slot < grace::abi::kMaxTextures; ++slot) {
    grace::abi::TexturePixels pixels;
    if (!registry.claim(slot, pixels)) {
      continue;
    }
    GpuTexture& gpu = g.textures[slot];
    gpu = GpuTexture{};
    const bool ok = record_texture(slot, pixels);
    registry.uploading(slot);  // its pixels are copied (or will never be): a mod's thread may free them
    if (!ok) {
      log_line("a mod's texture of %ux%u could not be made on the GPU: it is not drawn", pixels.width, pixels.height);
      registry.upload_failed(slot);  // its budget given back (0.2.108)
      continue;
    }
    ++recorded;
  }
  return recorded;
}

// Closes the upload list and executes it on the present queue; every texture it copied is drawable once the fence
// passes the value it signals.
bool submit_upload() {
  if (FAILED(g.upload_list->Close())) {
    return false;
  }
  ID3D12CommandList* const lists[] = {g.upload_list};
  g.queue->ExecuteCommandLists(1, lists);
  if (FAILED(g.queue->Signal(g.fence, ++g.fence_last))) {
    return false;
  }
  g.upload_fence = g.fence_last;
  grace::abi::Registry& registry = session::registry();
  for (std::uint32_t slot = 0; slot < grace::abi::kMaxTextures; ++slot) {
    if (registry.state(slot) == grace::abi::TextureState::uploading && g.textures[slot].copied_after == 0 &&
        g.textures[slot].resource != nullptr) {
      g.textures[slot].copied_after = g.upload_fence;
    }
  }
  for (MapSlot& map : g_maps) {
    if (map.next >= 0 && map.gpu[map.next].copied_after == 0 && map.gpu[map.next].resource != nullptr) {
      map.gpu[map.next].copied_after = g.upload_fence;
    }
  }
  state::texture_uploads.fetch_add(1, std::memory_order_relaxed);
  return true;
}

// Once a frame, on the present thread: textures whose copy has passed become drawable, those of mods that have gone are
// released once no frame can draw them, and textures registered since the last upload are uploaded in one batch, if
// the upload list is free. Never waits.
void update_textures() {
  grace::abi::Registry& registry = session::registry();
  bool waiting = false;
  for (std::uint32_t slot = 0; slot < grace::abi::kMaxTextures; ++slot) {
    GpuTexture& gpu = g.textures[slot];
    const grace::abi::TextureState now = registry.state(slot);
    if (now == grace::abi::TextureState::uploading && gpu.resource != nullptr && fence_passed(gpu.copied_after) &&
        gpu.copied_after != 0) {
      release(gpu.upload);
      registry.ready(slot);
      state::textures_uploaded.fetch_add(1, std::memory_order_relaxed);
    }
    if (registry.retiring(slot) && gpu.resource != nullptr &&
        (now == grace::abi::TextureState::uploading || now == grace::abi::TextureState::ready)) {
      if (!gpu.releasing) {
        gpu.releasing = true;  // no frame from now draws it (Registry::drawable): only those already submitted might
        gpu.release_after = std::max(g.fence_last, gpu.copied_after);
      } else if (fence_passed(gpu.release_after)) {
        release(gpu.upload);
        release(gpu.resource);
        gpu = GpuTexture{};
        registry.released(slot);
      }
    }
    waiting = waiting || (now == grace::abi::TextureState::pending && !registry.retiring(slot));
  }
  const bool maps_waiting = update_maps();
  if ((!waiting && !maps_waiting) || !fence_passed(g.upload_fence)) {
    return;
  }
  if (FAILED(g.upload_allocator->Reset()) || FAILED(g.upload_list->Reset(g.upload_allocator, nullptr))) {
    turn_off("the upload list could not be reset");
    return;
  }
  const std::uint32_t recorded = record_textures();
  const std::uint32_t maps = record_maps();
  if (!submit_upload()) {
    turn_off("a texture's upload could not be submitted");
    return;
  }
  if (recorded > 0) {
    log_line("%u textures of a mod's uploaded after warm-up", recorded);
  }
  if (maps > 0) {
    log_line("%u map or picture textures uploaded (G26, G47, D434)", maps);
  }
}

// The GPU descriptor a draw command's texture id names: the atlas, or a mod's texture that is ready; 0 for none (the
// command is not drawn, as for a texture still on its way).
ImTextureID texture_of(std::uint64_t id) noexcept {
  if (id == grace::abi::kAtlasTexture) {
    return static_cast<ImTextureID>(g.atlas_gpu.ptr);
  }
  if (id >= kMapTextureBase && id < kMapTextureBase + kTextureSlots) {
    const auto slot = static_cast<std::uint32_t>(id - kMapTextureBase);
    const MapSlot& map = g_maps[slot];
    if (map.shown < 0 || map.gpu[map.shown].resource == nullptr ||
        (slot >= kPanelSlot &&
         map.drawable.load(std::memory_order_relaxed) != map.wanted.load(std::memory_order_acquire))) {
      return ImTextureID{0};
    }
    D3D12_GPU_DESCRIPTOR_HANDLE handle = g.srv_gpu_start;
    handle.ptr += static_cast<UINT64>(map_descriptor(slot, map.shown)) * g.srv_increment;
    return static_cast<ImTextureID>(handle.ptr);
  }
  const std::uint32_t slot = session::registry().drawable(id);
  if (slot >= grace::abi::kMaxTextures || g.textures[slot].resource == nullptr) {
    return ImTextureID{0};
  }
  return static_cast<ImTextureID>(texture_gpu(slot).ptr);
}

// ---- The shared atlas (D117, D139 as amended on 2026-11-16): baked on GraceUI's own thread, never on the present thread
// (a large face's bake took hundreds of milliseconds there, M3). At warm-up the present thread seals the mods' faces
// and asks; GraceUI's thread makes Dear ImGui's context, bakes every face it can (fewer, on a fresh atlas, if Dear ImGui
// runs out of room after all), makes the atlas's texture and its upload buffer on the game's device and fills it, and
// frees the CPU copy; the present thread then records the one copy on the present queue and polls its fence.

enum class Bake : std::uint32_t { none = 0, asked = 1, baking = 2, done = 3, failed = 4 };
constinit std::atomic<Bake> g_bake{Bake::none};

// What GraceUI's thread makes for the present thread: written before `done` is stored, read after it is loaded.
struct BakedAtlas {
  ID3D12Device* device;  // borrowed: the present thread's reference, never released while a bake runs (try_teardown)
  ID3D12Resource* texture;
  ID3D12Resource* upload;  // the atlas's pixels, row by row as the copy reads them
  D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint;
  UINT width;
  UINT height;
};
constinit BakedAtlas g_baked{};

// A context of Dear ImGui's, configured as GraceUI's (D122, D134), current from now on.
void make_context() {
  ImGuiContext* context = ImGui::CreateContext();
  ImGui::SetCurrentContext(context);
  ImGuiIO& io = ImGui::GetIO();
  io.IniFilename = nullptr;  // Dear ImGui writes no file (D84: GraceUI writes only under its user folder)
  io.LogFilename = nullptr;
  io.ConfigFlags |= ImGuiConfigFlags_NoMouseCursorChange;  // the cursor is the input half's (§5.5)
  io.ConfigErrorRecoveryEnableTooltip = false;              // nothing of Dear ImGui's own is ever drawn on the game
  // Dear ImGui frees a draw list unused for this long of its own time, and makes it again at its next use: on the
  // present thread, during play, when a notice comes after a quiet spell. Never, then (D134; invariant 10).
  io.ConfigMemoryCompactTimer = FLT_MAX;
  input::reserve_imgui_queues();  // a holder's input then allocates nothing during play (invariant 10)
}

// A context whose bake failed is left as it is: Dear ImGui's state after a failed assertion is not trusted to be torn
// down. Only its atlas's pixels, the bulk of it, are freed.
void abandon_context() noexcept {
  for (ImTextureData* texture : ImGui::GetIO().Fonts->TexList) {
    texture->DestroyPixels();
  }
}

// The atlas's texture and its filled upload buffer, on the game's device (whose object creation any thread may call).
bool make_gpu_atlas(const ImTextureData& texture) {
  const UINT width = static_cast<UINT>(texture.Width);
  const UINT height = static_cast<UINT>(texture.Height);
  ID3D12Device* const device = g_baked.device;
  D3D12_HEAP_PROPERTIES device_heap{};
  device_heap.Type = D3D12_HEAP_TYPE_DEFAULT;
  D3D12_RESOURCE_DESC desc{};
  desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
  desc.Width = width;
  desc.Height = height;
  desc.DepthOrArraySize = 1;
  desc.MipLevels = 1;
  desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
  desc.SampleDesc.Count = 1;
  desc.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
  if (FAILED(device->CreateCommittedResource(&device_heap, D3D12_HEAP_FLAG_NONE, &desc, D3D12_RESOURCE_STATE_COPY_DEST,
                                             nullptr, IID_PPV_ARGS(&g_baked.texture)))) {
    return false;
  }
  UINT64 upload_bytes = 0;
  device->GetCopyableFootprints(&desc, 0, 1, 0, &g_baked.footprint, nullptr, nullptr, &upload_bytes);
  D3D12_HEAP_PROPERTIES upload_heap{};
  upload_heap.Type = D3D12_HEAP_TYPE_UPLOAD;
  D3D12_RESOURCE_DESC buffer_desc{};
  buffer_desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
  buffer_desc.Width = upload_bytes;
  buffer_desc.Height = 1;
  buffer_desc.DepthOrArraySize = 1;
  buffer_desc.MipLevels = 1;
  buffer_desc.Format = DXGI_FORMAT_UNKNOWN;
  buffer_desc.SampleDesc.Count = 1;
  buffer_desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
  if (FAILED(device->CreateCommittedResource(&upload_heap, D3D12_HEAP_FLAG_NONE, &buffer_desc,
                                             D3D12_RESOURCE_STATE_GENERIC_READ, nullptr,
                                             IID_PPV_ARGS(&g_baked.upload)))) {
    return false;
  }
  void* mapped = nullptr;
  const D3D12_RANGE nothing_read{0, 0};
  if (FAILED(g_baked.upload->Map(0, &nothing_read, &mapped))) {
    return false;
  }
  unsigned char* const rows = static_cast<unsigned char*>(mapped) + g_baked.footprint.Offset;
  const unsigned char* const pixels = texture.Pixels;
  const std::size_t row_bytes = static_cast<std::size_t>(width) * 4;
  for (UINT y = 0; y < height; ++y) {
    std::memcpy(rows + static_cast<std::size_t>(y) * g_baked.footprint.Footprint.RowPitch, pixels + y * row_bytes,
                row_bytes);
  }
  const D3D12_RANGE written{0, static_cast<SIZE_T>(upload_bytes)};
  g_baked.upload->Unmap(0, &written);
  g_baked.width = width;
  g_baked.height = height;
  return true;
}

// GraceUI's thread: the context, the bake (every face, then half the mods', then none of theirs, should Dear ImGui run
// out of room although each face was counted against the atlas's room), and the atlas's GPU objects.
bool bake_atlas() {
#if defined(GRACEUI_TEST_EXPORTS)
  ImGui::SetAllocatorFunctions(&draw_alloc::imgui_alloc, &draw_alloc::imgui_free, nullptr);
#endif
  IMGUI_CHECKVERSION();
  make_context();
  LARGE_INTEGER started{};
  QueryPerformanceCounter(&started);
  std::uint32_t mod_faces = session::registry().faces();
  float scale = menu::bake_scale(g.height);  // the menu's faces at the effective scale (§3.13, D167)
  const float content = display::content_scale(g.height);  // the mods' scaled faces' (D180)
  const bool plain_wanted = scale > 0.0f && menu::bake_plain();  // Plain text's faces too, when it is on (§3.4, D267)
  bool plain = plain_wanted;
  // A list that stands in the world has its letters once more, larger, if a mod says it uses such panels (D523).
  std::uint32_t standing = 0;
  if (scale > 0.0f && session::anyone_uses(GRACEUI_CAP_WORLD_PANELS) && session::anyone_uses(GRACEUI_CAP_LIST_PANELS)) {
    standing = session::anyone_uses(GRACEUI_CAP_LIST_PICTURES) ? atlas::kStandingGrid : atlas::kStandingRows;
  }
  // And smaller, for a screen seen from further off (D544), as each mod's face that asks for its smaller sizes (D548).
  bool smaller_too = standing != 0;
  grace::abi::FaceData one;
  for (std::uint32_t i = 0; !smaller_too && session::registry().face(i, one); ++i) {
    smaller_too = one.smaller;
  }
  for (;;) {
    try {
      if (atlas::bake(ImGui::GetIO().Fonts, mod_faces, scale, content, plain, standing, smaller_too)) {
        break;
      }
      abandon_context();
      make_context();
      smaller_too = false;
      log_line("the smaller letters, of lists in the world and of the mods' faces, were left out, to make room for the "
               "map's marks and the mods' soft edges (D544, D548)");
    } catch (const ImGuiAssertion& failed) {
      log_line("the shared atlas could not be baked with %u of the mods' faces%s (a Dear ImGui assertion at line %d: "
               "%.60s)",
               mod_faces, scale > 0.0f ? (plain ? " and the menu's, Plain text's among them" : " and the menu's") : "",
               failed.line, failed.expression);
      if (mod_faces == 0 && scale == 0.0f) {
        return false;
      }
      abandon_context();
      make_context();
      if (smaller_too) {
        smaller_too = false;  // the first to go: a list in the world is then drawn in its large letters at any distance
        log_line("the smaller letters, of lists in the world and of the mods' faces, were left out, the atlas being full "
                 "(D544, D548)");
        continue;
      }
      if (standing != 0) {
        standing = 0;  // the next: a list in the world is then drawn in the menu's own letters
        log_line("the larger letters for lists in the world were left out, the atlas being full (D523)");
        continue;
      }
      if (plain) {
        plain = false;  // Plain text's own faces go first: the nearest sans bakes serve it, scaled (D267)
        continue;
      }
      if (mod_faces == 0) {
        scale = 0.0f;  // the last try leaves the menu's faces out: notices before the menu (D167)
      }
      mod_faces /= 2;
    }
  }
  if (plain_wanted && !plain && scale > 0.0f) {
    log_line("the menu's Plain text faces were left out, the atlas being full: its serif roles take the nearest Noto "
             "Sans, scaled");
  }
  ImFontAtlas* fonts = ImGui::GetIO().Fonts;
  const ImTextureData* texture = fonts->TexData;
  if (texture == nullptr || texture->Pixels == nullptr || texture->Format != ImTextureFormat_RGBA32 ||
      !make_gpu_atlas(*texture)) {
    log_line("the shared atlas could not be made on the game's device");
    return false;
  }
  // The pixels are in the upload buffer: the CPU copy is freed here rather than kept for the session (Dear ImGui's
  // own call for an atlas a renderer without its texture path has uploaded).
  fonts->ClearTexData();
  LARGE_INTEGER done{};
  LARGE_INTEGER frequency{};
  QueryPerformanceCounter(&done);
  QueryPerformanceFrequency(&frequency);
  log_line("the shared atlas was baked in %lld ms on GraceUI's own thread",
           frequency.QuadPart > 0 ? static_cast<long long>((done.QuadPart - started.QuadPart) * 1000 / frequency.QuadPart)
                                  : 0LL);
  display::set_faces_scale(content);  // the mods hear of the display from now (D180)
  return true;
}

// The atlas (D117): GraceUI uploads it itself, once, on the present queue, and polls its fence on later frames: the
// DX12 backend's own texture path would wait for the GPU on this thread. Its texture and its filled upload buffer come
// from GraceUI's thread (bake_atlas); this records the copy.
bool start_atlas() {
  g.atlas = g_baked.texture;
  g.atlas_upload = g_baked.upload;
  g_baked.texture = nullptr;
  g_baked.upload = nullptr;
  const UINT width = g_baked.width;
  const UINT height = g_baked.height;

  D3D12_SHADER_RESOURCE_VIEW_DESC view{};
  view.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
  view.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
  view.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
  view.Texture2D.MipLevels = 1;
  g.device->CreateShaderResourceView(g.atlas, &view, g.srv_cpu_start);
  g.atlas_gpu = g.srv_gpu_start;
  g.srv_used = kFrameDescriptor + 1;

  // The copy runs on the present queue, so every later frame of ours, on the same queue, comes after it.
  if (FAILED(g.upload_allocator->Reset()) || FAILED(g.upload_list->Reset(g.upload_allocator, nullptr))) {
    return false;
  }
  D3D12_TEXTURE_COPY_LOCATION target{};
  target.pResource = g.atlas;
  target.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
  target.SubresourceIndex = 0;
  D3D12_TEXTURE_COPY_LOCATION source{};
  source.pResource = g.atlas_upload;
  source.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
  source.PlacedFootprint = g_baked.footprint;
  g.upload_list->CopyTextureRegion(&target, 0, 0, 0, &source, nullptr);
  transition(g.upload_list, g.atlas, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
  // Every mod's texture registered before warm-up joins the same copy (D76).
  const std::uint32_t textures = record_textures();
  if (!submit_upload()) {
    return false;
  }
  state::reach_frame_step(8);  // the atlas's upload submitted, with the mods' textures (D230)
  g.atlas_fence = g.fence_last;
  if (textures != 0) {
    log_line("%u textures of mods' joined the atlas's upload", textures);
  }
  state::atlas_width.store(width, std::memory_order_relaxed);
  state::atlas_height.store(height, std::memory_order_relaxed);
  log_line("atlas baked at %ux%u; its one upload is queued", width, height);
  return true;
}

// Answers whether the atlas is on the GPU, finishing it the first time its upload's fence has passed.
bool finish_atlas() noexcept {
  if (g.atlas_ready) {
    return true;
  }
  if (!fence_passed(g.atlas_fence)) {
    return false;  // still copying: draw nothing this frame rather than wait
  }
  ImTextureData* texture = ImGui::GetIO().Fonts->TexData;
  texture->SetTexID(static_cast<ImTextureID>(g.atlas_gpu.ptr));
  texture->SetStatus(ImTextureStatus_OK);
  release(g.atlas_upload);
  g.atlas_ready = true;
  state::atlas_ready.store(true, std::memory_order_relaxed);
  state::reach_frame_step(9);  // D230
  return true;
}

bool build_renderer() {
  D3D12_DESCRIPTOR_HEAP_DESC rtv_desc{};
  rtv_desc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
  rtv_desc.NumDescriptors = kMaxBuffers + 1;  // the back buffers', then GraceUI's own frame's (D321)
  if (FAILED(g.device->CreateDescriptorHeap(&rtv_desc, IID_PPV_ARGS(&g.rtv_heap)))) {
    return false;
  }
  D3D12_DESCRIPTOR_HEAP_DESC srv_desc{};
  srv_desc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
  srv_desc.NumDescriptors = kSrvDescriptors;
  srv_desc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
  if (FAILED(g.device->CreateDescriptorHeap(&srv_desc, IID_PPV_ARGS(&g.srv_heap)))) {
    return false;
  }
  g.rtv_start = g.rtv_heap->GetCPUDescriptorHandleForHeapStart();
  g.srv_cpu_start = g.srv_heap->GetCPUDescriptorHandleForHeapStart();
  g.srv_gpu_start = g.srv_heap->GetGPUDescriptorHandleForHeapStart();
  g.rtv_increment = g.device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
  g.srv_increment = g.device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
  if (FAILED(g.device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&g.fence)))) {
    return false;
  }
  for (Slot& slot : g.slots) {
    if (FAILED(g.device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&slot.allocator))) ||
        FAILED(g.device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, slot.allocator, nullptr,
                                           IID_PPV_ARGS(&slot.list))) ||
        FAILED(slot.list->Close())) {
      return false;
    }
    slot.fence_value = 0;
  }
  if (FAILED(g.device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&g.upload_allocator))) ||
      FAILED(g.device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, g.upload_allocator, nullptr,
                                         IID_PPV_ARGS(&g.upload_list))) ||
      FAILED(g.upload_list->Close())) {
    return false;
  }

  // The HDR composite's shaders, whether or not the path is drawn yet (D321); without them it is never drawn.
  if (!compile_composite()) {
    g.hdr_broken = true;
    log_line("the HDR composite's shaders could not be compiled: GraceUI draws directly into the back buffer");
  }
  // The path decided now, so that the DX12 backend is built for the frame it draws into; with empty buffers (a game
  // started minimised), direct until they have a size, when the frame is made at a rebuild.
  g.hdr = g.width != 0 && g.height != 0 ? wanted_hdr() : grace::view::HdrChoice{};
  if (g.hdr.path != grace::view::HdrPath::direct && !make_hdr_objects()) {
    g.hdr_broken = true;
    g.hdr = {};
    release_hdr_frame();
    log_line("GraceUI's HDR frame could not be made: GraceUI draws directly into the back buffer");
  }
  publish_hdr();

  // Dear ImGui's context and the baked atlas are GraceUI's thread's (bake_atlas), made before this runs.
  state::reach_frame_step(6);  // the renderer's own objects made on the game's device (D230)
  if (!ImGui_ImplWin32_Init(g.window) || !init_dx12_backend()) {
    return false;
  }
  state::reach_frame_step(7);  // D230
  if (!start_atlas()) {
    return false;
  }
  LARGE_INTEGER frequency{};
  QueryPerformanceFrequency(&frequency);
  g.qpc_frequency = frequency.QuadPart;
  g.qpc_last = qpc_now();
  g.ready = true;
  state::renderer_ready.store(true, std::memory_order_relaxed);
  return true;
}

// The swap chain's format changed (ResizeBuffers, or a new swap chain), or the HDR path, its size or its format did
// (D321): once none of our frames is on the GPU, the HDR path's objects are made again for `wanted`, and the DX12
// backend, whose pipeline states are built for one format, is shut down and initialised again if its format changed.
bool rebuild(const grace::view::HdrChoice& wanted) {
  if (!fence_passed(g.fence_last)) {
    return false;
  }
  g.hdr = wanted;
  if (g.hdr.path == grace::view::HdrPath::direct) {
    release_hdr_frame();
  } else if (!make_hdr_objects()) {
    g.hdr_broken = true;
    g.hdr = {};
    release_hdr_frame();
    log_line("GraceUI's HDR frame could not be made: GraceUI draws directly into the back buffer");
  }
  g.hdr_pending = false;
  const DXGI_FORMAT needed = g.hdr.path == grace::view::HdrPath::direct ? g.format : DXGI_FORMAT_R8G8B8A8_UNORM;
  if (needed == g.backend_format) {
    g.format_pending = false;
    publish_hdr();  // the format with the path drawn for it (D324)
    log_line("GraceUI's frame is drawn %s", g.hdr.path == grace::view::HdrPath::direct ? "directly"
                                            : g.hdr.path == grace::view::HdrPath::scrgb ? "in scRGB" : "in HDR10");
    return true;
  }
  ImGui_ImplDX12_Shutdown();
  g.dx12_live = false;
  if (!init_dx12_backend()) {
    turn_off("the DX12 backend could not be rebuilt for the swap chain's new format");
    return false;
  }
  // Shutdown marked every texture it saw as destroyed; the atlas was never the backend's: it is ours, still in place.
  ImTextureData* texture = ImGui::GetIO().Fonts->TexData;
  texture->SetTexID(static_cast<ImTextureID>(g.atlas_gpu.ptr));
  texture->SetStatus(ImTextureStatus_OK);
  for (Slot& slot : g.slots) {
    slot.fence_value = 0;
  }
  g.format_pending = false;
  publish_hdr();
  log_line("the DX12 backend was rebuilt for the frame it draws into; GraceUI's frame is drawn %s",
           g.hdr.path == grace::view::HdrPath::direct  ? "directly"
           : g.hdr.path == grace::view::HdrPath::scrgb ? "in scRGB"
                                                        : "in HDR10");
  return true;
}

BackBuffer* back_buffer(UINT index) noexcept {
  if (index >= kMaxBuffers || index >= g.buffer_count) {
    return nullptr;
  }
  BackBuffer& buffer = g.buffers[index];
  if (buffer.resource == nullptr) {
    ID3D12Resource* resource = nullptr;
    if (FAILED(g.swap_chain->GetBuffer(index, IID_PPV_ARGS(&resource)))) {
      return nullptr;
    }
    buffer.rtv.ptr = g.rtv_start.ptr + static_cast<SIZE_T>(index) * g.rtv_increment;
    g.device->CreateRenderTargetView(resource, nullptr, buffer.rtv);
    buffer.resource = resource;
    // D118: no reference is kept between frames. The swap chain keeps the buffer alive until ResizeBuffers or its own
    // end, and hooks.cpp calls mark_buffers_stale() before the one and unbind() after the other.
    resource->Release();
  }
  return &buffer;
}

// After ResizeBuffers: forget the old buffers and read the new size, count and format (D118).
void reread_swap_chain() noexcept {
  forget_back_buffers();
  DXGI_SWAP_CHAIN_DESC1 desc{};
  if (FAILED(g.swap_chain->GetDesc1(&desc))) {
    return;
  }
  g.width = desc.Width;
  g.height = desc.Height;
  display::set_size(g.width, g.height);  // a resize: the mods hear of it (D180)
  g.buffer_count = desc.BufferCount;
  if (desc.Format != g.format) {
    g.format = desc.Format;
    g.format_pending = g.ready;
  }
  g.display = display_space(g.swap_chain, g.window);  // a game's HDR switch resizes its buffers, often anew (D321)
  g.game = hooks::game_space(g.swap_chain);
  publish_hdr();
  // Which format and colour space a game uses with its HDR option on and off is read from here (D322).
  log_line("the swap chain's buffers after ResizeBuffers: %ux%u, %u buffers, format %d, display %s; the game's picture: "
           "%s",
           desc.Width, desc.Height, desc.BufferCount, static_cast<int>(desc.Format), display_word(g.display),
           game_word(g.game));
}

bool notice_showing(const grace::abi::NoticeList& notices, std::int64_t now_ms) noexcept {
  for (std::uint32_t i = 0; i < notices.count; ++i) {
    if (notices.items[i].live_at(now_ms)) {
      return true;
    }
  }
  return false;
}

// The test panel stands for GraceUI's own drawing: the notice-only mode draws nothing but notices (D88).
bool test_panel_on() noexcept {
  return state::test_panel.load(std::memory_order_relaxed) && !session::notice_only();
}

// Whether any panel is shown with a list to draw (its newest published one is checked when it is drawn).
bool panels_showing() noexcept {
  if (session::notice_only()) {
    return false;
  }
  grace::abi::Panels& panels = session::panels();
  for (std::uint32_t i = 0; i < grace::abi::kMaxPanels; ++i) {
    grace::abi::PanelView view;
    if (panels.view(i, view) && view.visible &&
        (panels.lists(i).published() != 0 || session::present().wants_frame(i, view.id))) {
      return true;  // a list to draw, or a callback that may give one (D259)
    }
  }
  return false;
}

bool wants_to_draw(const grace::abi::NoticeList& notices, std::int64_t now_ms) noexcept {
  // menu::drawing(): the menu's list was drawn last frame, so this one sees its close, and fades it out (D271).
  return test_panel_on() || input::wants_frames() || notice_showing(notices, now_ms) || panels_showing() ||
         menu::drawing();
}

// ---- Notices (D134, §3.8).

struct NoticeLine {
  const char* begin;
  const char* end;
};

// A notice's text in lines that fit `wrap` pixels, at most kNoticeLines; answers how many. Words wrap as Dear ImGui
// wraps them; a line feed ends a line.
int lay_out(ImFont* font, float size, float wrap, const char* text, const char* end, NoticeLine (&lines)[kNoticeLines]) {
  int count = 0;
  const char* at = text;
  while (at < end && count < kNoticeLines) {
    const char* feed = static_cast<const char*>(std::memchr(at, '\n', static_cast<std::size_t>(end - at)));
    const char* stop = feed != nullptr ? feed : end;
    const char* cut = font->CalcWordWrapPosition(size, at, stop, wrap);
    if (cut <= at) {
      cut = at + 1;  // not even one character fits: take one byte, then its continuation bytes
      while (cut < stop && (static_cast<unsigned char>(*cut) & 0xC0u) == 0x80u) {
        ++cut;
      }
    }
    lines[count++] = NoticeLine{at, cut};
    at = cut;
    if (at < end && *at == '\n') {
      ++at;
    }
    while (at < stop && *at == ' ') {
      ++at;
    }
  }
  return count;
}

// A line of a notice, with the room between two characters that would run into each other (D493): the runs between them
// as Dear ImGui draws them.
void draw_line(ImDrawList* list, ImFont* font, float size, ImVec2 at, ImU32 colour, const NoticeLine& line) {
  const std::string_view text(line.begin, static_cast<std::size_t>(line.end - line.begin));
  std::size_t run = 0;
  std::uint32_t last = 0;
  for (std::size_t next = 0; next < text.size();) {
    const std::size_t here = next;
    const std::uint32_t point = grace::view::next_code_point(text, next);
    const float room = last != 0 ? atlas::notice_room(last, point) : 0.0f;
    last = point;
    if (room > 0.0f) {
      const char* begin = line.begin + run;
      const char* end = line.begin + here;
      list->AddText(font, size, at, colour, begin, end);
      at.x += font->CalcTextSizeA(size, FLT_MAX, 0.0f, begin, end).x + room;
      run = here;
    }
  }
  list->AddText(font, size, at, colour, line.begin + run, line.end);
}

// Ember's icon is a triangle, rot's a circle, each with a mark of exclamation in the ground's colour (D25).
void draw_icon(ImDrawList* list, std::uint32_t tone, float x, float centre_y) {
  const ImU32 colour = kAccents[tone];
  const float half = kNoticeIcon * 0.5f;
  if (tone == GRACEUI_TONE_WARNING) {
    list->AddTriangleFilled(ImVec2(x + half, centre_y - half), ImVec2(x + kNoticeIcon, centre_y + half),
                            ImVec2(x, centre_y + half), colour);
  } else {
    list->AddCircleFilled(ImVec2(x + half, centre_y), half, colour, 16);
  }
  const ImU32 mark = opaque(kGround2);
  list->AddRectFilled(ImVec2(x + half - 1.0f, centre_y - half + 3.5f), ImVec2(x + half + 1.0f, centre_y + 1.5f), mark);
  list->AddRectFilled(ImVec2(x + half - 1.0f, centre_y + 2.5f), ImVec2(x + half + 1.0f, centre_y + 4.5f), mark);
}

// The Grace pointer (G31, D178), drawn in Dear ImGui's place for a holder that takes the mouse: at `at`, the hotspot, at
// the effective scale `s` and in the theme's colours. A text beam where Dear ImGui asks for one. Into the foreground
// list, within the room reserved at warm-up; warm-up's frame draws both once, so that their first use in play allocates
// nothing (invariant 10).
constexpr ImU32 tinted(std::uint32_t rgb, float alpha) noexcept {
  return (static_cast<ImU32>(alpha * 255.0f + 0.5f) << IM_COL32_A_SHIFT) | (opaque(rgb) & ~IM_COL32_A_MASK);
}

void draw_pointer(ImDrawList* list, ImVec2 at, ImGuiMouseCursor shape, float s, bool clear) {
  namespace pointer = grace::draw;
  const grace::tokens::Palette& colours = clear ? grace::tokens::kClear.colour : grace::tokens::kGrace.colour;
  const ImU32 edge = opaque(colours.gold_hi.rgb());
  const ImU32 fill = tinted(colours.ground_0.rgb(), pointer::kPointerFillAlpha);
  const ImU32 halo = tinted(colours.ground_0.rgb(), pointer::kPointerHaloAlpha);
  const float edge_width = (clear ? pointer::kPointerEdgeClear : pointer::kPointerEdge) * s;
  if (shape == ImGuiMouseCursor_TextInput) {
    const float half = pointer::kBeamHeight * s * 0.5f;
    const float stem = pointer::kBeamStem * s * 0.5f;
    const float bar = pointer::kBeamBar * s * 0.5f;
    const float pad = (pointer::kPointerHalo - pointer::kPointerEdge) * 0.5f * s;
    const ImVec4 parts[3] = {{at.x - stem, at.y - half, at.x + stem, at.y + half},
                             {at.x - bar, at.y - half, at.x + bar, at.y - half + edge_width},
                             {at.x - bar, at.y + half - edge_width, at.x + bar, at.y + half}};
    for (const ImVec4& r : parts) {
      list->AddRectFilled(ImVec2(r.x - pad, r.y - pad), ImVec2(r.z + pad, r.w + pad), halo, pad + stem);
    }
    for (const ImVec4& r : parts) {
      list->AddRectFilled(ImVec2(r.x, r.y), ImVec2(r.z, r.w), edge, stem);
    }
    return;
  }
  // The arrowhead, or one of a holder's other shapes (D374), each an outline round its hotspot: halo, fill, edge.
  const auto outline = [&](const auto& shape_points) {
    constexpr std::size_t n = std::tuple_size_v<std::remove_cvref_t<decltype(shape_points)>>;
    ImVec2 points[n];
    for (std::size_t i = 0; i < n; ++i) {
      points[i] = ImVec2(at.x + shape_points[i].x * s, at.y + shape_points[i].y * s);
    }
    constexpr int count = static_cast<int>(n);
    list->AddPolyline(points, count, halo, pointer::kPointerHalo * s, ImDrawFlags_Closed);
    list->AddConcavePolyFilled(points, count, fill);
    list->AddPolyline(points, count, edge, edge_width, ImDrawFlags_Closed);
  };
  switch (shape) {
    case ImGuiMouseCursor_ResizeAll: outline(pointer::kMoveOutline); break;
    case ImGuiMouseCursor_ResizeNWSE: outline(pointer::kResizeNwseOutline); break;
    case ImGuiMouseCursor_ResizeNESW: outline(pointer::kResizeNeswOutline); break;
    default: outline(pointer::kPointerOutline); break;
  }
}

// A mod's holder's shape (GRACEUI_POINTER_*, D374) as Dear ImGui names it.
ImGuiMouseCursor cursor_of(std::uint32_t shape) noexcept {
  switch (shape) {
    case GRACEUI_POINTER_TEXT: return ImGuiMouseCursor_TextInput;
    case GRACEUI_POINTER_MOVE: return ImGuiMouseCursor_ResizeAll;
    case GRACEUI_POINTER_RESIZE_NWSE: return ImGuiMouseCursor_ResizeNWSE;
    case GRACEUI_POINTER_RESIZE_NESW: return ImGuiMouseCursor_ResizeNESW;
    default: return ImGuiMouseCursor_Arrow;
  }
}

void draw_notices(const grace::abi::NoticeList& notices, std::int64_t now_ms) {
  const float display_width = static_cast<float>(g.width);
  const float width = std::min(kNoticeWidth, display_width - 2.0f * kNoticeMargin);
  ImFont* font = atlas::notice_font();
  if (width < 96.0f || font == nullptr) {
    return;
  }
  ImDrawList* list = ImGui::GetForegroundDrawList();
  const float size = font->LegacySize;
  const float line_height = atlas::notice_face_is_grace() ? atlas::kNoticeLineHeight : size + 4.0f;
  const float x1 = display_width - kNoticeMargin;
  const float x0 = x1 - width;
  float y = kNoticeMargin;
  // GraceUI's own first, then the mods', each oldest first: no mod's notices hide GraceUI's (0.2.108).
  std::uint32_t order[kNoticesDrawn];
  const std::uint32_t shown = grace::abi::notices_to_draw(notices, now_ms, order, kNoticesDrawn);
  for (std::uint32_t n = 0; n < shown && y < static_cast<float>(g.height); ++n) {
    const grace::abi::Notice& notice = notices.items[order[n]];
    const std::uint32_t tone = notice.tone <= GRACEUI_TONE_DANGER ? notice.tone : GRACEUI_TONE_NORMAL;
    const float icon = tone == GRACEUI_TONE_NORMAL ? 0.0f : kNoticeIcon + kNoticeIconGap;
    const float text_x = x0 + kNoticeAccent + kNoticePadX + icon;
    const float wrap = x1 - kNoticePadX - text_x;
    NoticeLine lines[kNoticeLines];
    char filled[session::kNoticeFilledBytes];
    const std::string_view words = session::notice_words(notice.view(), filled);  // the menu's key named (D393)
    const int count = lay_out(font, size, wrap, words.data(), words.data() + words.size(), lines);
    const float y1 = y + 2.0f * kNoticePadY + static_cast<float>(std::max(count, 1)) * line_height;
    list->AddRectFilled(ImVec2(x0, y), ImVec2(x1, y1), opaque(kGround2), kNoticeRadius);
    list->AddRect(ImVec2(x0, y), ImVec2(x1, y1), opaque(kRule), kNoticeRadius, 1.0f);
    list->AddRectFilled(ImVec2(x0, y), ImVec2(x0 + kNoticeAccent, y1), kAccents[tone], kNoticeRadius,
                        ImDrawFlags_RoundLeft);  // over the border: the accent is the card's left edge
    const float inset = (line_height - size) * 0.5f;
    if (icon > 0.0f) {
      draw_icon(list, tone, x0 + kNoticeAccent + kNoticePadX, y + kNoticePadY + line_height * 0.5f);
    }
    for (int line = 0; line < count; ++line) {
      draw_line(list, font, size, ImVec2(text_x, y + kNoticePadY + inset + static_cast<float>(line) * line_height),
                opaque(kInkHigh), lines[line]);
    }
    y = y1 + kNoticeGap;
  }
}

void draw_test_panel() {
#if defined(GRACEUI_TEST_EXPORTS)
  if (!test_panel_on()) {
    return;
  }
  constexpr ImU32 panel = (255u << IM_COL32_A_SHIFT) | (unsigned{GRACEUI_TEST_PANEL_B} << IM_COL32_B_SHIFT) |
                          (unsigned{GRACEUI_TEST_PANEL_G} << IM_COL32_G_SHIFT) |
                          (unsigned{GRACEUI_TEST_PANEL_R} << IM_COL32_R_SHIFT);
  constexpr ImU32 white = 0xFFFFFFFFu;
  // GraceUI's own drawing, on the menu's layer: above the mods' hud and panel layers, below their modals (D76).
  ImDrawList* list = ImGui::GetBackgroundDrawList();
  list->AddRectFilled(ImVec2(float{GRACEUI_TEST_PANEL_X0}, float{GRACEUI_TEST_PANEL_Y0}),
                      ImVec2(float{GRACEUI_TEST_PANEL_X1}, float{GRACEUI_TEST_PANEL_Y1}), panel);
  list->AddText(ImVec2(float{GRACEUI_TEST_TEXT_X}, float{GRACEUI_TEST_TEXT_Y}), white, GRACEUI_TEST_TEXT);
#endif
}

// ---- Panels (D76): each shown panel's newest list, moved to where its anchor puts it and clipped to it.

// The lists of one frame, by layer: hud, panel, modal.
struct PanelLayers {
  // The panels that stand in the world (D519), the farther first: beneath everything that lies on the display.
  struct Standing {
    ImDrawList* list;
    float away;
  };
  Standing world[grace::abi::kMaxPanels];
  int world_count;
  ImDrawList* lists[3][grace::abi::kMaxPanels];
  int counts[3];
  // The desktop's (G46), drawn after the menu: each open window's frame, then its content, back to front; and the
  // windowed area's frame, before the menu.
  ImDrawList* windows[2 * grace::desktop::kMaxWindows];
  int window_count;
  ImDrawList* area;
};

int layer_index(std::uint32_t layer) noexcept {
  return layer == GRACEUI_LAYER_HUD ? 0 : layer == GRACEUI_LAYER_PANEL ? 1 : 2;
}

// Lends `data`'s arrays to `list` for this frame, its commands' clips moved by (x0, y0) and kept within `bounds`
// (x0, y0, x1, y1): false if nothing of it is to be drawn.
// `front`: the panel whose screen leaves free what stands before it (g_fronts, D551), or -1.
bool lend(ImDrawList* list, grace::abi::DrawListData& data, float x0, float y0, const ImVec4& bounds,
          int front = -1) noexcept {
  list->CmdBuffer.resize(0);  // within the room reserved at warm-up: no allocation
  if (front >= 0) {
    ImDrawCmd begins;
    begins.UserCallback = &front_begins;
    // SAFETY: a panel's number, read back as one by front_begins and never followed.
    begins.UserCallbackData = reinterpret_cast<void*>(static_cast<std::uintptr_t>(front));
    list->CmdBuffer.push_back(begins);
  }
  for (const GraceUiDrawCommand& command : data.commands) {
    const ImTextureID texture = texture_of(command.texture);
    if (command.index_count == 0 || texture == ImTextureID{0}) {
      continue;  // nothing to draw, or a texture not yet on the GPU
    }
    ImDrawCmd cmd;
    cmd.ClipRect = ImVec4(std::max(command.clip_x0 + x0, bounds.x), std::max(command.clip_y0 + y0, bounds.y),
                          std::min(command.clip_x1 + x0, bounds.z), std::min(command.clip_y1 + y0, bounds.w));
    if (cmd.ClipRect.z <= cmd.ClipRect.x || cmd.ClipRect.w <= cmd.ClipRect.y) {
      continue;
    }
    cmd.TexRef = ImTextureRef(texture);
    cmd.VtxOffset = command.vertex_offset;  // the backend honours it (ImGuiBackendFlags_RendererHasVtxOffset)
    cmd.IdxOffset = command.index_offset;
    cmd.ElemCount = command.index_count;
    list->CmdBuffer.push_back(cmd);
  }
  if (list->CmdBuffer.Size <= (front >= 0 ? 1 : 0)) {
    return false;
  }
  if (front >= 0) {
    ImDrawCmd ends;
    ends.UserCallback = ImGui::GetPlatformIO().DrawCallback_ResetRenderState;  // the backend's own again
    list->CmdBuffer.push_back(ends);
  }
  // SAFETY: rule (4) above: the list's arrays, lent for this frame's RenderDrawData only.
  list->VtxBuffer.Data = reinterpret_cast<ImDrawVert*>(data.vertices.data());
  list->VtxBuffer.Size = list->VtxBuffer.Capacity = static_cast<int>(data.vertices.size());
  list->IdxBuffer.Data = data.indices.data();
  list->IdxBuffer.Size = list->IdxBuffer.Capacity = static_cast<int>(data.indices.size());
  return true;
}

// ---- On_present callbacks (D259): a panel drawn in each frame by its mod's callback, on this thread.

constinit thread_local bool t_in_callback = false;
constinit bool g_present_open = false;  // this thread's: the present store's frame begun and not yet ended
// The mods the present thread suspended, for GraceUI's own thread to name (serve_present).
constinit std::atomic<std::uint32_t> g_present_newly{0};
// A list that is not drawn is logged once for each connection of a mod (this thread's own).
constinit GraceUiConsumer g_present_refusal_logged[grace::abi::kMaxConsumers] = {};
// The callbacks' own clock (this thread's): the time of the last frame they were offered, and this frame's delta.
constinit std::int64_t g_present_last_qpc = 0;
constinit float g_present_delta = 1.0f / 60.0f;
constinit bool g_present_menu_open = false;  // GraceUI's menu, as this frame finds it
constexpr float kPresentDeltaMax = 0.25f;  // after a pause, at most this: time_us gives the wall clock
// The thread that draws frames, for a mod's thread that waits for one to end (present.h's `alive`): a handle of its own,
// made when a thread first draws. A frame generator takes over the swap chain and gives it back at any loading screen
// (D459), perhaps with a new thread each time: the last few threads' are kept, and one is closed only long after it was
// last the drawing thread's, when no mod's thread can still be looking at it.
struct PresentThread {
  HANDLE handle;
  DWORD id;
  ULONGLONG until;  // when it was last the one
};
constexpr ULONGLONG kThreadKept = 10'000;  // ms (EST)
constinit PresentThread g_present_threads[8]{};
constinit std::atomic<HANDLE> g_present_thread{nullptr};
constinit DWORD g_present_thread_id = 0;  // the last frame's

HANDLE handle_of_this_thread() noexcept {
  const DWORD me = GetCurrentThreadId();
  const ULONGLONG now = GetTickCount64();
  PresentThread* free = nullptr;
  for (PresentThread& kept : g_present_threads) {
    if (kept.id == g_present_thread_id) {
      kept.until = now;
    }
  }
  for (PresentThread& kept : g_present_threads) {
    if (kept.handle != nullptr && kept.id == me && WaitForSingleObject(kept.handle, 0) == WAIT_TIMEOUT) {
      return kept.handle;  // still this thread: a number may be another thread's once its own has ended
    }
    if (free == nullptr && (kept.handle == nullptr || now - kept.until >= kThreadKept)) {
      free = &kept;
    }
  }
  if (free == nullptr) {
    return nullptr;  // eight threads within ten seconds: a mod's wait goes without this one's
  }
  if (free->handle != nullptr) {
    CloseHandle(free->handle);
  }
  *free = {};
  // SAFETY: rule (1)'s kind, for a kernel handle: kept as said above.
  if (DuplicateHandle(GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(), &free->handle, SYNCHRONIZE, FALSE,
                      0) == 0) {
    free->handle = nullptr;
  }
  free->id = me;
  free->until = now;
  return free->handle;
}

bool present_thread_alive() noexcept {
  const HANDLE thread = g_present_thread.load(std::memory_order_acquire);
  return thread == nullptr || WaitForSingleObject(thread, 0) == WAIT_TIMEOUT;
}

// Once a frame, before the present store's frame begins: the thread noted, and the callbacks' delta.
void present_frame_starts() noexcept {
  const DWORD me = GetCurrentThreadId();
  if (me != g_present_thread_id) {
    g_present_thread.store(handle_of_this_thread(), std::memory_order_release);
    g_present_thread_id = me;
    session::present().set_alive(&present_thread_alive);
  }
  const std::int64_t now = qpc_now();
  if (g_present_last_qpc == 0) {
    g_present_delta = 1.0f / 60.0f;
  } else {
    const double seconds = static_cast<double>(now - g_present_last_qpc) /
                           static_cast<double>(g.qpc_frequency > 0 ? g.qpc_frequency : 1);
    g_present_delta = seconds < 0.0 ? 0.0f : seconds > kPresentDeltaMax ? kPresentDeltaMax : static_cast<float>(seconds);
  }
  g_present_last_qpc = now;
  g_present_menu_open = menu::open_now();
}

std::int64_t qpc_us(std::int64_t ticks) noexcept {
  const std::int64_t frequency = g.qpc_frequency > 0 ? g.qpc_frequency : 1;
  return ticks / frequency * 1000000 + ticks % frequency * 1000000 / frequency;
}

std::int64_t qpc_ns(std::int64_t ticks) noexcept {
  const std::int64_t frequency = g.qpc_frequency > 0 ? g.qpc_frequency : 1;
  return ticks / frequency * 1000000000 + ticks % frequency * 1000000000 / frequency;
}

void present_refused(const grace::abi::PresentHook& hook, const char* why) noexcept {
  state::present_refused.fetch_add(1, std::memory_order_relaxed);
  GraceUiConsumer& logged = g_present_refusal_logged[(hook.mod - 1) % grace::abi::kMaxConsumers];
  if (logged != hook.owner) {
    logged = hook.owner;
    log_line("a list from %s's on_present callback was not drawn: %s (logged once for this mod)", hook.id, why);
  }
}

// Calls `hook` for its panel, timed against its mod's budget. True if it answered DRAW with a list that fits its room
// and passes D76's check: the list is then in hook.list, moved to where the panel lies, for this frame.
bool run_hook(grace::abi::PresentHook& hook, const grace::abi::PanelView& view, const grace::abi::Rect& rect) noexcept {
  grace::abi::PresentHooks& hooks = session::present();
  GraceUiPresentFrame frame{};
  frame.size = sizeof frame;
  frame.panel = view.id;
  frame.frame = hooks.frames();
  frame.delta_seconds = g_present_delta;
  frame.x = rect.x0;
  frame.y = rect.y0;
  frame.width = view.desc.width;
  frame.height = view.desc.height;
  frame.display_width = g.width;
  frame.display_height = g.height;
  frame.flags = g_present_menu_open ? GRACEUI_PRESENT_MENU_OPEN : 0u;
  frame.spent_us = static_cast<float>(hooks.spent_before(hook.mod)) / 1000.0f;
  GraceUiDrawList list{};
  list.size = sizeof list;
  list.command_size = sizeof(GraceUiDrawCommand);
  std::uint32_t answer = GRACEUI_PRESENT_KEEP;
  bool threw = false;
  const std::int64_t start = qpc_now();
  frame.time_us = qpc_us(start);
  t_in_callback = true;
  try {
    answer = hook.callback(hook.user, &frame, &list);  // SAFETY: rule (5)
  } catch (...) {
    threw = true;  // it must not unwind across the boundary (D110): its mod's callbacks are suspended
  }
  t_in_callback = false;
  const std::int64_t spent = qpc_now() - start;
  frame_times::mods_ticks.fetch_add(spent, std::memory_order_relaxed);
  hooks.spent(hook, qpc_ns(spent));
  state::present_calls.fetch_add(1, std::memory_order_relaxed);
  if (threw) {
    hooks.faulted(hook);
    return false;
  }
  if (answer != GRACEUI_PRESENT_DRAW) {
    return false;
  }
  if (!grace::abi::present_list_fits(hook, list.vertex_count, list.index_count, list.command_count,
                                     list.command_size)) {
    present_refused(hook, "more than its hook's room, or a stride GraceUI does not read");
    return false;
  }
  if ((list.vertex_count != 0 && list.vertices == nullptr) || (list.index_count != 0 && list.indices == nullptr) ||
      (list.command_count != 0 && list.commands == nullptr)) {
    present_refused(hook, "a null array for a count that is not 0");
    return false;
  }
  grace::abi::DrawListData& data = hook.list;
  // SAFETY: rule (5): the counts were checked against the room reserved for them, so each copy stays within it and
  // allocates nothing; each array holds as many as its count, until the callback's return, which is behind us.
  data.vertices.assign(list.vertices, list.vertices + list.vertex_count);
  data.indices.assign(list.indices, list.indices + list.index_count);
  data.commands.resize(list.command_count);
  const auto* commands = static_cast<const unsigned char*>(static_cast<const void*>(list.commands));
  const std::size_t read = list.command_size < sizeof(GraceUiDrawCommand) ? list.command_size
                                                                          : sizeof(GraceUiDrawCommand);
  for (std::size_t i = 0; i < data.commands.size(); ++i) {
    data.commands[i] = GraceUiDrawCommand{};
    std::memcpy(&data.commands[i], commands + i * list.command_size, read);  // SAFETY: rule (5), as above
  }
  data.atlas_generation = list.atlas_generation;
  grace::abi::DrawContext checks;
  checks.width = view.desc.width;
  checks.height = view.desc.height;
  checks.textures = hook.textures;
  checks.texture_count = hook.texture_count;
  checks.atlas = grace::abi::kAtlasTexture;
  checks.atlas_generation = atlas::generation();
  const grace::abi::Refusal refusal = grace::abi::check_draw_list(data, checks);
  if (refusal != grace::abi::Refusal::none) {
    present_refused(hook, grace::abi::refusal_name(refusal));
    return false;
  }
  for (GraceUiDrawVert& vertex : data.vertices) {
    vertex.x += rect.x0;
    vertex.y += rect.y0;
  }
  data.placed_x = rect.x0;
  data.placed_y = rect.y0;
  state::present_drawn.fetch_add(1, std::memory_order_relaxed);
  return true;
}

// The present store's frame ended, once, after the frame's lists were taken back: every hook held is let go, and the
// mods suspended in it are passed to GraceUI's own thread.
void end_present_frame() noexcept {
  if (!g_present_open) {
    return;
  }
  g_present_open = false;
  const std::uint32_t newly = session::present().end_frame();
  if (newly != 0) {
    g_present_newly.fetch_or(newly, std::memory_order_acq_rel);
    hooks::wake();
  }
}

// A panel's list for this frame, its points moved where `rect` places it: its on_present callback's, or the newest its
// mod submitted. Null if there is none.
grace::abi::DrawListData* panel_data(std::uint32_t i, const grace::abi::PanelView& view,
                                     const grace::abi::Rect& rect) noexcept {
  grace::abi::PresentHook* hook = session::present().hook(i, view.id);
  if (hook != nullptr && run_hook(*hook, view, rect)) {
    return &hook->list;  // this frame's list, the callback's
  }
  grace::abi::DrawListData& data = session::panels().lists(i).read();
  if (data.serial == 0 || data.panel_generation != static_cast<std::uint32_t>(view.id >> 8) || data.commands.empty()) {
    return nullptr;  // nothing published yet, or a list of the slot's earlier panel
  }
  if (data.placed_x != rect.x0 || data.placed_y != rect.y0) {
    // Moved where the panel lies, once: the list stays this thread's until a newer one comes.
    const float dx = rect.x0 - data.placed_x;
    const float dy = rect.y0 - data.placed_y;
    for (GraceUiDrawVert& vertex : data.vertices) {
      vertex.x += dx;
      vertex.y += dy;
    }
    data.placed_x = rect.x0;
    data.placed_y = rect.y0;
  }
  return &data;
}

// The panel in slot `i` as it stands in the world in this frame (D519): its list in its own pixels, seen through its
// mod's camera, lent. Null if nothing of it is to be drawn; `away` is how deep in the picture the person is.
ImDrawList* standing_list(std::uint32_t i, const grace::abi::PanelView& view, float& away) noexcept {
  const float display_width = static_cast<float>(g.width);
  const float display_height = static_cast<float>(g.height);
  grace::draw::WorldScreen screen;
  if (!standing::stand(i, view, display_width, display_height, g_present_delta, screen)) {
    return nullptr;
  }
  depth_read::seen(screen, display_width, display_height);  // the depth test's points, while it is on (D560)
  const grace::abi::DrawListData* flat =
      panel_data(i, view, grace::abi::Rect{0.0f, 0.0f, view.desc.width, view.desc.height});
  if (flat == nullptr) {
    return nullptr;
  }
  grace::abi::DrawListData* data = standing::on_screen(i, *flat, screen, display_width, display_height);
  int front = -1;
  if (g.front_pso != nullptr && screen.seen.front.count != 0) {
    g_fronts[i] = grace::draw::front_seen(screen);
    front = g_fronts[i].count != 0 ? static_cast<int>(i) : -1;
  }
  if (data == nullptr ||
      !lend(g_panel_lists[i], *data, 0.0f, 0.0f, ImVec4(0.0f, 0.0f, display_width, display_height), front)) {
    return nullptr;
  }
  const grace::draw::WorldPlace& seen = screen.seen;
  away = (seen.beside.x - seen.camera.x) * seen.forward.x + (seen.beside.y - seen.camera.y) * seen.forward.y +
         (seen.beside.z - seen.camera.z) * seen.forward.z;
  return g_panel_lists[i];
}

// A panel's list for this frame, lent to its ImDrawList where `rect` places it and clipped to it and the display. Null
// if nothing of it is to be drawn.
ImDrawList* panel_list(std::uint32_t i, const grace::abi::PanelView& view, const grace::abi::Rect& rect) noexcept {
  const float display_width = static_cast<float>(g.width);
  const float display_height = static_cast<float>(g.height);
  grace::abi::DrawListData* drawn = panel_data(i, view, rect);
  if (drawn == nullptr) {
    return nullptr;
  }
  ImDrawList* list = g_panel_lists[i];
  if (!lend(list, *drawn, rect.x0, rect.y0,
            ImVec4(std::max(rect.x0, 0.0f), std::max(rect.y0, 0.0f), std::min(rect.x1, display_width),
                   std::min(rect.y1, display_height)))) {
    return nullptr;
  }
  return list;
}

// One of the desktop's frames (G46), as GraceUI's thread drew it for this desktop: null if it has none yet.
ImDrawList* chrome_list(std::uint32_t index, std::uint32_t generation) noexcept {
  grace::abi::DrawListBuffers* buffers = desk::chrome(index);
  ImDrawList* list = g_chrome_lists[index];
  if (buffers == nullptr || list == nullptr) {
    return nullptr;
  }
  grace::abi::DrawListData& data = buffers->read();
  if (data.serial == 0 || data.panel_generation != generation || data.commands.empty() ||
      !lend(list, data, 0.0f, 0.0f, ImVec4(0.0f, 0.0f, static_cast<float>(g.width), static_cast<float>(g.height)))) {
    return nullptr;
  }
  return list;
}

void gather_panels(PanelLayers& layers) noexcept {
  layers.counts[0] = layers.counts[1] = layers.counts[2] = 0;
  layers.window_count = 0;
  layers.world_count = 0;
  layers.area = nullptr;
  if (session::notice_only() || g_panel_lists[0] == nullptr) {
    return;
  }
  const float display_width = static_cast<float>(g.width);
  const float display_height = static_cast<float>(g.height);
  grace::abi::Panels& panels = session::panels();
  grace::abi::PresentHooks& present = session::present();
  present_frame_starts();
  present.begin_frame();
  g_present_open = true;
  // The windows' panels (G46) are seen here, and drawn below where the desktop puts them, never in their layer.
  static grace::abi::PanelView windows[grace::abi::kMaxPanels];  // this thread's alone
  bool window_seen[grace::abi::kMaxPanels] = {};
  for (std::uint32_t i = 0; i < grace::abi::kMaxPanels; ++i) {
    grace::abi::PanelView view;
    if (!panels.view(i, view) || !view.visible) {
      continue;
    }
    if ((view.desc.flags & grace::abi::kPanelWindow) != 0) {
      windows[i] = view;
      window_seen[i] = true;
      continue;
    }
    if (standing::stands(i, view.id)) {
      float away = 0.0f;
      if (ImDrawList* list = standing_list(i, view, away); list != nullptr) {
        int at = layers.world_count++;
        for (; at > 0 && layers.world[at - 1].away < away; --at) {
          layers.world[at] = layers.world[at - 1];
        }
        layers.world[at] = {list, away};
      }
      continue;
    }
    if (ImDrawList* list = panel_list(i, view, grace::abi::place(view.desc, display_width, display_height));
        list != nullptr) {
      const int layer = layer_index(view.desc.layer);
      layers.lists[layer][layers.counts[layer]++] = list;
    }
  }
  standing::watch_holder();
  // The desktop (G46): while the menu its snapshot is for is drawn, each open window's frame and content, back to front,
  // at the place GraceUI's thread gave it; and the windowed area's frame. Back from an Alt+Tab, the menu's last list
  // stays until its new holder's is there (G49), and its windows with it.
  const desk::Snapshot& snap = desk::snapshot();
  const std::uint32_t shown = input::menu_shown();
  if (snap.generation == 0 || shown == 0 || (snap.generation != shown && snap.generation != menu::drawing_generation())) {
    return;
  }
  if (snap.windowed) {
    layers.area = chrome_list(desk::kAreaChrome, snap.generation);
  }
  for (std::uint32_t n = 0; n < snap.count; ++n) {
    const desk::Drawn& d = snap.windows[n];
    if (ImDrawList* frame = chrome_list(d.chrome, snap.generation); frame != nullptr) {
      layers.windows[layers.window_count++] = frame;
    }
    if (d.panel_slot >= grace::abi::kMaxPanels || !window_seen[d.panel_slot] || windows[d.panel_slot].id != d.panel) {
      continue;  // not shown yet, or no longer
    }
    const grace::abi::Rect rect{d.x, d.y, d.x + d.w, d.y + d.h};
    if (ImDrawList* list = panel_list(d.panel_slot, windows[d.panel_slot], rect); list != nullptr) {
      layers.windows[layers.window_count++] = list;
    }
  }
}

// Takes back every array lent to a list (SAFETY (4)), so that no ImDrawList of GraceUI's points into a buffer.
void take_back(ImDrawList* list) noexcept {
  if (list != nullptr) {
    list->VtxBuffer.Data = nullptr;
    list->VtxBuffer.Size = list->VtxBuffer.Capacity = 0;
    list->IdxBuffer.Data = nullptr;
    list->IdxBuffer.Size = list->IdxBuffer.Capacity = 0;
  }
}

void take_back_panels() noexcept {
  for (ImDrawList* list : g_panel_lists) {
    take_back(list);
  }
  for (ImDrawList* list : g_chrome_lists) {
    take_back(list);
  }
  take_back(g_menu_list);
}

// Warm-up's last step (D134): one frame of Dear ImGui's, built and never submitted, which makes the foreground and
// background draw lists that the notices and the test panel use and reserves their room, so that no notice allocates
// on the present thread during play (invariant 10); and the panels' lists and the frame's draw data, with their room.
void prime_frame() {
  ImGuiIO& io = ImGui::GetIO();
  io.DisplaySize = ImVec2(static_cast<float>(std::max(g.width, 1u)), static_cast<float>(std::max(g.height, 1u)));
  io.DisplayFramebufferScale = ImVec2(1.0f, 1.0f);
  io.DeltaTime = 1.0f / 60.0f;
  ImGui_ImplDX12_NewFrame();
  ImGui::NewFrame();
  for (ImDrawList* list : {ImGui::GetForegroundDrawList(), ImGui::GetBackgroundDrawList()}) {
    list->VtxBuffer.reserve(kReservedVertices);
    list->IdxBuffer.reserve(kReservedIndices);
    list->CmdBuffer.reserve(16);
  }
  // The pointer's shapes once, off the display: their scratch room grows here, not at their first use in play.
  for (const ImGuiMouseCursor shape : {ImGuiMouseCursor_Arrow, ImGuiMouseCursor_TextInput, ImGuiMouseCursor_ResizeAll,
                                       ImGuiMouseCursor_ResizeNWSE, ImGuiMouseCursor_ResizeNESW}) {
    draw_pointer(ImGui::GetForegroundDrawList(), ImVec2(-1000.0f, -1000.0f), shape, 4.0f, true);
  }
  ImGui::Render();
  for (ImDrawList*& list : g_panel_lists) {
    list = IM_NEW(ImDrawList)(ImGui::GetDrawListSharedData());
    list->CmdBuffer.reserve(static_cast<int>(grace::abi::kDrawCommandsMax) + 2);  // and the two callbacks of D551
  }
  g_menu_list = IM_NEW(ImDrawList)(ImGui::GetDrawListSharedData());
  g_menu_list->CmdBuffer.reserve(static_cast<int>(grace::abi::kDrawCommandsMax));
  for (ImDrawList*& list : g_chrome_lists) {
    list = IM_NEW(ImDrawList)(ImGui::GetDrawListSharedData());
    list->CmdBuffer.reserve(static_cast<int>(grace::abi::kDrawCommandsMax));
  }
  g_frame = IM_NEW(ImDrawData)();
  g_frame->CmdLists.reserve(kFrameLists);
  g.qpc_last = qpc_now();
  g.primed = true;
}

void add_list(ImDrawList* list) {
  if (g_frame->CmdLists.Size < kFrameLists) {  // within the room reserved at warm-up
    g_frame->CmdLists.push_back(list);
    g_frame->TotalVtxCount += list->VtxBuffer.Size;
    g_frame->TotalIdxCount += list->IdxBuffer.Size;
  }
}

ImDrawData* build_frame(const grace::abi::NoticeList& notices, std::int64_t now_ms) {
  ImGuiIO& io = ImGui::GetIO();
  io.DisplaySize = ImVec2(static_cast<float>(g.width), static_cast<float>(g.height));
  io.DisplayFramebufferScale = ImVec2(1.0f, 1.0f);
  const std::int64_t now = qpc_now();
  const double seconds = static_cast<double>(now - g.qpc_last) / static_cast<double>(g.qpc_frequency);
  io.DeltaTime = seconds > 1e-6 ? static_cast<float>(seconds) : 1e-6f;
  g.qpc_last = now;
  ImGui_ImplDX12_NewFrame();
  input::before_imgui_frame(g.width, g.height);  // the holder's input, if a holder has it (D77, D125)
  ImGui::NewFrame();
  input::after_new_frame();
  draw_test_panel();
  draw_notices(notices, now_ms);  // the foreground list: above every layer but the holder's pointer (D76)
  ImDrawList* const foreground = ImGui::GetForegroundDrawList();
  std::uint32_t drawn = 0xFFFFFFFFu;  // none drawn (the test build's counters::kNoPointer)
  if (io.MouseDrawCursor) {
    // The Grace pointer in Dear ImGui's place (G31, D178): the shape it asked for, or a mod's holder's (D374), and none
    // of Dear ImGui's own drawn.
    const grace::input::Holder holder = input::capture().holder();
    const bool mods = holder.kind == grace::input::Kind::panel || holder.kind == grace::input::Kind::modal;
    const std::uint32_t asked = mods ? input::pointer_shape(holder.generation) : GRACEUI_POINTER_ARROW;
    const ImGuiMouseCursor shape = mods ? cursor_of(asked) : ImGui::GetMouseCursor();
    ImGui::SetMouseCursor(ImGuiMouseCursor_None);
    if (shape != ImGuiMouseCursor_None && ImGui::IsMousePosValid()) {
      draw_pointer(foreground, io.MousePos, shape, menu::bake_scale(g.height), menu::clear_theme());
      drawn = mods ? asked : shape == ImGuiMouseCursor_TextInput ? GRACEUI_POINTER_TEXT : GRACEUI_POINTER_ARROW;
    }
  }
#if defined(GRACEUI_TEST_EXPORTS)
  counters::pointer_shape.store(drawn, std::memory_order_relaxed);
#else
  (void)drawn;
#endif
  ImGui::Render();
  const ImDrawData* own = ImGui::GetDrawData();

  // The layers (D76): the panels that stand in the world (D519), then the mods' hud, then panel, then GraceUI's own drawing (the menu's layer), then the mods' modal,
  // then the notices (and Dear ImGui's cursor for a holder). Within a layer, panels in the order of their slots.
  PanelLayers layers;
  gather_panels(layers);
  g_frame->Clear();
  g_frame->Valid = true;
  g_frame->DisplayPos = ImVec2(0.0f, 0.0f);
  g_frame->DisplaySize = io.DisplaySize;
  g_frame->FramebufferScale = ImVec2(1.0f, 1.0f);
  g_frame->OwnerViewport = own->OwnerViewport;
  for (int i = 0; i < layers.world_count; ++i) {
    add_list(layers.world[i].list);
  }
  for (int layer = 0; layer < 2; ++layer) {
    for (int i = 0; i < layers.counts[layer]; ++i) {
      add_list(layers.lists[layer][i]);
    }
  }
  bool foreground_drawn = false;
  for (ImDrawList* list : own->CmdLists) {
    if (list == foreground) {
      foreground_drawn = true;
    } else {
      add_list(list);
    }
  }
  // GraceUI's menu, in GraceUI's own layer (D167): its newest list for the holder now, when the menu holds input, or
  // its last while it fades out after the player closed it, at its fade's alpha (D271).
  const menu::Frame menu_frame = menu::frame(g.width, g.height);
  const bool desktop_drawn = menu_frame.list != nullptr && !menu_frame.closing;
  if (desktop_drawn && layers.area != nullptr) {
    add_list(layers.area);  // the windowed area's frame (G46), around the menu
  }
  if (menu_frame.list != nullptr && g_menu_list != nullptr) {
    const bool fading = menu_frame.alpha < 1.0f || menu_frame.body_alpha < 1.0f || menu_frame.reveal_alpha < 1.0f ||
                        menu_frame.tinting;
    const bool room = menu_frame.list->vertices.size() <= kFadeVertices;
    if ((!fading || room || !menu_frame.closing) &&
        lend(g_menu_list, *menu_frame.list, 0.0f, 0.0f, ImVec4(0.0f, 0.0f, io.DisplaySize.x, io.DisplaySize.y))) {
      if (fading && room) {
        fade_into(*menu_frame.list, menu_frame);
        if (menu_frame.body_alpha < 1.0f && menu_frame.list->body_end > menu_frame.list->body_first) {
          menu::body_faded();  // for the test build: a frame drawn with a page's body fading in (D272)
        }
        if (menu_frame.reveal_alpha < 1.0f && menu_frame.list->reveal_end > menu_frame.list->reveal_first) {
          menu::reveal_faded();  // ... with something just opened fading in (D325)
        }
        if (menu_frame.tinting) {
          menu::tint_faded();  // ... with a new row's tint fading out
        }
        g_menu_list->VtxBuffer.Data = g_fade_vertices;  // SAFETY: rule (6): this thread's own, for this frame's call
      }
      add_list(g_menu_list);
    }
  }
  if (desktop_drawn) {
    for (int i = 0; i < layers.window_count; ++i) {
      add_list(layers.windows[i]);  // the desktop's windows (G46), in front of the menu, back to front
    }
  }
  for (int i = 0; i < layers.counts[2]; ++i) {
    add_list(layers.lists[2][i]);
  }
  if (foreground_drawn) {
    add_list(foreground);
  }
  if (layers.world_count + layers.counts[0] + layers.counts[1] + layers.counts[2] + layers.window_count > 0) {
    state::panel_frames.fetch_add(1, std::memory_order_relaxed);
    frame_times::drew_panels.store(true, std::memory_order_relaxed);  // D340, D487
  }
  return g_frame;
}

void record_and_submit(Slot& slot, const BackBuffer& buffer, ImDrawData* data) {
#if defined(GRACEUI_TEST_EXPORTS)
  const std::int64_t record_start = qpc_now();
#endif
  if (FAILED(slot.allocator->Reset()) || FAILED(slot.list->Reset(slot.allocator, nullptr))) {
    turn_off("a command allocator could not be reset");
    return;
  }
  ID3D12DescriptorHeap* const heaps[] = {g.srv_heap};
  g_recording_slot = static_cast<UINT>(&slot - g.slots);
  if (g.hdr.path == grace::view::HdrPath::direct) {
    transition(slot.list, buffer.resource, D3D12_RESOURCE_STATE_PRESENT, D3D12_RESOURCE_STATE_RENDER_TARGET);
    slot.list->OMSetRenderTargets(1, &buffer.rtv, FALSE, nullptr);
    slot.list->SetDescriptorHeaps(1, heaps);
    ImGui_ImplDX12_RenderDrawData(data, slot.list);
    ++g.draws;  // the backend advanced its frame index: keep step with it whatever follows (D119)
    transition(slot.list, buffer.resource, D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_PRESENT);
  } else {
    // D321: the frame drawn into GraceUI's own, as on an SDR screen, over what it covers cleared to transparent; then
    // composited into the back buffer in linear light over the same rectangle.
    const D3D12_RECT bounds = frame_bounds(data);
    transition(slot.list, g.frame, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_RENDER_TARGET);
    const float transparent[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    if (bounds.right > bounds.left && bounds.bottom > bounds.top) {
      slot.list->ClearRenderTargetView(g.frame_rtv, transparent, 1, &bounds);
    }
    slot.list->OMSetRenderTargets(1, &g.frame_rtv, FALSE, nullptr);
    slot.list->SetDescriptorHeaps(1, heaps);
    ImGui_ImplDX12_RenderDrawData(data, slot.list);
    ++g.draws;  // D119, as above
    transition(slot.list, g.frame, D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    transition(slot.list, buffer.resource, D3D12_RESOURCE_STATE_PRESENT, D3D12_RESOURCE_STATE_RENDER_TARGET);
    if (bounds.right > bounds.left && bounds.bottom > bounds.top) {
      slot.list->OMSetRenderTargets(1, &buffer.rtv, FALSE, nullptr);
      slot.list->SetGraphicsRootSignature(g.composite_root);
      slot.list->SetPipelineState(g.composite_pso);
      const float constants[4] = {grace::view::composite_scale(g.hdr),
                                  g.hdr.path == grace::view::HdrPath::scrgb ? 1.0f : 2.0f, 0.0f, 0.0f};
      slot.list->SetGraphicsRoot32BitConstants(0, 4, constants, 0);
      slot.list->SetGraphicsRootDescriptorTable(1, g.frame_srv);
      const D3D12_VIEWPORT viewport{0.0f, 0.0f, static_cast<float>(g.width), static_cast<float>(g.height), 0.0f, 1.0f};
      slot.list->RSSetViewports(1, &viewport);
      slot.list->RSSetScissorRects(1, &bounds);
      slot.list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
      slot.list->DrawInstanced(3, 1, 0, 0);
      state::hdr_composites.fetch_add(1, std::memory_order_relaxed);
    }
    transition(slot.list, buffer.resource, D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_PRESENT);
  }
  if (FAILED(slot.list->Close())) {
    turn_off("a frame's command list could not be closed");
    return;
  }
  ID3D12CommandList* const lists[] = {slot.list};
  const std::int64_t submit_start = qpc_now();
#if defined(GRACEUI_TEST_EXPORTS)
  counters::record_ns.store(frame_times::ns_of(submit_start - record_start), std::memory_order_relaxed);  // D524
#endif
  g.queue->ExecuteCommandLists(1, lists);
  const HRESULT signalled = g.queue->Signal(g.fence, ++g.fence_last);
  frame_times::driver_ticks.fetch_add(qpc_now() - submit_start, std::memory_order_relaxed);
  if (FAILED(signalled)) {
    turn_off("the present queue refused GraceUI's fence");
    return;
  }
  slot.fence_value = g.fence_last;
  if (state::frames_drawn.fetch_add(1, std::memory_order_relaxed) == 0) {
    hooks::wake();  // the start's notices begin their time (D484)
  }
  state::reach_frame_step(10);  // D230
}

// The module an object's class lives in, by its AddRef: a mod may lay hooks of its own over other entries of the table.
std::uintptr_t layer_of(IUnknown* object, char (&name)[lead::kNameBytes]) noexcept {
  // SAFETY: a COM object starts with its vtable's address, whose second entry is AddRef's: read as numbers.
  return lead::module_of((*reinterpret_cast<const std::uintptr_t* const*>(object))[1], name, sizeof name);
}

// Everything of GraceUI's is made with the device its present queue names (D460), not with the one the swap chain's
// buffers name: beside mods that wrap Direct3D 12's objects these are two faces of one device, and a command list made
// with one mod's reaches another's queue as an object it does not know (the owner's run of 2026-12-24, 23:35: a crash
// in D3D12Core.dll). Beside such a mod the two are looked at even where they are one, for a mod may answer its own
// device for a queue that is not its own: the device must be of the queue's own module, or the one it stands before.
// False, and why said once: nothing is drawn on this queue.
bool use_device_of(ID3D12CommandQueue* queue) noexcept {
  ID3D12Device* own = nullptr;
  if (FAILED(queue->GetDevice(IID_PPV_ARGS(&own))) || own == nullptr) {
    return false;
  }
  if (own == g.device && !hooks::beside_mod()) {
    own->Release();
    return true;
  }
  char queues[lead::kNameBytes] = {};
  char named[lead::kNameBytes] = {};
  const std::uintptr_t layer = layer_of(queue, queues);
  if (layer_of(own, named) != layer) {
    unsigned layers = 0;
    auto* const under = static_cast<IUnknown*>(grace_host_under(own, &layers));
    own->Release();
    own = nullptr;
    char ignored[lead::kNameBytes] = {};
    if (layers == 0 || FAILED(under->QueryInterface(IID_PPV_ARGS(&own))) || layer_of(own, ignored) != layer) {
      release(own);
    }
    under->Release();
  }
  const bool made = g.fence != nullptr || g_bake.load(std::memory_order_acquire) != Bake::none;
  if (own == nullptr || (own != g.device && made)) {
    release(own);
    static constinit bool told = false;
    if (!told) {
      told = true;
      log_line("a present queue of %s's names %s's device%s: GraceUI does not draw on it", queues, named,
               made ? ", another than GraceUI's objects are made with" : "");
    }
    return false;
  }
  if (own == g.device) {
    own->Release();
    return true;
  }
  char buffers[lead::kNameBytes] = {};
  layer_of(g.chain_device, buffers);
  log_line("the present queue is %s's, the swap chain's buffers name %s's device: GraceUI draws with the queue's", queues,
           buffers);
  release(g.device);
  g.device = own;
  return true;
}

// Warm-up (D117, D139 as amended): the faces sealed and the bake asked of GraceUI's thread; nothing drawn until it is
// done; then the renderer built on this thread, which records the atlas's one upload. Answers whether it is ready.
bool warm_up() {
  switch (g_bake.load(std::memory_order_acquire)) {
    case Bake::none:
      session::registry().seal_faces();  // from now on register_face answers too late (D80)
      g_baked.device = g.device;
      g_bake.store(Bake::asked, std::memory_order_release);
      state::reach_frame_step(4);  // D230
      hooks::wake();
      return false;
    case Bake::asked:
    case Bake::baking: return false;
    case Bake::failed:
      turn_off("the shared atlas could not be baked");
      return false;
    case Bake::done: break;
  }
  state::reach_frame_step(5);  // D230
  if (!build_renderer()) {
    turn_off("the renderer could not be built on the game's device");
    return false;
  }
  return true;
}

// ---- Letting go of the game's device (L3). Direct3D 12 hands out one device per adapter while any reference to it
// lives, so a reference of GraceUI's would hand a game that recreates its device after a removal the removed one again,
// and would keep a replaced device's memory for the session. Once the device is removed or changed, GraceUI releases
// everything it made on it and the device itself, as soon as no frame of its own can still be on the GPU (at once for
// a removed device), never waiting; the render path stays off for the session (a later version rebuilds on the new one).

void release_device_objects() {
  if (g.dx12_live) {
    g.dx12_live = false;
    ImGui_ImplDX12_Shutdown();  // releases the backend's own objects; it waits for nothing
  }
  for (Slot& slot : g.slots) {
    release(slot.list);
    release(slot.allocator);
  }
  release(g.upload_list);
  release(g.upload_allocator);
  release(g.atlas_upload);
  release(g.atlas);
  release(g_baked.upload);
  release(g_baked.texture);
  for (GpuTexture& texture : g.textures) {
    release(texture.upload);
    release(texture.resource);
  }
  release_maps();
  release_hdr_frame();
  release_front();
  release(g.front_vs);
  release(g.front_ps);
  release(g.composite_root);
  release(g.composite_vs);
  release(g.composite_ps);
  release(g.rtv_heap);
  release(g.srv_heap);
  release(g.fence);
  release(g.retired_queue);
  release(g.queue);
  forget_back_buffers();
  g.swap_chain = nullptr;
  release(g.device);
  release(g.chain_device);
  g_baked.device = nullptr;
  state::queue_method.store(QueueMethod::none, std::memory_order_relaxed);
}

void try_teardown() noexcept {
  if (g.device == nullptr) {
    g.teardown = false;
    return;
  }
  Bake asked = Bake::asked;
  g_bake.compare_exchange_strong(asked, Bake::failed, std::memory_order_acq_rel);  // not begun: it never will be
  if (g_bake.load(std::memory_order_acquire) == Bake::baking) {
    return;  // GraceUI's thread is making the atlas on this device: the next frame looks again
  }
  for (const MapSlot& map : g_maps) {
    if (map.phase.load(std::memory_order_acquire) == Phase::lent) {
      return;  // ... or a map's or a picture's texture (D525)
    }
  }
  const bool removed = g.device->GetDeviceRemovedReason() != S_OK;
  if (!removed && g.fence != nullptr && !fence_passed(g.fence_last)) {
    return;  // GraceUI's last frames are still on the GPU
  }
  try {
    release_device_objects();
  } catch (...) {
    log_line("letting go of the game's device failed (an exception): GraceUI holds it still");
    g.teardown = false;
    return;
  }
  g.teardown = false;
  log_line("GraceUI let go of the game's Direct3D 12 device and everything it made on it");
}

void begin_teardown(const char* why) noexcept {
  turn_off(why);
  g.teardown = true;
  try_teardown();
}

#if defined(GRACEUI_TEST_EXPORTS)
constinit std::atomic<bool> g_test_turn_off{false};
#endif

}  // namespace

void bind(IDXGISwapChain3* swap_chain, ID3D12Device* device, const DXGI_SWAP_CHAIN_DESC1& desc, HWND window) {
  if (g.off) {
    device->Release();  // the render path is off for the session: nothing is made on any device again
    return;
  }
  if (g.chain_device != nullptr && !dxgi::same_device(g.chain_device, device)) {
    // GraceUI 0.1 draws on the device of the first swap chain it binds; a later version rebuilds on a new one. The old
    // device and everything made on it are let go (L3).
    device->Release();
    begin_teardown("the game's Direct3D 12 device changed");
    return;
  }
  if (g.chain_device == nullptr) {
    g.chain_device = device;
    g.device = device;  // until the present queue is found, which may name another layer's (use_device_of)
    g.device->AddRef();
  } else {
    // The same device, though a mod beside may name it by another object by now (D459, D475): one reference is enough,
    // on the one that this swap chain's buffers name.
    g.chain_device->Release();
    g.chain_device = device;
  }
  if (g.ready && desc.Format != g.format) {
    g.format_pending = true;
  }
  if (g.ready && window != g.window) {
    ImGui_ImplWin32_Shutdown();
    if (!ImGui_ImplWin32_Init(window)) {
      turn_off("the Win32 backend could not move to the new swap chain's window");
      return;
    }
  }
  g.swap_chain = swap_chain;
  g.window = window;
  g.width = desc.Width;
  g.height = desc.Height;
  display::set_size(g.width, g.height);  // a bound swap chain's size (D180)
  g.buffer_count = desc.BufferCount;
  g.format = desc.Format;
  g.display = display_space(swap_chain, window);  // for the HDR path (D321, D324)
  g.game = hooks::game_space(swap_chain);
  publish_hdr();
  forget_back_buffers();
  g_buffers_stale.store(false, std::memory_order_relaxed);
  state::bound.store(true, std::memory_order_relaxed);
  state::binds.fetch_add(1, std::memory_order_relaxed);
  log_line("bound a Direct3D 12 swap chain: %ux%u, %u buffers, format %d, display %s; the game's picture: %s", desc.Width,
           desc.Height, desc.BufferCount, static_cast<int>(desc.Format), display_word(g.display), game_word(g.game));
}

void unbind() noexcept {
  forget_back_buffers();
  g.swap_chain = nullptr;
  retire_queue();  // the next swap chain may present with another queue: it is found again (D116)
  state::bound.store(false, std::memory_order_relaxed);
  log_line("the bound swap chain has ended");
}

bool has_queue() noexcept { return g.queue != nullptr; }

ID3D12Device* device() noexcept { return g.chain_device; }
ID3D12Device* own_device() noexcept { return g.device; }

void shown(Shown& out) noexcept {
  if (!g.off && g.swap_chain != nullptr) {
    out = {g.device, g.queue, g.width, g.height};
  }
}

void set_queue(ID3D12CommandQueue* queue, QueueMethod method) noexcept {
  if (queue == g.queue) {
    queue->Release();
    return;
  }
  if (!use_device_of(queue)) {
    queue->Release();
    return;
  }
  retire_queue();
  // The DX12 backend keeps the first queue it was given for its own texture path only, which never runs (D117).
  g.queue = queue;
  state::queue_method.store(method, std::memory_order_relaxed);
  state::reach_frame_step(3);  // D230
  log_line("present queue found: %s", method_name(method));
}

void mark_buffers_stale() noexcept { g_buffers_stale.store(true, std::memory_order_release); }

void render() {
#if defined(GRACEUI_TEST_EXPORTS)
  if (g_test_turn_off.exchange(false, std::memory_order_acq_rel)) {
    turn_off("a test asked for it");
  }
#endif
  if (g.teardown) {
    try_teardown();
  }
  if (g.off || g.swap_chain == nullptr) {
    return;
  }
  if (g.device->GetDeviceRemovedReason() != S_OK) {
    begin_teardown("the game's Direct3D 12 device was removed");
    return;
  }
  if (g_buffers_stale.exchange(false, std::memory_order_acquire)) {
    reread_swap_chain();
  }
  if (hooks::take_game_space_said()) {
    if (const grace::view::GameSpace said = hooks::game_space(g.swap_chain); said != g.game) {
      g.game = said;
      g_game.store(static_cast<std::uint8_t>(said), std::memory_order_relaxed);
      log_line("the game's picture is %s now, by its own word", game_word(said));
    }
  }
  if (g.queue == nullptr) {
    return;
  }
  release_retired_queue_when_done();
  if (g.retired_queue != nullptr) {
    state::frames_skipped_busy.fetch_add(1, std::memory_order_relaxed);
    return;  // nothing on the new present queue until GraceUI's work on the old one has passed (L11)
  }
  if (!g.ready && !warm_up()) {
    return;
  }
  if (!finish_atlas()) {
    return;
  }
  update_textures();  // a mod's texture: drawable once copied, released once its mod has gone, or uploaded now
  // With empty buffers nothing is drawn, and nothing of the HDR path is made: a 0 by 0 frame would fail, and turn the
  // path off for the session. The change waits for the buffers' next size.
  if (g.width != 0 && g.height != 0) {
    const grace::view::HdrChoice wanted = wanted_hdr();
    if (hdr_rebuild_needed(wanted)) {
      g.hdr_pending = true;
    } else {
      g.hdr.paper_white = wanted.paper_white;  // a new paper white is a root constant: at once
      g.hdr.hdr = wanted.hdr;
      publish_hdr();
    }
    if ((g.format_pending || g.hdr_pending) && !rebuild(wanted)) {
      return;
    }
  }
  // A mod's capture (D369): its frame described, or its copy recorded and submitted, before GraceUI's frame is built,
  // so that no menu, panel, notice or chat box of GraceUI's is in it, whether or not GraceUI draws this frame.
  if (capture::wanted() && g.width != 0 && g.height != 0) {
    if (const BackBuffer* shown = back_buffer(g.swap_chain->GetCurrentBackBufferIndex()); shown != nullptr) {
      grace::pictures::Source source = grace::pictures::Source::srgb;
      float white = grace::view::kSrgbWhite;
      const grace::view::HdrChoice frame = frame_hdr();
      if (frame.path == grace::view::HdrPath::scrgb) {
        source = grace::pictures::Source::scrgb;  // a float buffer is linear, on any display
        white = frame.paper_white;
      } else if (frame.path == grace::view::HdrPath::hdr10) {
        source = grace::pictures::Source::hdr10;
        white = frame.paper_white;
      }
      capture::record(g.device, g.queue, shown->resource, g.format, g.width, g.height, source,
                      grace::pictures::source_factor(source, white));
    }
  }
  if (!g.primed) {
    prime_frame();
  }
  const std::int64_t now_ms = input::now_ms();
  const grace::abi::NoticeList& notices = session::notices().read();
  if (!wants_to_draw(notices, now_ms) || g.width == 0 || g.height == 0) {
    input::rendered();  // the overlay is live with nothing to draw: the input half's watchdog hears it
    return;             // the frame passes through untouched
  }
  Slot& slot = g.slots[g.draws % kSlots];
  if (!fence_passed(slot.fence_value)) {
    // The GPU still has this slot's last frame: skip this one rather than wait (invariant 10). No heartbeat for the
    // watchdog: a holder whose view cannot be drawn for 2 s ends (no_render, L5).
    state::frames_skipped_busy.fetch_add(1, std::memory_order_relaxed);
    return;
  }
  const BackBuffer* buffer = back_buffer(g.swap_chain->GetCurrentBackBufferIndex());
  if (buffer == nullptr) {
    return;
  }
  // Whatever happens below, an exception included: no list of GraceUI's keeps an array lent to it, and the present
  // store's frame ends, so that no mod's thread waits for it (D259).
  struct FrameEnd {
    FrameEnd() = default;
    FrameEnd(const FrameEnd&) = delete;
    FrameEnd& operator=(const FrameEnd&) = delete;
    ~FrameEnd() {
      take_back_panels();
      end_present_frame();
    }
  } const frame_end;
  ImDrawData* data = build_frame(notices, now_ms);
  if (data != nullptr && data->TotalVtxCount != 0 && data->DisplaySize.x > 0.0f && data->DisplaySize.y > 0.0f) {
    data->Textures = nullptr;  // D117: the backend's texture path never runs; the atlas is already on the GPU
    record_and_submit(slot, *buffer, data);
  }
  if (!g.off) {
    input::rendered();  // drawn: the input half's watchdog hears it (2 s without one ends a holder)
  }
}

void turn_off(const char* why) noexcept {
  if (!g.off) {
    g.off = true;
    state::render_off.store(true, std::memory_order_release);
    log_line("the render path is off for this session: %s", why);
    // A holder's view can no longer be drawn: its input ends (D100); and with no menu to open, every input passes to
    // the game from now on, the menu key included (L4).
    input::turn_off("the render path is off");
  }
}

void serve_bake() noexcept {
  Bake asked = Bake::asked;
  if (!g_bake.compare_exchange_strong(asked, Bake::baking, std::memory_order_acq_rel)) {
    return;
  }
  bool baked = false;
  try {
    baked = bake_atlas();
  } catch (const ImGuiAssertion& failed) {
    log_line("the shared atlas could not be baked: a Dear ImGui assertion at line %d: %.80s", failed.line,
             failed.expression);
  } catch (...) {
    log_line("the shared atlas could not be baked: an exception");
  }
  g_bake.store(baked ? Bake::done : Bake::failed, std::memory_order_release);
}

void serve_present() noexcept {
  std::uint32_t newly = g_present_newly.exchange(0, std::memory_order_acq_rel);
  for (std::uint32_t m = 0; newly != 0 && m < grace::abi::kMaxConsumers; ++m) {
    if ((newly & (1u << m)) == 0) {
      continue;
    }
    newly &= ~(1u << m);
    const std::uint32_t mod = m + 1;
    grace::abi::PresentHooks& present = session::present();
    const GraceUiConsumer owner = present.suspended_owner(mod);
    char id[GRACEUI_ID_MAX + 1] = {};
    grace::abi::ConsumerInfo info;
    if (owner == 0 || !present.suspended_id(mod, id) || session::consumers().owner_of(owner) != mod ||
        !session::consumers().info_of(mod, info)) {
      continue;  // it has gone since: its disconnect kept its id (abi1::forget)
    }
    if (session::suspend_present(id)) {
      state::present_suspended.fetch_add(1, std::memory_order_relaxed);
    }
    const bool by_fault = present.suspended_by_fault(mod);
    log_line("%s's on_present callbacks are suspended for this session: %s", id,
             by_fault ? "an exception left one" : "over 0.5 ms a frame together for 120 frames running");
    if (by_fault) {
      session::own_notice(0, GRACEUI_TONE_WARNING, "%s's drawing in each frame failed, so it is off for this session.",
                          info.name);
    } else {
      session::own_notice(0, GRACEUI_TONE_WARNING,
                          "%s slowed the game's frames, so what it draws in each frame is off for this session.",
                          info.name);
    }
  }
}

bool in_present_callback() noexcept { return t_in_callback; }

bool offer_map(std::uint32_t slot, std::vector<std::uint8_t>& pixels, std::uint32_t width, std::uint32_t height,
               std::uint32_t serial) noexcept {
  if (slot >= kTextureSlots || width == 0 || height == 0 || pixels.size() != std::size_t{width} * height * 4) {
    return false;
  }
  MapSlot& map = g_maps[slot];
  if (map.phase.load(std::memory_order_acquire) != Phase::none) {
    return false;  // the last offer is on its way
  }
  try {
    map.pixels = new std::vector<std::uint8_t>(std::move(pixels));
  } catch (...) {
    return false;
  }
  pixels.clear();
  map.width = width;
  map.height = height;
  map.serial = serial;
  map.phase.store(Phase::offered, std::memory_order_release);
  return true;
}

std::uint32_t map_drawable(std::uint32_t slot) noexcept {
  return slot < kTextureSlots ? g_maps[slot].drawable.load(std::memory_order_acquire) : 0;
}

std::uint32_t map_failed(std::uint32_t slot) noexcept {
  return slot < kTextureSlots ? g_maps[slot].failed.load(std::memory_order_acquire) : 0;
}

void want_picture(std::uint32_t slot, std::uint32_t serial) noexcept {
  if (slot >= kPanelSlot && slot < kTextureSlots) {
    g_maps[slot].wanted.store(serial, std::memory_order_release);
  }
}

void make_maps() noexcept {
  for (MapSlot& map : g_maps) {
    if (map.phase.load(std::memory_order_acquire) != Phase::lent) {
      continue;
    }
    make_image(map.device, map.made, map.footprint, map.width, map.height, map.pixels->data());
    map.device->Release();
    map.device = nullptr;
    delete map.pixels;  // in the upload buffer by now, or never to be
    map.pixels = nullptr;
    map.phase.store(Phase::made, std::memory_order_release);
  }
}

void reclaim_maps() noexcept {
  for (MapSlot& map : g_maps) {
    if (map.phase.load(std::memory_order_acquire) == Phase::over) {
      delete map.pixels;  // freed here, on GraceUI's thread, never on the present thread (invariant 10)
      map.pixels = nullptr;
      map.phase.store(Phase::none, std::memory_order_release);
    }
  }
}

bool hdr_now() noexcept { return g_hdr_now.load(std::memory_order_relaxed); }

std::uint32_t buffer_format_now() noexcept { return g_format.load(std::memory_order_relaxed); }

HdrState hdr_state() noexcept {
  return {static_cast<grace::view::HdrPath>(g_hdr_path.load(std::memory_order_relaxed)),
          static_cast<grace::view::DisplaySpace>(g_display.load(std::memory_order_relaxed)),
          static_cast<grace::view::GameSpace>(g_game.load(std::memory_order_relaxed)),
          g_paper_white.load(std::memory_order_relaxed)};
}

std::uint32_t maps_drawn() noexcept {
  std::uint32_t n = 0;
  for (std::uint32_t slot = 0; slot < kMapTextures; ++slot) {
    n += g_maps[slot].drawable.load(std::memory_order_acquire) != 0 ? 1 : 0;
  }
  return n;
}

#if defined(GRACEUI_TEST_EXPORTS)
void test_turn_off() noexcept { g_test_turn_off.store(true, std::memory_order_release); }
#endif

}  // namespace draw
}  // namespace grace::host
