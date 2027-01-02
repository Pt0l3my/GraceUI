// The depth test's reading, on the presenting thread, and its objects and lines, on GraceUI's own (depth_read.h).
//
// SAFETY: the casts here are of two places Direct3D mapped, one for each slot of them, written only while the slot is the
// presenting thread's and read only once the GPU is done with it; and of a function's address copied out of
// GetProcAddress's answer.
#include "depth_read.h"

#include <d3dcompiler.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <new>
#include <span>

#include "frame_times.h"
#include "grace/draw/depth_points.h"
#include "hooks.h"
#include "hooks_depth.h"
#include "input.h"
#include "log.h"

namespace grace::host::depth_read {
namespace {

using grace::draw::DepthFit;
using grace::draw::DepthPoints;
using grace::draw::DepthVerdict;
using grace::draw::kDepthPoints;
using hooks_depth::Why;

constexpr UINT kSlots = 3;
constexpr std::int64_t kEveryMs = 100;      // between two readings
constexpr std::uint64_t kLineMs = 10'000;   // between two lines, while anything is read or meant to be
constexpr std::uint64_t kEndsMs = 600'000;
constexpr int kLines = 40;                  // at most, but for the first and the last
constexpr int kDoubt = 20;                  // readings in a row that don't fit, before another picture is tried
constexpr int kOthers = 6;                  // how often that is said
constexpr float kTurned = 0.002f;           // radians in a frame: the camera turns
constexpr float kMoved = 0.01f;             // metres in a frame: it moves
constexpr float kFast = 0.01f;              // of the display's height, that the person goes in a frame: it turns fast
constexpr float kWanders = 1.2f;            // the largest near distance by the least: a camera has one and keeps it
constexpr UINT64 kPointBytes = kDepthPoints * 4 * sizeof(float);  // a constant buffer's own steps of 256
constexpr UINT64 kReadBytes = kDepthPoints * sizeof(float);       // a texture's row in a buffer: steps of 256, at 512
static_assert(kPointBytes % 256 == 0 && kReadBytes % 512 == 0);

constexpr char kHlsl[] = R"(
cbuffer Points : register(b0) { float4 at[256]; };
Texture2D<float> depth : register(t0);
float4 vs_main(uint id : SV_VertexID) : SV_Position {
  float2 p = float2((id << 1) & 2, id & 2);
  return float4(p * float2(2, -2) + float2(-1, 1), 0, 1);
}
float ps_main(float4 where : SV_Position) : SV_Target {
  uint width, height;
  depth.GetDimensions(width, height);
  float2 to = at[(uint)where.x].xy * float2(width, height);
  return depth.Load(int3((int2)to, 0));
}
)";
static_assert(kDepthPoints == 256);  // the shader's

struct Slot {
  ID3D12CommandAllocator* allocator = nullptr;
  ID3D12GraphicsCommandList* list = nullptr;
  ID3D12Resource* target = nullptr;  // a row of numbers, in COPY_SOURCE between frames
  D3D12_CPU_DESCRIPTOR_HANDLE target_view{};
  D3D12_CPU_DESCRIPTOR_HANDLE picture_cpu{};
  D3D12_GPU_DESCRIPTOR_HANDLE picture_gpu{};
  D3D12_GPU_DESCRIPTOR_HANDLE points_gpu{};
  float* points = nullptr;        // mapped for good
  const float* read = nullptr;    // likewise
  UINT64 fence = 0;
  DepthPoints at;
  bool moving = false;            // the camera turned or went since the frame before
  float went = 0;                 // how far the person went on the display in that frame, in parts of its height
  int after = 0;                  // which picture it was (DepthWatch::own)
  std::atomic<bool> full{false};  // from its handing in until GraceUI's thread has read it
};

// Made at the first test. Let go if the device is removed or changed, as all of GraceUI's is (L3); else there for good.
struct Gpu {
  ID3D12Device* device = nullptr;
  ID3D12RootSignature* root = nullptr;
  ID3D12PipelineState* pso = nullptr;
  ID3D12DescriptorHeap* target_heap = nullptr;
  ID3D12DescriptorHeap* heap = nullptr;
  ID3D12Resource* upload = nullptr;
  ID3D12Resource* readback = nullptr;
  ID3D12Fence* fence = nullptr;
  std::array<Slot, kSlots> slots{};
};

constexpr std::size_t kWhys = static_cast<std::size_t>(Why::not_held) + 1;

// Between the two threads.
constinit std::atomic<bool> g_on{false};            // the presenting thread reads
constinit std::atomic<Gpu*> g_gpu{nullptr};         // whole, once it is there; taken away by the presenting thread alone
constinit std::atomic<Gpu*> g_gone{nullptr};        // what it took away, for GraceUI's own thread to let go
constinit std::atomic<UINT64> g_handed{0};          // the fence's value after the last list
constinit std::atomic<bool> g_wants_device{false};
constinit std::atomic<ID3D12Device*> g_device{nullptr};  // with a reference, from a frame to GraceUI's thread
constinit std::atomic<ID3D12Resource*> g_old{nullptr};   // a picture let go, until the GPU is done with it...
constinit std::atomic<UINT64> g_old_fence{0};            // ... past this
constinit std::atomic<HRESULT> g_refused{S_OK};          // Direct3D's word, at which it ends for good
constinit std::atomic<int> g_after{0};                   // which picture is read
constinit std::atomic<std::uint32_t> g_seen{0};          // frames with a screen in the world
constinit std::atomic<std::uint32_t> g_read{0};          // readings handed in
constinit std::atomic<std::int64_t> g_read_ticks{0};
constinit std::array<std::atomic<std::uint32_t>, kWhys> g_not{};  // when one was due and not made, by why
constinit std::atomic<std::uint64_t> g_format{0};        // the picture's, its state and its size, for the first line
constinit std::atomic<std::uint64_t> g_size{0};

// The presenting thread's alone.
constinit UINT64 g_fence_last = 0;
constinit std::int64_t g_last_read = 0;
constinit bool g_due = false;      // points wait in g_next
constinit bool g_moving = false;
constinit float g_went = 0;
constinit DepthPoints g_next;
constinit std::int64_t g_camera_at = 0;
constinit grace::draw::Vec3 g_camera_was{};
constinit grace::draw::Vec3 g_forward_was{};
constinit float g_person_x = 0;
constinit float g_person_y = 0;

// GraceUI's own thread's alone.
struct Count {
  std::uint32_t yes = 0;
  std::uint32_t no = 0;
};
struct Tally {
  std::uint32_t all = 0;
  std::uint32_t unknown = 0;  // too little known to say
  Count still;
  Count moving;
  Count fast;        // of the person's points alone, as the camera turns fast
  float fastest = 0;
  float near_least = 0;  // of those that fit
  float near_most = 0;
  float off_worst = 0;
};
constinit bool g_wanted = false;
constinit bool g_over = false;    // told to its end: until the switch goes off and on again
constinit bool g_broken = false;  // for the session
constinit std::uint64_t g_since = 0;
constinit std::uint64_t g_line_at = 0;
constinit int g_told = 0;
constinit int g_others = 0;
constinit int g_unfit = 0;        // in a row
constinit bool g_first = true;
constinit Tally g_now{};          // since the last line
constinit Tally g_all{};
constinit DepthFit g_last_unfit{};
constinit bool g_any_unfit = false;
constinit std::array<char, 2048> g_text{};
constinit std::array<char, 1024> g_words{};

template <class T>
void release(T*& object) noexcept {
  if (object != nullptr) {
    object->Release();
    object = nullptr;
  }
}

void say(const char* text) noexcept { hooks_depth::say("the depth test", text); }

// Between two lines; in a test build, GRACEUI_TEST_DEPTH_MS.
std::uint64_t line_ms() noexcept {
#if defined(GRACEUI_TEST_EXPORTS)
  static const unsigned long every = [] {
    wchar_t text[16] = {};
    const DWORD length = GetEnvironmentVariableW(L"GRACEUI_TEST_DEPTH_MS", text, 16);
    const unsigned long ms = length > 0 && length < 16 ? std::wcstoul(text, nullptr, 10) : 0;
    return ms >= 200 && ms <= 600'000 ? ms : 0;
  }();
  if (every != 0) {
    return every;
  }
#endif
  return kLineMs;
}

// ---- The objects.

bool compile(const char* entry, const char* target, ID3DBlob** out) noexcept {
  ID3DBlob* errors = nullptr;
  const HRESULT result =
      D3DCompile(kHlsl, sizeof kHlsl - 1, nullptr, nullptr, nullptr, entry, target, 0, 0, out, &errors);
  release(errors);
  return SUCCEEDED(result) && *out != nullptr;
}

bool make_root(Gpu& gpu) noexcept {
  using Serialize = HRESULT(WINAPI*)(const D3D12_ROOT_SIGNATURE_DESC*, D3D_ROOT_SIGNATURE_VERSION, ID3DBlob**,
                                     ID3DBlob**);
  const HMODULE d3d12 = GetModuleHandleW(L"d3d12.dll");  // the game's: loaded, never loaded by GraceUI (D170)
  const FARPROC found = d3d12 != nullptr ? GetProcAddress(d3d12, "D3D12SerializeRootSignature") : nullptr;
  if (found == nullptr) {
    return false;
  }
  Serialize serialize = nullptr;
  std::memcpy(&serialize, &found, sizeof serialize);  // SAFETY: the function's address, as its own type
  // By places in the heap, as all of GraceUI's: a root descriptor is a set too many for Wine's Direct3D 12 on Vulkan.
  D3D12_DESCRIPTOR_RANGE ranges[2]{};
  ranges[0].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;  // t0: the picture
  ranges[0].NumDescriptors = 1;
  ranges[1].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_CBV;  // b0: the points
  ranges[1].NumDescriptors = 1;
  D3D12_ROOT_PARAMETER parameters[2]{};
  for (int i = 0; i < 2; ++i) {
    parameters[i].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    parameters[i].DescriptorTable.NumDescriptorRanges = 1;
    parameters[i].DescriptorTable.pDescriptorRanges = &ranges[i];
    parameters[i].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
  }
  D3D12_ROOT_SIGNATURE_DESC desc{};
  desc.NumParameters = 2;
  desc.pParameters = parameters;
  desc.Flags = D3D12_ROOT_SIGNATURE_FLAG_DENY_HULL_SHADER_ROOT_ACCESS |
               D3D12_ROOT_SIGNATURE_FLAG_DENY_DOMAIN_SHADER_ROOT_ACCESS |
               D3D12_ROOT_SIGNATURE_FLAG_DENY_GEOMETRY_SHADER_ROOT_ACCESS;
  ID3DBlob* blob = nullptr;
  ID3DBlob* errors = nullptr;
  const HRESULT serialized = serialize(&desc, D3D_ROOT_SIGNATURE_VERSION_1, &blob, &errors);
  release(errors);
  const bool made = SUCCEEDED(serialized) && blob != nullptr &&
                    SUCCEEDED(gpu.device->CreateRootSignature(0, blob->GetBufferPointer(), blob->GetBufferSize(),
                                                              IID_PPV_ARGS(&gpu.root)));
  release(blob);
  return made;
}

bool make_pso(Gpu& gpu) noexcept {
  ID3DBlob* vs = nullptr;
  ID3DBlob* ps = nullptr;
  bool made = compile("vs_main", "vs_5_0", &vs) && compile("ps_main", "ps_5_0", &ps);
  if (made) {
    D3D12_GRAPHICS_PIPELINE_STATE_DESC desc{};
    desc.pRootSignature = gpu.root;
    desc.VS = {vs->GetBufferPointer(), vs->GetBufferSize()};
    desc.PS = {ps->GetBufferPointer(), ps->GetBufferSize()};
    desc.BlendState.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
    desc.SampleMask = UINT_MAX;
    desc.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
    desc.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
    desc.RasterizerState.DepthClipEnable = TRUE;
    desc.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    desc.NumRenderTargets = 1;
    desc.RTVFormats[0] = DXGI_FORMAT_R32_FLOAT;
    desc.SampleDesc.Count = 1;
    made = SUCCEEDED(gpu.device->CreateGraphicsPipelineState(&desc, IID_PPV_ARGS(&gpu.pso)));
  }
  release(vs);
  release(ps);
  return made;
}

bool make_buffer(Gpu& gpu, D3D12_HEAP_TYPE type, UINT64 bytes, D3D12_RESOURCE_STATES state, ID3D12Resource** out,
                 void** mapped) noexcept {
  D3D12_HEAP_PROPERTIES heap{};
  heap.Type = type;
  D3D12_RESOURCE_DESC desc{};
  desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
  desc.Width = bytes;
  desc.Height = 1;
  desc.DepthOrArraySize = 1;
  desc.MipLevels = 1;
  desc.SampleDesc.Count = 1;
  desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
  const D3D12_RANGE none{0, 0};
  return SUCCEEDED(gpu.device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc, state, nullptr,
                                                       IID_PPV_ARGS(out))) &&
         SUCCEEDED((*out)->Map(0, type == D3D12_HEAP_TYPE_UPLOAD ? &none : nullptr, mapped));
}

