// Mods that stand between the game and what is shown (D459, D460; the owner's runs beside ERSS, 2026-12-24 and 25): an
// upscaler with a frame generator, and the overlay of a game shop. What they do here is what the owner's logs showed:
//   - the game's queue and swap chain are stand-ins; the swap chain shown is DXGI's own, made below them with a queue of
//     the generator's, with more buffers, and filled by the generator: what is drawn on the stand-in's buffers is
//     never seen;
//   - inside the game's one call a swap chain is made and let go at once, before the one that stays;
//   - while it generates, several frames are shown for each of the game's, from a thread that is not the game's;
//   - a buffer's GetDevice answers another mod's device, whose objects the queue shown does not know; anything made with
//     it is counted, for the real one crashed on it;
//   - the factory's functions are the mod's: written over DXGI's in its own table, or in a factory of the mod's.
// A stand-in is an object whose table's entries pass each call on to the object it stands before, but for the few that
// this file answers itself.
#pragma once

#include <windows.h>

#include <d3d12.h>
#include <dxgi1_4.h>

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <thread>
#include <utility>

#include "vtable_places.h"

namespace layers {

// ---- What a scenario chooses, before the game's device is made.
inline bool on = false;
inline bool own_factory = false;  // the mod's factory is an object of its own; else it writes over DXGI's table
inline bool tells = false;        // its queue and swap chain say what they stand before, by the id NVIDIA publishes
inline bool factory_tells = false;     // and so does its factory
inline bool factory_adapters = true;   // its factory hands out DXGI's adapters, which name DXGI's own factory
inline bool overlay = false;      // an overlay executes on the queue shown inside each Present
inline std::atomic<bool> generating{false};

// ---- What it saw.
inline std::atomic<int> made_by_other{0};  // objects made by the device a buffer names
inline std::atomic<int> let_go{0};         // swap chains made and let go inside the game's calls
inline std::atomic<int> shown_frames{0};
inline float scene[4] = {};  // the game's last frame, one colour: what the generator shows
constexpr UINT kBurst = 3;   // frames shown for each of the game's while it generates
constexpr UINT kShown = 6;   // the swap chain shown has as many buffers

inline constexpr GUID kStandsBefore = {
    0xADEC44E2, 0x61F0, 0x45C3, {0xAD, 0x9F, 0x1B, 0x37, 0x37, 0x92, 0x84, 0xFF}};

inline void must(HRESULT result, const char* what) {
  if (FAILED(result)) {
    std::printf("layers.h: %s failed (0x%08lx)\n", what, static_cast<unsigned long>(result));
    std::fflush(stdout);
    TerminateProcess(GetCurrentProcess(), 3);
  }
}

// ---- Stand-ins.

struct StandIn {
  const void* const* table;  // where a COM object's vtable's address stands
  IUnknown* base;            // where the passing entries look for it
  std::atomic<ULONG> references{1};
  const GUID* faces[6] = {};  // the interfaces it answers for itself, beside IUnknown
  void (*ended)(StandIn*) = nullptr;
  const bool* tells = &layers::tells;
};

constexpr unsigned kEntries = 160;

// Entry `place` of a passing table: the call goes on to the same entry of the object it stands before.
//   mov rcx, [rcx+8]; mov rax, [rcx]; jmp [rax + place*8]
inline const void* passing(unsigned place) {
  static std::uint8_t* const code = [] {
    auto* const page = static_cast<std::uint8_t*>(
        VirtualAlloc(nullptr, kEntries * 16, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
    for (unsigned i = 0; page != nullptr && i < kEntries; ++i) {
      const std::uint32_t at = i * 8;
      const std::uint8_t bytes[9] = {0x48, 0x8B, 0x49, 0x08, 0x48, 0x8B, 0x01, 0xFF, 0xA0};
      std::memcpy(page + i * 16, bytes, sizeof bytes);
      std::memcpy(page + i * 16 + 9, &at, sizeof at);
    }
    return page;
  }();
  return code + place * 16;
}

inline HRESULT STDMETHODCALLTYPE query(StandIn* self, REFIID id, void** out) {
  bool mine = id == __uuidof(IUnknown);
  for (const GUID* face : self->faces) {
    mine = mine || (face != nullptr && id == *face);
  }
  if (mine) {
    ++self->references;
    *out = self;
    return S_OK;
  }
  if (id == kStandsBefore && *self->tells) {
    self->base->AddRef();
    *out = self->base;
    return S_OK;
  }
  return id == kStandsBefore ? E_NOINTERFACE : self->base->QueryInterface(id, out);
}
inline ULONG STDMETHODCALLTYPE add_ref(StandIn* self) { return ++self->references; }
inline ULONG STDMETHODCALLTYPE let_be(StandIn* self) {
  const ULONG left = --self->references;
  if (left == 0) {
    if (self->ended != nullptr) {
      self->ended(self);
    }
    self->base->Release();  // the stand-in itself is never freed: no later one takes its address
  }
  return left;
}

struct Table {
  const void* entries[kEntries];
  Table() {
    for (unsigned i = 0; i < kEntries; ++i) {
      entries[i] = passing(i);
    }
    set(0, &query);
    set(1, &add_ref);
    set(2, &let_be);
  }
  template <typename F>
  void set(unsigned place, F* function) {
    entries[place] = reinterpret_cast<const void*>(function);
  }
};

template <typename T>
T* as(StandIn* stand_in) {
  return reinterpret_cast<T*>(stand_in);
}

// ---- Two devices: the one the game's queue names, and the one every buffer names.

using CreateFn = HRESULT(STDMETHODCALLTYPE*)(void*, void*, void*, void*, void*, void*, void*, void*);

template <unsigned VtablePlaces::*Place>
HRESULT STDMETHODCALLTYPE counted(StandIn* self, void* a, void* b, void* c, void* d, void* e, void* f, void* g) {
  ++made_by_other;
  const auto* const table = *reinterpret_cast<const void* const* const*>(self->base);
  return reinterpret_cast<CreateFn>(const_cast<void*>(table[kVtablePlaces.*Place]))(self->base, a, b, c, d, e, f, g);
}

inline StandIn* device_before(ID3D12Device* device, bool buffers) {
  static const Table plain;
  static const Table counting = [] {
    Table table;
    table.set(kVtablePlaces.device_create_command_list, &counted<&VtablePlaces::device_create_command_list>);
    table.set(kVtablePlaces.device_create_committed_resource, &counted<&VtablePlaces::device_create_committed_resource>);
    table.set(kVtablePlaces.device_create_fence, &counted<&VtablePlaces::device_create_fence>);
    table.set(kVtablePlaces.device_create_heap, &counted<&VtablePlaces::device_create_heap>);
    return table;
  }();
  device->AddRef();
  return new StandIn{(buffers ? counting : plain).entries, device, 1, {&__uuidof(ID3D12Device), &__uuidof(ID3D12Object)}};
}

inline StandIn* queues_device = nullptr;
inline StandIn* buffers_device = nullptr;

inline HRESULT STDMETHODCALLTYPE queue_get_device(StandIn*, REFIID id, void** out) {
  return as<ID3D12Device>(queues_device)->QueryInterface(id, out);
}
inline void STDMETHODCALLTYPE queue_execute(StandIn* self, UINT count, ID3D12CommandList* const* lists) {
  static_cast<ID3D12CommandQueue*>(self->base)->ExecuteCommandLists(count, lists);
}
inline HRESULT STDMETHODCALLTYPE buffer_get_device(ID3D12Resource*, REFIID id, void** out) {
  return as<ID3D12Device>(buffers_device)->QueryInterface(id, out);
}

// Writes `function` over entry `place` of the table of `object`'s class; answers what stood there.
template <typename F>
F* write_over(IUnknown* object, unsigned place, F* function) {
  void** const entry = const_cast<void**>(*reinterpret_cast<void* const* const*>(object)) + place;
  DWORD old = 0;
  if (!VirtualProtect(entry, sizeof *entry, PAGE_READWRITE, &old)) {
    must(E_FAIL, "writing over a table's entry");
  }
  void* const stood = *entry;
  *entry = reinterpret_cast<void*>(function);
  VirtualProtect(entry, sizeof *entry, old, &old);
  return reinterpret_cast<F*>(stood);
}

// ---- The swap chain the game is given, before the one shown.

using PresentFn = HRESULT STDMETHODCALLTYPE(IDXGISwapChain*, UINT, UINT);
inline PresentFn* overlaid_present = nullptr;  // DXGI's own, under the overlay

struct Chain : StandIn {
  ID3D12Device* device = nullptr;
  ID3D12CommandQueue* games = nullptr;  // the queue the game draws with
  ID3D12CommandQueue* queue = nullptr;  // the generator's, which the swap chain shown was made with
  ID3D12Resource* buffers[4] = {};      // the game's to draw on
  UINT count = 0;
  UINT at = 0;
  ID3D12CommandAllocator* allocators[kShown] = {};
  UINT64 used[kShown] = {};
  ID3D12GraphicsCommandList* list = nullptr;
  ID3D12CommandAllocator* overlay_allocator = nullptr;
  ID3D12GraphicsCommandList* overlay_list = nullptr;
  ID3D12DescriptorHeap* targets = nullptr;
  ID3D12Fence* fence = nullptr;  // the generator's queue's
  ID3D12Fence* games_fence = nullptr;
  UINT64 value = 0;
  UINT64 games_value = 0;
  UINT shown[kBurst] = {};  // the last buffers shown, the latest first

  IDXGISwapChain3* real() const { return static_cast<IDXGISwapChain3*>(base); }
  void wait(UINT64 until) const {
    for (int i = 0; fence->GetCompletedValue() < until; ++i) {
      if (i > 10000) {
        must(E_FAIL, "waiting for the generator's queue");
      }
      Sleep(1);
    }
  }
  void idle() {
    must(queue->Signal(fence, ++value), "Signal");
    wait(value);
  }
  // The buffer shown `back` Presents before the last, its frame done.
  ID3D12Resource* frame(UINT back) {
    idle();
    ID3D12Resource* buffer = nullptr;
    must(real()->GetBuffer(shown[back], IID_PPV_ARGS(&buffer)), "GetBuffer");
    buffer->Release();  // the swap chain keeps it
    return buffer;
  }
};
inline Chain* latest = nullptr;

inline void make_buffers(Chain* chain) {
  DXGI_SWAP_CHAIN_DESC1 desc{};
  must(chain->real()->GetDesc1(&desc), "GetDesc1");
  D3D12_HEAP_PROPERTIES heap{};
  heap.Type = D3D12_HEAP_TYPE_DEFAULT;
  D3D12_RESOURCE_DESC texture{};
  texture.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
  texture.Width = desc.Width;
  texture.Height = desc.Height;
  texture.DepthOrArraySize = 1;
  texture.MipLevels = 1;
  texture.Format = desc.Format;
  texture.SampleDesc.Count = 1;
  texture.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
  for (UINT i = 0; i < chain->count; ++i) {
    must(chain->device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &texture, D3D12_RESOURCE_STATE_PRESENT,
                                                nullptr, IID_PPV_ARGS(&chain->buffers[i])),
         "a stand-in's buffer");
  }
  chain->at = 0;
}

inline void drop_buffers(Chain* chain) {
  for (ID3D12Resource*& buffer : chain->buffers) {
    if (buffer != nullptr) {
      buffer->Release();
      buffer = nullptr;
    }
  }
}

// The game's frame shown, `frames` times, on the calling thread: each buffer filled on the generator's queue.
inline void show(Chain* chain, UINT frames) {
  for (UINT i = 0; i < frames; ++i) {
    const UINT index = chain->real()->GetCurrentBackBufferIndex();
    chain->wait(chain->used[index]);
    must(chain->allocators[index]->Reset(), "Reset");
    must(chain->list->Reset(chain->allocators[index], nullptr), "Reset");
    ID3D12Resource* buffer = nullptr;
    must(chain->real()->GetBuffer(index, IID_PPV_ARGS(&buffer)), "GetBuffer");
    const D3D12_CPU_DESCRIPTOR_HANDLE target = chain->targets->GetCPUDescriptorHandleForHeapStart();
    chain->device->CreateRenderTargetView(buffer, nullptr, target);
    D3D12_RESOURCE_BARRIER barrier{};
    barrier.Transition = {buffer, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, D3D12_RESOURCE_STATE_PRESENT,
                          D3D12_RESOURCE_STATE_RENDER_TARGET};
    chain->list->ResourceBarrier(1, &barrier);
    chain->list->ClearRenderTargetView(target, scene, 0, nullptr);
    std::swap(barrier.Transition.StateBefore, barrier.Transition.StateAfter);
    chain->list->ResourceBarrier(1, &barrier);
    must(chain->list->Close(), "Close");
    ID3D12CommandList* const lists[] = {chain->list};
    chain->queue->ExecuteCommandLists(1, lists);
    must(chain->real()->Present(0, 0), "Present, of the swap chain shown");
    must(chain->queue->Signal(chain->fence, ++chain->value), "Signal");
    chain->used[index] = chain->value;
    buffer->Release();
    for (UINT back = kBurst - 1; back > 0; --back) {
      chain->shown[back] = chain->shown[back - 1];
    }
    chain->shown[0] = index;
    ++shown_frames;
  }
}

inline HRESULT STDMETHODCALLTYPE chain_present(Chain* self, UINT, UINT) {
  must(self->games->Signal(self->games_fence, ++self->games_value), "Signal");
  must(self->queue->Wait(self->games_fence, self->games_value), "Wait");
  if (generating) {
    std::thread([self] { show(self, kBurst); }).join();
  } else {
    show(self, 1);
  }
  self->at = (self->at + 1) % self->count;
  return S_OK;
}
inline HRESULT STDMETHODCALLTYPE chain_present1(Chain* self, UINT sync, UINT flags, const DXGI_PRESENT_PARAMETERS*) {
  return chain_present(self, sync, flags);
}
inline HRESULT STDMETHODCALLTYPE chain_get_buffer(Chain* self, UINT index, REFIID id, void** out) {
  return index < self->count ? self->buffers[index]->QueryInterface(id, out) : DXGI_ERROR_INVALID_CALL;
}
inline UINT STDMETHODCALLTYPE chain_index(Chain* self) { return self->at; }
inline HRESULT STDMETHODCALLTYPE chain_get_desc(Chain* self, DXGI_SWAP_CHAIN_DESC* desc) {
  const HRESULT got = self->real()->GetDesc(desc);
  desc->BufferCount = self->count;
  return got;
}
inline HRESULT STDMETHODCALLTYPE chain_get_desc1(Chain* self, DXGI_SWAP_CHAIN_DESC1* desc) {
  const HRESULT got = self->real()->GetDesc1(desc);
  desc->BufferCount = self->count;
  return got;
}
inline HRESULT STDMETHODCALLTYPE chain_resize(Chain* self, UINT count, UINT width, UINT height, DXGI_FORMAT format,
                                              UINT flags) {
  self->idle();
  drop_buffers(self);
  self->count = count != 0 ? count : self->count;
  const HRESULT resized = self->real()->ResizeBuffers(kShown, width, height, format, flags);
  make_buffers(self);
  return resized;
}
inline HRESULT STDMETHODCALLTYPE chain_resize1(Chain* self, UINT count, UINT width, UINT height, DXGI_FORMAT format,
                                               UINT flags, const UINT*, IUnknown* const*) {
  return chain_resize(self, count, width, height, format, flags);
}
inline void chain_ended(StandIn* stand_in) {
  auto* const chain = static_cast<Chain*>(stand_in);
  chain->idle();
  drop_buffers(chain);
  for (ID3D12CommandAllocator* allocator : chain->allocators) {
    allocator->Release();
  }
  for (IUnknown* held : {static_cast<IUnknown*>(chain->list), static_cast<IUnknown*>(chain->overlay_list),
                         static_cast<IUnknown*>(chain->overlay_allocator), static_cast<IUnknown*>(chain->targets),
                         static_cast<IUnknown*>(chain->fence), static_cast<IUnknown*>(chain->games_fence),
                         static_cast<IUnknown*>(chain->queue), static_cast<IUnknown*>(chain->games),
                         static_cast<IUnknown*>(chain->device)}) {
    held->Release();
  }
  if (latest == chain) {
    latest = nullptr;
  }
}

// An overlay's own work, inside the Present of the swap chain shown: DXGI's entry written over, as some do.
inline HRESULT STDMETHODCALLTYPE overlay_present(IDXGISwapChain* self, UINT sync, UINT flags) {
  if (Chain* const chain = latest; chain != nullptr && static_cast<IUnknown*>(self) == static_cast<IUnknown*>(chain->real())) {
    chain->idle();
    must(chain->overlay_allocator->Reset(), "Reset");
    must(chain->overlay_list->Reset(chain->overlay_allocator, nullptr), "Reset");
    must(chain->overlay_list->Close(), "Close");
    ID3D12CommandList* const lists[] = {chain->overlay_list};
    chain->queue->ExecuteCommandLists(1, lists);
  }
  return overlaid_present(self, sync, flags);
}

// `real`, made with `queue`, both the caller's reference to give; the game's queue is `games`.
inline Chain* chain_before(IDXGISwapChain3* real, ID3D12CommandQueue* queue, ID3D12CommandQueue* games, UINT count) {
  static const Table table = [] {
    Table made;
    made.set(kVtablePlaces.chain_present, &chain_present);
    made.set(kVtablePlaces.chain_present1, &chain_present1);
    made.set(kVtablePlaces.chain_get_buffer, &chain_get_buffer);
    made.set(kVtablePlaces.chain_get_desc, &chain_get_desc);
    made.set(kVtablePlaces.chain_get_desc1, &chain_get_desc1);
    made.set(kVtablePlaces.chain_resize_buffers, &chain_resize);
    made.set(kVtablePlaces.chain_resize_buffers1, &chain_resize1);
    made.set(kVtablePlaces.chain_index, &chain_index);
    return made;
  }();
  auto* const chain = new Chain;
  chain->table = table.entries;
  chain->base = real;
  chain->faces[0] = &__uuidof(IDXGISwapChain);
  chain->faces[1] = &__uuidof(IDXGISwapChain1);
  chain->faces[2] = &__uuidof(IDXGISwapChain2);
  chain->faces[3] = &__uuidof(IDXGISwapChain3);
  chain->ended = &chain_ended;
  chain->queue = queue;
  chain->games = games;
  games->AddRef();
  chain->count = count;
  chain->device = static_cast<ID3D12Device*>(queues_device->base);
  chain->device->AddRef();
  const auto direct = D3D12_COMMAND_LIST_TYPE_DIRECT;
  for (ID3D12CommandAllocator*& allocator : chain->allocators) {
    must(chain->device->CreateCommandAllocator(direct, IID_PPV_ARGS(&allocator)), "CreateCommandAllocator");
  }
  must(chain->device->CreateCommandAllocator(direct, IID_PPV_ARGS(&chain->overlay_allocator)), "CreateCommandAllocator");
  must(chain->device->CreateCommandList(0, direct, chain->allocators[0], nullptr, IID_PPV_ARGS(&chain->list)),
       "CreateCommandList");
  must(chain->list->Close(), "Close");
  must(chain->device->CreateCommandList(0, direct, chain->overlay_allocator, nullptr, IID_PPV_ARGS(&chain->overlay_list)),
       "CreateCommandList");
  must(chain->overlay_list->Close(), "Close");
  D3D12_DESCRIPTOR_HEAP_DESC targets{};
  targets.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
  targets.NumDescriptors = 1;
  must(chain->device->CreateDescriptorHeap(&targets, IID_PPV_ARGS(&chain->targets)), "CreateDescriptorHeap");
  must(chain->device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&chain->fence)), "CreateFence");
  must(chain->device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&chain->games_fence)), "CreateFence");
  make_buffers(chain);
  latest = chain;
  return chain;
}