bool make_slots(Gpu& gpu) noexcept {
  ID3D12Device* const device = gpu.device;
  D3D12_DESCRIPTOR_HEAP_DESC targets{};
  targets.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
  targets.NumDescriptors = kSlots;
  D3D12_DESCRIPTOR_HEAP_DESC views{};
  views.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
  views.NumDescriptors = kSlots * 2;
  views.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
  void* points = nullptr;
  void* read = nullptr;
  if (FAILED(device->CreateDescriptorHeap(&targets, IID_PPV_ARGS(&gpu.target_heap))) ||
      FAILED(device->CreateDescriptorHeap(&views, IID_PPV_ARGS(&gpu.heap))) ||
      FAILED(device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&gpu.fence))) ||
      !make_buffer(gpu, D3D12_HEAP_TYPE_UPLOAD, kPointBytes * kSlots, D3D12_RESOURCE_STATE_GENERIC_READ, &gpu.upload,
                   &points) ||
      !make_buffer(gpu, D3D12_HEAP_TYPE_READBACK, kReadBytes * kSlots, D3D12_RESOURCE_STATE_COPY_DEST, &gpu.readback,
                   &read)) {
    return false;
  }
  D3D12_HEAP_PROPERTIES heap{};
  heap.Type = D3D12_HEAP_TYPE_DEFAULT;
  D3D12_RESOURCE_DESC desc{};
  desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
  desc.Width = kDepthPoints;
  desc.Height = 1;
  desc.DepthOrArraySize = 1;
  desc.MipLevels = 1;
  desc.Format = DXGI_FORMAT_R32_FLOAT;
  desc.SampleDesc.Count = 1;
  desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
  const UINT target_step = device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
  const UINT view_step = device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
  const D3D12_CPU_DESCRIPTOR_HANDLE first_target = gpu.target_heap->GetCPUDescriptorHandleForHeapStart();
  const D3D12_CPU_DESCRIPTOR_HANDLE first_cpu = gpu.heap->GetCPUDescriptorHandleForHeapStart();
  const D3D12_GPU_DESCRIPTOR_HANDLE first_gpu = gpu.heap->GetGPUDescriptorHandleForHeapStart();
  for (UINT i = 0; i < kSlots; ++i) {
    Slot& slot = gpu.slots[i];
    if (FAILED(device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc, D3D12_RESOURCE_STATE_COPY_SOURCE,
                                               nullptr, IID_PPV_ARGS(&slot.target))) ||
        FAILED(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&slot.allocator))) ||
        FAILED(device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, slot.allocator, gpu.pso,
                                         IID_PPV_ARGS(&slot.list))) ||
        FAILED(slot.list->Close())) {
      return false;
    }
    slot.target_view.ptr = first_target.ptr + SIZE_T{i} * target_step;
    device->CreateRenderTargetView(slot.target, nullptr, slot.target_view);
    slot.picture_cpu.ptr = first_cpu.ptr + SIZE_T{i} * 2 * view_step;
    slot.picture_gpu.ptr = first_gpu.ptr + UINT64{i} * 2 * view_step;
    slot.points_gpu.ptr = slot.picture_gpu.ptr + view_step;
    D3D12_CONSTANT_BUFFER_VIEW_DESC view{};
    view.BufferLocation = gpu.upload->GetGPUVirtualAddress() + kPointBytes * i;
    view.SizeInBytes = static_cast<UINT>(kPointBytes);
    D3D12_CPU_DESCRIPTOR_HANDLE points_cpu = slot.picture_cpu;
    points_cpu.ptr += view_step;
    device->CreateConstantBufferView(&view, points_cpu);
    // SAFETY: the two buffers' own mapped places, a part of each for each slot.
    slot.points = static_cast<float*>(points) + kDepthPoints * 4 * i;
    slot.read = static_cast<const float*>(read) + kDepthPoints * i;
  }
  return true;
}