// ---- The factory's two functions, the mod's.

using ForHwndFn = HRESULT STDMETHODCALLTYPE(IDXGIFactory2*, IUnknown*, HWND, const DXGI_SWAP_CHAIN_DESC1*,
                                            const DXGI_SWAP_CHAIN_FULLSCREEN_DESC*, IDXGIOutput*, IDXGISwapChain1**);
inline ForHwndFn* dxgis_for_hwnd = nullptr;  // where the mod wrote over DXGI's table: what stood there
inline thread_local bool inside = false;

// What the game's stand-in of a queue stands before, or the queue itself; with a reference.
inline ID3D12CommandQueue* games_queue(IUnknown* device);

inline HRESULT make_real(IDXGIFactory2* factory, IUnknown* queue, HWND window, const DXGI_SWAP_CHAIN_DESC1* desc,
                         const DXGI_SWAP_CHAIN_FULLSCREEN_DESC* fullscreen, IDXGIOutput* output, IDXGISwapChain1** out) {
  if (own_factory) {
    return static_cast<IDXGIFactory2*>(reinterpret_cast<StandIn*>(factory)->base)
        ->CreateSwapChainForHwnd(queue, window, desc, fullscreen, output, out);
  }
  return dxgis_for_hwnd(factory, queue, window, desc, fullscreen, output, out);
}