void let_go(Gpu& gpu) noexcept {
  for (Slot& slot : gpu.slots) {
    release(slot.list);
    release(slot.allocator);
    release(slot.target);
  }
  release(gpu.fence);
  release(gpu.readback);
  release(gpu.upload);
  release(gpu.heap);
  release(gpu.target_heap);
  release(gpu.pso);
  release(gpu.root);
  release(gpu.device);
}

// On `device`, whose reference becomes the objects'. False: nothing is left of them.
bool make(ID3D12Device* device) noexcept {
  Gpu* const gpu = new (std::nothrow) Gpu;
  if (gpu == nullptr) {
    device->Release();
    return false;
  }
  gpu->device = device;
  if (make_root(*gpu) && make_pso(*gpu) && make_slots(*gpu)) {
    g_gpu.store(gpu, std::memory_order_release);
    return true;
  }
  let_go(*gpu);
  delete gpu;
  return false;
}

// ---- The presenting thread.

// A picture let go waits until the GPU has done what was asked of it. There is room for one: false, and nothing is let go.
bool retire() noexcept {
  if (g_old.load(std::memory_order_acquire) != nullptr) {
    return false;
  }
  if (ID3D12Resource* const old = hooks_depth::let_go()) {
    g_old_fence.store(g_fence_last, std::memory_order_relaxed);
    g_old.store(old, std::memory_order_release);
    hooks::wake();
  }
  return true;
}