inline HRESULT STDMETHODCALLTYPE factory_for_hwnd(IDXGIFactory2* self, IUnknown* device, HWND window,
                                                  const DXGI_SWAP_CHAIN_DESC1* desc,
                                                  const DXGI_SWAP_CHAIN_FULLSCREEN_DESC* fullscreen, IDXGIOutput* output,
                                                  IDXGISwapChain1** out) {
  ID3D12CommandQueue* const games = games_queue(device);
  if (inside) {  // the mod's own call, through the function it wrote over
    const HRESULT made = make_real(self, games, window, desc, fullscreen, output, out);
    if (SUCCEEDED(made) && overlay && overlaid_present == nullptr) {
      overlaid_present = write_over(*out, kVtablePlaces.chain_present, &overlay_present);
    }
    if (SUCCEEDED(made) && (tells || !factory_adapters)) {
      IDXGISwapChain3* real = nullptr;
      must((*out)->QueryInterface(IID_PPV_ARGS(&real)), "IDXGISwapChain3");
      (*out)->Release();
      games->AddRef();
      *out = as<IDXGISwapChain1>(chain_before(real, games, games, desc->BufferCount));
    }
    games->Release();
    return made;
  }
  IDXGISwapChain1* first = nullptr;
  inside = true;
  must(self->CreateSwapChainForHwnd(games, window, desc, fullscreen, output, &first), "a first swap chain");
  inside = false;
  first->Release();
  ++let_go;
  D3D12_COMMAND_QUEUE_DESC own{};
  own.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
  ID3D12CommandQueue* queue = nullptr;
  must(static_cast<ID3D12Device*>(queues_device->base)->CreateCommandQueue(&own, IID_PPV_ARGS(&queue)), "a queue");
  DXGI_SWAP_CHAIN_DESC1 more = *desc;
  more.BufferCount = kShown;
  IDXGISwapChain1* real1 = nullptr;
  must(make_real(self, queue, window, &more, fullscreen, output, &real1), "the swap chain shown");
  IDXGISwapChain3* real = nullptr;
  must(real1->QueryInterface(IID_PPV_ARGS(&real)), "IDXGISwapChain3");
  real1->Release();
  *out = as<IDXGISwapChain1>(chain_before(real, queue, games, desc->BufferCount));
  games->Release();
  return S_OK;
}