D3D12_RESOURCE_BARRIER change(ID3D12Resource* resource, UINT part, D3D12_RESOURCE_STATES before,
                              D3D12_RESOURCE_STATES after) noexcept {
  D3D12_RESOURCE_BARRIER barrier{};
  barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
  barrier.Transition.pResource = resource;
  barrier.Transition.Subresource = part;
  barrier.Transition.StateBefore = before;
  barrier.Transition.StateAfter = after;
  return barrier;
}

// The one list: the picture from the state the frame left it in to being read by a shader, a row of numbers drawn by it,
// and the picture back; then the row to a buffer this process can read. False at the first refusal.
bool hand_in(Gpu& gpu, Slot& slot, ID3D12CommandQueue* queue, const hooks_depth::Own& own) noexcept {
  const auto state = static_cast<D3D12_RESOURCE_STATES>(own.is.state);
  constexpr D3D12_RESOURCE_STATES kRead = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
  D3D12_SHADER_RESOURCE_VIEW_DESC view{};
  view.Format = static_cast<DXGI_FORMAT>(grace::draw::depth_read_as(own.is.like.format));
  view.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
  view.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
  view.Texture2D.MipLevels = 1;
  gpu.device->CreateShaderResourceView(own.picture, &view, slot.picture_cpu);
  for (std::uint32_t i = 0; i < kDepthPoints; ++i) {  // past the last one the picture's corner: read, and never looked at
    const grace::draw::DepthPoint& point = slot.at.at[i];
    const float four[4] = {point.x * own.is.wide, point.y * own.is.high, 0, 0};
    std::memcpy(slot.points + std::size_t{i} * 4, four, sizeof four);
  }
  ID3D12GraphicsCommandList* const list = slot.list;
  if (const HRESULT result = slot.allocator->Reset(); FAILED(result)) {
    g_refused.store(result, std::memory_order_release);
    return false;
  }
  if (const HRESULT result = list->Reset(slot.allocator, gpu.pso); FAILED(result)) {
    g_refused.store(result, std::memory_order_release);
    return false;
  }
  // The depth alone, never its stencil, whose state is another's word. Past the detour, which would take these for the
  // game's own.
  D3D12_RESOURCE_BARRIER barriers[2] = {
      change(slot.target, 0, D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_RENDER_TARGET),
      change(own.picture, 0, state, kRead)};
  const UINT count = (state & kRead) != 0 ? 1 : 2;  // a shader may read it as it is
  hooks_depth::resource_barrier(list, count, barriers);
  list->SetGraphicsRootSignature(gpu.root);
  list->SetDescriptorHeaps(1, &gpu.heap);
  list->SetGraphicsRootDescriptorTable(0, slot.picture_gpu);
  list->SetGraphicsRootDescriptorTable(1, slot.points_gpu);
  list->OMSetRenderTargets(1, &slot.target_view, FALSE, nullptr);
  const D3D12_VIEWPORT viewport{0, 0, static_cast<float>(kDepthPoints), 1, 0, 1};
  const D3D12_RECT all{0, 0, static_cast<LONG>(kDepthPoints), 1};
  list->RSSetViewports(1, &viewport);
  list->RSSetScissorRects(1, &all);
  list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
  list->DrawInstanced(3, 1, 0, 0);
  for (D3D12_RESOURCE_BARRIER& barrier : barriers) {
    std::swap(barrier.Transition.StateBefore, barrier.Transition.StateAfter);
  }
  hooks_depth::resource_barrier(list, count, barriers);
  D3D12_TEXTURE_COPY_LOCATION to{};
  to.pResource = gpu.readback;
  to.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
  to.PlacedFootprint.Offset = kReadBytes * static_cast<UINT64>(&slot - gpu.slots.data());
  to.PlacedFootprint.Footprint = {DXGI_FORMAT_R32_FLOAT, static_cast<UINT>(kDepthPoints), 1, 1,
                                  static_cast<UINT>(kReadBytes)};
  D3D12_TEXTURE_COPY_LOCATION from{};
  from.pResource = slot.target;
  from.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
  list->CopyTextureRegion(&to, 0, 0, 0, &from, nullptr);
  if (const HRESULT result = list->Close(); FAILED(result)) {
    g_refused.store(result, std::memory_order_release);
    return false;
  }
  ID3D12CommandList* const lists[1] = {list};
  queue->ExecuteCommandLists(1, lists);
  slot.fence = ++g_fence_last;
  g_handed.store(slot.fence, std::memory_order_release);
  if (const HRESULT result = queue->Signal(gpu.fence, slot.fence); FAILED(result)) {
    g_refused.store(result, std::memory_order_release);
    return false;
  }
  return true;
}

// ---- GraceUI's own thread: what was read.

const char* words_of(Why why) noexcept {
  switch (why) {
    case Why::sure: return "every slot was still with the GPU";  // noted so where a reading was due and none was free
    case Why::not_listening: return "GraceUI wasn't listening to the depth pictures";
    case Why::in_use: return "another thread had the book";
    case Why::none_like_it: return "no depth picture was like the game's own";
    case Why::not_in_frame: return "the frame didn't change the picture";
    case Why::not_ours: return "the picture's changes came by another thread or another queue, or the next frame's had begun";
    case Why::not_alike: return "its last frames didn't all leave it alike";
    case Why::other_use: return "the frame left it in a use the test doesn't touch";
    case Why::not_held: return "the game hadn't named it since it was chosen";
  }
  return "";
}

void count(Tally& tally, const DepthFit& fit, const Slot& slot) noexcept {
  ++tally.all;
  const auto into = [](Count& one, DepthVerdict verdict) {
    one.yes += verdict == DepthVerdict::yes ? 1 : 0;
    one.no += verdict == DepthVerdict::no ? 1 : 0;
  };
  const DepthVerdict verdict = grace::draw::depth_verdict(fit);
  into(slot.moving ? tally.moving : tally.still, verdict);
  tally.unknown += verdict == DepthVerdict::unknown ? 1 : 0;
  if (slot.went >= kFast) {
    into(tally.fast, grace::draw::depth_person_found(fit));
    tally.fastest = std::max(tally.fastest, slot.went);
  }
  if (verdict == DepthVerdict::yes) {
    const bool first = tally.still.yes + tally.moving.yes == 1;
    tally.near_least = first ? fit.near_m : std::min(tally.near_least, fit.near_m);
    tally.near_most = first ? fit.near_m : std::max(tally.near_most, fit.near_m);
    tally.off_worst = std::max(tally.off_worst, fit.off_m);
  }
}

std::size_t add(std::size_t at, int written) noexcept {
  return std::min(at + static_cast<std::size_t>(std::max(written, 0)), g_text.size() - 1);
}