// Not a passing entry, whose code every stand-in's table shares: another mod may hook this one.
inline HRESULT STDMETHODCALLTYPE factory_create(StandIn* self, IUnknown* device, DXGI_SWAP_CHAIN_DESC* desc,
                                                IDXGISwapChain** out) {
  ID3D12CommandQueue* const games = games_queue(device);
  const HRESULT made = static_cast<IDXGIFactory2*>(self->base)->CreateSwapChain(games, desc, out);
  games->Release();
  return made;
}

inline HRESULT STDMETHODCALLTYPE no_adapter(StandIn*, UINT, IUnknown** out) {
  *out = nullptr;
  return DXGI_ERROR_NOT_FOUND;
}

inline IDXGIFactory4* factory_before(IDXGIFactory4* factory) {
  static const Table table = [] {
    Table made;
    made.set(kVtablePlaces.factory_create_swap_chain, &factory_create);
    made.set(kVtablePlaces.factory_create_swap_chain_for_hwnd, &factory_for_hwnd);
    if (!factory_adapters) {
      made.set(kVtablePlaces.factory_enum_adapters, &no_adapter);
      made.set(kVtablePlaces.factory_enum_adapters1, &no_adapter);
    }
    return made;
  }();
  return as<IDXGIFactory4>(new StandIn{table.entries, factory, 1,
                                       {&__uuidof(IDXGIFactory), &__uuidof(IDXGIFactory1), &__uuidof(IDXGIFactory2),
                                        &__uuidof(IDXGIFactory3), &__uuidof(IDXGIFactory4)},
                                       nullptr, &factory_tells});
}