// What a tally says, into g_text from `at`.
std::size_t tally_words(const Tally& tally, std::size_t at) noexcept {
  const auto more = [&at](const char* format, auto... with) {
    at = add(at, std::snprintf(g_text.data() + at, g_text.size() - at, format, with...));
  };
  more("%u readings, %u fit the distances GraceUI knows and %u don't, %u can't tell; with the camera still %u of %u fit, as "
       "it moved %u of %u", tally.all, tally.still.yes + tally.moving.yes, tally.still.no + tally.moving.no, tally.unknown,
       tally.still.yes, tally.still.yes + tally.still.no, tally.moving.yes, tally.moving.yes + tally.moving.no);
  if (tally.fast.yes + tally.fast.no != 0) {
    more("; as it turned fast, the person going up to %.1f %% of the display's height in a frame, they were found where the "
         "screen has them in %u of %u", static_cast<double>(tally.fastest * 100), tally.fast.yes,
         tally.fast.yes + tally.fast.no);
  }
  if (tally.still.yes + tally.moving.yes != 0) {
    more("; the camera's near distance %.4f to %.4f m%s, and the known points %.0f cm off at the worst",
         static_cast<double>(tally.near_least), static_cast<double>(tally.near_most),
         tally.near_most > tally.near_least * kWanders ? ", which wanders as no camera's does" : "",
         static_cast<double>(tally.off_worst * 100));
  }
  return at;
}

std::size_t not_words(std::size_t at) noexcept {
  for (std::size_t i = 0; i < kWhys; ++i) {
    if (const std::uint32_t times = g_not[i].exchange(0, std::memory_order_relaxed); times != 0) {
      at = add(at, std::snprintf(g_text.data() + at, g_text.size() - at, "; %u times not read: %s", times,
                                 words_of(static_cast<Why>(i))));
    }
  }
  return at;
}

void line() noexcept {
  const std::uint32_t seen = g_seen.exchange(0, std::memory_order_relaxed);
  if (seen == 0 && g_now.all == 0) {
    return;  // no floating menu in sight: nothing to say
  }
  not_words(tally_words(g_now, 0));
  say(g_text.data());
  if (g_any_unfit) {
    grace::draw::depth_fit_words(g_last_unfit, g_words.data(), g_words.size());
    std::snprintf(g_text.data(), g_text.size(), "the last that doesn't fit: %s", g_words.data());
    say(g_text.data());
  }
  log_drain();
  g_now = {};
  g_any_unfit = false;
  ++g_told;
}

void end(const char* why) noexcept {
  g_on.store(false, std::memory_order_release);
  g_wants_device.store(false, std::memory_order_release);
  line();
  const std::uint32_t read = std::max(g_read.load(std::memory_order_relaxed), 1u);
  const double each_us =
      static_cast<double>(frame_times::ns_of(g_read_ticks.load(std::memory_order_relaxed))) / read / 1e3;
  std::size_t at = add(0, std::snprintf(g_text.data(), g_text.size(), "over: %s. In all ", why));
  at = tally_words(g_all, at);
  add(at, std::snprintf(g_text.data() + at, g_text.size() - at, "; %.0f microseconds of the frame for each", each_us));
  say(g_text.data());
  g_over = true;
  hooks_depth::for_reading(false);
}

void take(const Slot& slot) noexcept {
  const DepthFit fit = grace::draw::depth_fit(slot.at, std::span<const float>(slot.read, kDepthPoints));
  const DepthVerdict verdict = grace::draw::depth_verdict(fit);
  count(g_now, fit, slot);
  count(g_all, fit, slot);
  if (verdict == DepthVerdict::no) {
    g_last_unfit = fit;
    g_any_unfit = true;
  }
  if (g_first) {
    g_first = false;
    const std::uint64_t format = g_format.load(std::memory_order_relaxed);
    const std::uint64_t size = g_size.load(std::memory_order_relaxed);
    std::array<char, 96> state{};
    grace::draw::depth_state_words(static_cast<std::uint32_t>(format), state.data(), state.size());
    grace::draw::depth_fit_words(fit, g_words.data(), g_words.size());
    std::snprintf(g_text.data(), g_text.size(),
                  "the first reading, of a picture of %u x %u, format %u, that the frame leaves in %s: %s",
                  static_cast<unsigned>(size >> 32), static_cast<unsigned>(size & 0xFFFFFFFFu),
                  static_cast<unsigned>(format >> 32), state.data(), g_words.data());
    say(g_text.data());
  }
  if (slot.after != g_after.load(std::memory_order_relaxed)) {
    return;  // of the picture before
  }
  // One that can't tell is no word against the picture; nor is one that doesn't fit as the camera moves, since the screen's
  // own camera glides a little behind the game's.
  if (verdict == DepthVerdict::yes) {
    g_unfit = 0;
  } else if (verdict == DepthVerdict::no && !slot.moving) {
    ++g_unfit;
  }
  if (g_unfit >= kDoubt) {  // the next one is tried, and after the last the first again (frame())
    g_unfit = 0;
    g_after.fetch_add(1, std::memory_order_relaxed);
    if (++g_others <= kOthers) {
      g_first = true;
      log_line("the depth test: that picture doesn't fit; the next one like the game's own is tried");
    }
  }
}

}  // namespace