inline const Table& queue_table() {
  static const Table table = [] {
    Table made;
    made.set(kVtablePlaces.queue_get_device, &queue_get_device);
    made.set(kVtablePlaces.queue_execute, &queue_execute);
    return made;
  }();
  return table;
}

inline ID3D12CommandQueue* games_queue(IUnknown* device) {
  if (*reinterpret_cast<const void* const* const*>(device) == queue_table().entries) {
    device = reinterpret_cast<StandIn*>(device)->base;
  }
  ID3D12CommandQueue* queue = nullptr;
  must(device->QueryInterface(IID_PPV_ARGS(&queue)), "the game's queue");
  return queue;
}

// Writes over the function that names a buffer's device, for every resource; answers what stood there.
inline decltype(&buffer_get_device) name_buffers_device(ID3D12Device* device, decltype(&buffer_get_device) function) {
  D3D12_HEAP_PROPERTIES heap{};
  heap.Type = D3D12_HEAP_TYPE_UPLOAD;
  D3D12_RESOURCE_DESC desc{};
  desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
  desc.Width = 256;
  desc.Height = desc.DepthOrArraySize = desc.MipLevels = 1;
  desc.SampleDesc.Count = 1;
  desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
  ID3D12Resource* any = nullptr;
  must(device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc, D3D12_RESOURCE_STATE_GENERIC_READ, nullptr,
                                       IID_PPV_ARGS(&any)),
       "a buffer");
  const auto stood = write_over(any, kVtablePlaces.resource_get_device, function);
  any->Release();
  return stood;
}
inline decltype(&buffer_get_device) buffers_own = nullptr;  // the runtime's own, while the mod's stands there