void seen(const grace::draw::WorldScreen& screen, float display_width, float display_height) noexcept {
  if (!g_on.load(std::memory_order_acquire) || !screen.visible) {
    return;
  }
  const std::int64_t now = input::now_ms();
  const grace::draw::WorldPlace& place = screen.seen;
  const auto apart = [](const grace::draw::Vec3& a, const grace::draw::Vec3& b) {
    return std::hypot(a.x - b.x, a.y - b.y, a.z - b.z);
  };
  // Of two frames that follow each other; after a pause it counts as moving, since nobody knows.
  const bool follows = now - g_camera_at <= 100;
  const bool moving = !follows || apart(place.forward, g_forward_was) > kTurned || apart(place.camera, g_camera_was) > kMoved;
  float x = 0;
  float y = 0;
  const bool person = grace::draw::depth_person(screen, display_height, x, y);
  const float went = follows && person ? std::hypot(x - g_person_x, y - g_person_y) : 0.0f;
  g_person_x = x;
  g_person_y = y;
  g_camera_at = now;
  g_camera_was = place.camera;
  g_forward_was = place.forward;
  g_seen.fetch_add(1, std::memory_order_relaxed);
  if (!g_due && now - g_last_read >= kEveryMs && g_gpu.load(std::memory_order_acquire) != nullptr) {
    g_next = grace::draw::depth_points(screen, display_width, display_height);
    g_moving = moving;
    g_went = went;
    g_due = true;
  }
}

void frame(ID3D12Device* device, ID3D12CommandQueue* queue, std::uint32_t width, std::uint32_t height) noexcept {
  if (device != nullptr && g_wants_device.load(std::memory_order_relaxed) &&
      g_wants_device.exchange(false, std::memory_order_acq_rel)) {
    device->AddRef();
    if (ID3D12Device* const older = g_device.exchange(device, std::memory_order_acq_rel)) {
      older->Release();
    }
    hooks::wake();
  }
  const bool due = g_due;
  g_due = false;
  Gpu* const gpu = g_gpu.load(std::memory_order_acquire);
  if (gpu != nullptr && gpu->device != device) {
    // The device is gone or another, or GraceUI draws no more: everything made on it goes too, on GraceUI's own thread, for
    // while it lives the game would be handed the old one again (L3).
    g_gpu.store(nullptr, std::memory_order_release);
    g_gone.store(gpu, std::memory_order_release);
    g_on.store(false, std::memory_order_release);
    hooks::wake();
  }
  if (!g_on.load(std::memory_order_acquire)) {
    retire();  // nothing of the game's is kept once the test is over
    return;
  }
  if (!due || gpu == nullptr || queue == nullptr) {
    return;
  }
  const int after = g_after.load(std::memory_order_relaxed);
  const hooks_depth::Own own = hooks_depth::own(queue, width, height, after);
  const auto slot = std::find_if(gpu->slots.begin(), gpu->slots.end(),
                                 [](const Slot& one) { return !one.full.load(std::memory_order_acquire); });
  if (own.stale) {
    retire();  // the one kept is another, or the game no longer uses it
  }
  if (own.why != Why::sure || slot == gpu->slots.end()) {
    g_not[static_cast<std::size_t>(own.why)].fetch_add(1, std::memory_order_relaxed);
    if (own.why == Why::none_like_it && after != 0) {
      g_after.store(0, std::memory_order_relaxed);  // those further on have been tried
    }
    return;
  }
  const std::int64_t start = frame_times::ticks();
  slot->at = g_next;
  slot->moving = g_moving;
  slot->went = g_went;
  slot->after = after;
  g_format.store(std::uint64_t{own.is.like.format} << 32 | own.is.state, std::memory_order_relaxed);
  g_size.store(own.is.like.width << 32 | own.is.like.height, std::memory_order_relaxed);
  g_last_read = input::now_ms();
  if (!hand_in(*gpu, *slot, queue, own)) {
    g_on.store(false, std::memory_order_release);
    hooks::wake();
    return;
  }
  slot->full.store(true, std::memory_order_release);
  g_read.fetch_add(1, std::memory_order_relaxed);
  g_read_ticks.fetch_add(frame_times::ticks() - start, std::memory_order_relaxed);
  hooks::wake();
}

// ---- GraceUI's own thread.