// The mod in the game's way: its device and queue taken over, and DXGI's factory; each reference given back in kind.
inline void stand_in(IDXGIFactory4*& factory, ID3D12Device* device, ID3D12CommandQueue*& queue) {
  queues_device = device_before(device, false);
  buffers_device = device_before(device, true);
  queue = as<ID3D12CommandQueue>(
      new StandIn{queue_table().entries, queue, 1,
                  {&__uuidof(ID3D12CommandQueue), &__uuidof(ID3D12Object), &__uuidof(ID3D12DeviceChild),
                   &__uuidof(ID3D12Pageable)}});
  if (own_factory) {
    factory = factory_before(factory);
  }
  buffers_own = name_buffers_device(device, &buffer_get_device);
}

// Before GraceUI looks at the factory's functions: the mod's in DXGI's own table (own_factory: see main.cpp's jump over
// CreateDXGIFactory1, which answers with factory_before).
inline void write_over_factory() {
  IDXGIFactory4* factory = nullptr;
  must(CreateDXGIFactory1(IID_PPV_ARGS(&factory)), "CreateDXGIFactory1");
  dxgis_for_hwnd = write_over(factory, kVtablePlaces.factory_create_swap_chain_for_hwnd, &factory_for_hwnd);
  factory->Release();
}

// From here on a buffer names the runtime's own device, as it is: a mod may stop standing before it.
inline void leave_buffers() {
  name_buffers_device(static_cast<ID3D12Device*>(buffers_device->base), buffers_own);
}

// Another mod, before GraceUI looks at the factory's functions: it makes the game's swap chain an HDR10 one, names its
// colour space before the game has it, and hands DXGI's own back (D475).
inline HRESULT STDMETHODCALLTYPE naming_for_hwnd(IDXGIFactory2* self, IUnknown* device, HWND window,
                                                 const DXGI_SWAP_CHAIN_DESC1* desc,
                                                 const DXGI_SWAP_CHAIN_FULLSCREEN_DESC* fullscreen, IDXGIOutput* output,
                                                 IDXGISwapChain1** out) {
  const HRESULT made = dxgis_for_hwnd(self, device, window, desc, fullscreen, output, out);
  IDXGISwapChain3* chain = nullptr;
  if (SUCCEEDED(made)) {
    must((*out)->QueryInterface(IID_PPV_ARGS(&chain)), "IDXGISwapChain3");
    must(chain->SetColorSpace1(DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020), "SetColorSpace1");
    chain->Release();
  }
  return made;
}
inline void write_naming_factory() {
  IDXGIFactory4* factory = nullptr;
  must(CreateDXGIFactory1(IID_PPV_ARGS(&factory)), "CreateDXGIFactory1");
  dxgis_for_hwnd = write_over(factory, kVtablePlaces.factory_create_swap_chain_for_hwnd, &naming_for_hwnd);
  factory->Release();
}

}  // namespace layers