void want(bool on) noexcept {
  if (on == g_wanted) {
    return;
  }
  g_wanted = on;
  if (!on) {
    if (g_on.load(std::memory_order_relaxed)) {
      end("it was switched off");
    }
    g_wants_device.store(false, std::memory_order_release);
    g_over = false;
    return;
  }
  if (g_broken) {
    log_line("the depth test does not run again in this session: Direct3D refused it");
    return;
  }
  g_since = GetTickCount64();
  g_line_at = g_since + line_ms();
  g_told = 0;
  g_others = 0;
  g_unfit = 0;
  g_first = true;
  g_now = {};
  g_all = {};
  g_any_unfit = false;
  g_after.store(0, std::memory_order_relaxed);
  g_seen.store(0, std::memory_order_relaxed);
  g_read.store(0, std::memory_order_relaxed);
  g_read_ticks.store(0, std::memory_order_relaxed);
  for (std::atomic<std::uint32_t>& times : g_not) {
    times.store(0, std::memory_order_relaxed);
  }
  if (g_gpu.load(std::memory_order_relaxed) == nullptr) {
    g_wants_device.store(true, std::memory_order_release);
  }
  hooks_depth::for_reading(true);
  g_on.store(true, std::memory_order_release);
  log_line("the depth test: while a floating menu is in sight, a few points of the game's depth picture are read at the "
           "end of a frame; nothing is drawn by it");
}

DWORD wait_ms() noexcept {
  if (g_gone.load(std::memory_order_relaxed) != nullptr || g_old.load(std::memory_order_relaxed) != nullptr) {
    return 16;
  }
  const Gpu* const gpu = g_gpu.load(std::memory_order_relaxed);
  if (gpu != nullptr &&
      (std::any_of(gpu->slots.begin(), gpu->slots.end(),
                   [](const Slot& slot) { return slot.full.load(std::memory_order_relaxed); }))) {
    return 16;
  }
  if (!g_wanted || g_over || !g_on.load(std::memory_order_relaxed)) {
    return INFINITE;
  }
  const std::uint64_t now = GetTickCount64();
  const std::uint64_t due = std::min(g_line_at, g_since + kEndsMs);
  return static_cast<DWORD>(due > now ? due - now : 0);
}

// What the presenting thread took away, once no list of GraceUI's can still be on the GPU: at once for a removed device.
void serve_gone() noexcept {
  Gpu* const gone = g_gone.load(std::memory_order_acquire);
  if (gone == nullptr ||
      (gone->device->GetDeviceRemovedReason() == S_OK &&
       gone->fence->GetCompletedValue() < g_handed.load(std::memory_order_acquire))) {
    return;
  }
  for (ID3D12Resource* old : {hooks_depth::let_go(), g_old.exchange(nullptr, std::memory_order_acq_rel)}) {
    release(old);
  }
  let_go(*gone);
  delete gone;
  g_gone.store(nullptr, std::memory_order_release);
  g_broken = true;
  log_line("the depth test let go of the game's Direct3D 12 device; it does not run again in this session");
  if (!g_over && g_wanted) {
    end("GraceUI draws no more on the game's device");
  }
}

void serve() noexcept {
  serve_gone();
  if (ID3D12Device* const device = g_device.exchange(nullptr, std::memory_order_acq_rel)) {
    if (g_gpu.load(std::memory_order_relaxed) != nullptr) {
      device->Release();
    } else if (!make(device)) {
      g_broken = true;
      if (g_on.load(std::memory_order_relaxed)) {
        end("its objects could not be made");
      }
    }
  }
  if (Gpu* const gpu = g_gpu.load(std::memory_order_relaxed)) {
    const UINT64 done = gpu->fence->GetCompletedValue();
    if (done == UINT64_MAX) {
      for (Slot& slot : gpu->slots) {
        slot.full.store(false, std::memory_order_release);  // nothing of it will come
      }
      g_refused.store(DXGI_ERROR_DEVICE_REMOVED, std::memory_order_release);
    } else {
      // In the order they were handed in.
      for (;;) {
        Slot* next = nullptr;
        for (Slot& slot : gpu->slots) {
          if (slot.full.load(std::memory_order_acquire) && slot.fence <= done &&
              (next == nullptr || slot.fence < next->fence)) {
            next = &slot;
          }
        }
        if (next == nullptr) {
          break;
        }
        take(*next);
        next->full.store(false, std::memory_order_release);
      }
      if (ID3D12Resource* const old = g_old.load(std::memory_order_acquire);
          old != nullptr && g_old_fence.load(std::memory_order_relaxed) <= done) {
        old->Release();
        g_old.store(nullptr, std::memory_order_release);
      }
    }
  } else if (g_gone.load(std::memory_order_relaxed) == nullptr) {
    ID3D12Resource* old = g_old.exchange(nullptr, std::memory_order_acq_rel);  // no list of GraceUI's ever had it
    release(old);
  }
  if (const HRESULT refused = g_refused.exchange(S_OK, std::memory_order_acq_rel); FAILED(refused) && !g_broken) {
    g_broken = true;
    log_line("the depth test: Direct3D answered 0x%08lX; it does not run again in this session",
             static_cast<unsigned long>(refused));
    if (!g_over && g_wanted) {
      end("Direct3D refused it");
    }
  }
  if (!g_wanted || g_over || !g_on.load(std::memory_order_relaxed)) {
    return;
  }
  const std::uint64_t now = GetTickCount64();
  if (now - g_since >= kEndsMs) {
    end("its time is up; turn it off and on again for another");
  } else if (now >= g_line_at) {
    g_line_at = now + line_ms();
    if (g_told < kLines) {
      line();
    }
  }
}

}  // namespace grace::host::depth_read
