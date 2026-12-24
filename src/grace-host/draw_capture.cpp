// draw_capture.cpp: a mod's pictures (draw_capture.h; proposal 0021 §3, D369).
//
// One capture at a time, in phases an atomic holds, each phase's work on the thread that owns it:
//   idle      GraceUI's thread starts the oldest capture asked (grace-pictures' queue): told `off` at once when the
//             player turned the mod's pictures off, `overlaid` when a hook put on Present after GraceUI's leads to it;
//             else it asks the present thread for the frame: wanted.
//   wanted    the present thread, at its next frame: a reference to the device, the back buffer's format and size;
//             described.
//   described GraceUI's thread makes the capture's objects for that frame (the crop's copy, the picture's target, the
//             readback buffer, two one-descriptor heaps, the pass's root signature and pipeline, an allocator, a list
//             and a fence of the capture's own): armed; or tells the mod `failed`.
//   armed     the present thread, at a later frame of the same format and size, records into the capture's list the
//             crop's copy out of the back buffer, the pass that scales it to the picture and maps it to SDR, and the
//             picture's copy into the readback buffer; submits it on the present queue before GraceUI's own frame
//             (so that nothing of GraceUI's is in it) and signals the capture's fence: taken. A frame of another
//             size or format: missed.
//   taken     GraceUI's thread, once the fence has passed, reads the pixels, lets the objects go, makes the JPEG and
//             the thumbnail and writes them into the store, then tells the mod: idle.
// The present thread only records commands and a fence value, with two compare-exchanges, and waits for nothing
// (invariant 10). A phase that stays wanted or armed for 5 s (no frame came) is taken back by GraceUI's thread, which
// tells the mod `failed`. The mods' side (the queue, the stores, the switch, the ends not yet told) is under g_lock,
// which the present thread never takes.
//
// SAFETY: the Direct3D objects are COM pointers this file owns, each released once; the readback's mapping is read
// within its Map and Unmap; D3D12SerializeRootSignature's address is copied out of GetProcAddress's answer.
#include "draw_capture.h"

#include <windows.h>

#include <d3dcompiler.h>

#include <algorithm>
#include <array>
#include <climits>
#include <atomic>
#include <cstring>
#include <deque>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <system_error>
#include <utility>

#include "draw.h"
#include "draw_atlas.h"
#include "grace/abi/consumers.h"
#include "grace/serve/pictures.h"
#include "hooks.h"
#include "log.h"
#include "session.h"
#include "wake.h"

namespace grace::host::capture {
namespace {

namespace pic = grace::pictures;

constexpr std::uint32_t kOffMax = GRACEUI_MODS_MAX * 4;  // the ids whose pictures are off, kept between sessions
constexpr ULONGLONG kStallMs = 5000;                      // wanted or armed this long with no frame: taken back
constexpr ULONGLONG kFenceMs = 10000;                     // a capture's fence not passed this long: given up on

enum Phase : std::uint32_t {
  kIdle = 0,
  kWanted,
  kDescribing,  // the present thread is reading the frame
  kDescribed,
  kArmed,
  kRecording,   // the present thread is recording
  kTaken,
  kMissed,      // the frame changed, or a command could not be recorded: nothing submitted
  kLost,        // submitted, but its fence could not be signalled: its objects are never let go
};

template <class T>
void release(T*& object) noexcept {
  if (object != nullptr) {
    object->Release();
    object = nullptr;
  }
}

// The frame the present thread describes (wanted to described).
struct Frame {
  ID3D12Device* device = nullptr;  // a reference of the capture's
  DXGI_FORMAT format = DXGI_FORMAT_UNKNOWN;
  std::uint32_t width = 0;
  std::uint32_t height = 0;
};

// One capture's objects, made by GraceUI's thread and recorded into by the present thread.
struct Gpu {
  ID3D12Device* device = nullptr;  // a reference of the capture's
  ID3D12Resource* crop = nullptr;
  ID3D12Resource* target = nullptr;
  ID3D12Resource* readback = nullptr;
  ID3D12DescriptorHeap* srv = nullptr;
  ID3D12DescriptorHeap* rtv = nullptr;
  ID3D12RootSignature* root = nullptr;
  ID3D12PipelineState* pso = nullptr;
  ID3D12CommandAllocator* allocator = nullptr;
  ID3D12GraphicsCommandList* list = nullptr;
  ID3D12Fence* fence = nullptr;
  D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint{};
  std::uint64_t total = 0;  // the readback's bytes, as GetCopyableFootprints counts them (the last row unpadded)
  DXGI_FORMAT format = DXGI_FORMAT_UNKNOWN;  // the frame's it was made for
  std::uint32_t frame_width = 0;
  std::uint32_t frame_height = 0;
  pic::Rect rect;
  pic::Size size;
};

void release_gpu(Gpu& gpu) noexcept {
  release(gpu.list);
  release(gpu.allocator);
  release(gpu.fence);
  release(gpu.pso);
  release(gpu.root);
  release(gpu.rtv);
  release(gpu.srv);
  release(gpu.readback);
  release(gpu.target);
  release(gpu.crop);
  release(gpu.device);
}

constinit std::atomic<std::uint32_t> g_phase{kIdle};
constinit Frame g_frame{};    // the present thread's, until described; GraceUI's thread's after
constinit Gpu g_gpu{};        // GraceUI's thread's, but while armed to taken (the present thread's)
constinit ULONGLONG g_since = 0;  // GraceUI's thread's: when the phase it waits on began
constinit ID3DBlob* g_vs = nullptr;  // the pass's shaders, compiled at the first capture and kept (GraceUI's thread)
constinit ID3DBlob* g_ps = nullptr;
constinit bool g_compile_failed = false;

#if defined(GRACEUI_TEST_EXPORTS)
constinit std::atomic<std::uint32_t> g_taken{0};
constinit std::atomic<std::uint32_t> g_missed{0};
constinit std::atomic<std::uint32_t> g_overlaid{0};
constinit std::atomic<std::uint32_t> g_failed{0};
#endif

// ---- The mods' side, under g_lock.

struct Mods {
  pic::Queue queue;
  std::map<std::string, pic::Store, std::less<>> stores;  // by mod id, read from the disk at its first use
  std::array<std::deque<Result>, GRACEUI_MODS_MAX + 1> ends;  // by mod number: ends not yet told
  std::array<GraceUiConsumer, GRACEUI_MODS_MAX + 1> ends_of{};  // whose those ends are
  std::vector<std::string> off;  // ids whose pictures the player turned off
  std::uint64_t off_revision = 1;
  std::set<std::string, std::less<>> asked;  // ids that asked for a capture this session
  pic::Held held;  // bytes captures' JPEGs, until their mods take them (ABI 1.18, D373)
  std::map<std::string, std::uint64_t, std::less<>> bytes_read;  // by mod id: pictures taken as bytes this session
  pic::Shown shown;  // the kept picture each mod shows in its own panels (ABI 1.23, D434)
  // The capture in flight's mod, and whether its picture is still to be kept (not forgotten, its mod not gone).
  std::string flight_id;
  std::uint32_t flight_owner = 0;
  bool flight_kept = false;
  bool flight_gone = false;  // its mod disconnected (forget_mod): its end is told to nobody
};

constinit SRWLOCK g_lock = SRWLOCK_INIT;
// The stores' files on the disk, held while they are written or deleted, always before g_lock and never waited for with
// it held (D378): GraceUI's thread asks g_lock at every pass, and must not wait on a disk there.
constinit SRWLOCK g_files_lock = SRWLOCK_INIT;

Mods& mods() {
  static Mods* const m = new Mods();  // never freed: GraceUI never unloads
  return *m;
}

class Locked {
 public:
  Locked() noexcept { AcquireSRWLockExclusive(&g_lock); }
  ~Locked() { ReleaseSRWLockExclusive(&g_lock); }
  Locked(const Locked&) = delete;
  Locked& operator=(const Locked&) = delete;
};

class Files {
 public:
  Files() noexcept { AcquireSRWLockExclusive(&g_files_lock); }
  ~Files() { ReleaseSRWLockExclusive(&g_files_lock); }
  Files(const Files&) = delete;
  Files& operator=(const Files&) = delete;
};

// The mod's captures ended and not yet polled, and its bytes held (ABI 1.18, D373): a bytes capture whose end is
// unread and whose bytes are held counts once. Under g_lock.
std::uint32_t unread_locked(const Mods& m, std::uint32_t owner, GraceUiConsumer consumer) {
  std::uint32_t count = m.held.count_of(consumer);
  if (owner != 0 && owner <= GRACEUI_MODS_MAX && m.ends_of[owner] == consumer) {
    for (const Result& end : m.ends[owner]) {
      count += m.held.holds(consumer, end.ticket) ? 0 : 1;
    }
  }
  return count;
}

// Each slot's picture the present thread may draw, as the mods' asks stand. Under g_lock, after any change of them.
void want_shown_locked(const Mods& m) noexcept {
  for (std::uint32_t slot = 0; slot < pic::kShownSlots; ++slot) {
    draw::want_picture(draw::kPanelSlot + slot, m.shown.wanted(slot));
  }
}

// ---- The store's files: Game\GraceUI\user\pictures\<mod id>\<key>.jpg and <key>.thumb, and <key>.panel for a picture
// kept for the mod's own panels too (D434). Ids and keys are of
// a-z, 0-9, '.', '_' and '-' (connect's and grace-pictures' checks), so that they name nothing but those files.

bool folder_of(std::string_view id, std::filesystem::path& out) {
  std::wstring folder;
  if (!atlas::own_folder(folder)) {
    return false;
  }
  out = std::filesystem::path(folder) / L"user" / L"pictures" / std::filesystem::path(std::string(id));
  return true;
}

// A mod's store as its folder holds it: each key's files' sizes together. A picture is its JPEG: what lies there without
// one (a part left by a process that ended while it wrote, a file that could not be deleted when its picture was let go)
// is no picture, and is deleted. Under g_files_lock, so that no part being written is taken for one left.
pic::Store read_store(std::string_view id) {
  pic::Store store;
  std::filesystem::path folder;
  std::error_code error;
  if (!folder_of(id, folder) || !std::filesystem::is_directory(folder, error)) {
    return store;
  }
  std::map<std::string, std::uint64_t, std::less<>> sizes;
  std::set<std::string, std::less<>> pictures;           // the keys whose JPEG is there
  std::vector<std::pair<std::string, std::filesystem::path>> strays;  // a key's other files, and parts (of no key)
  for (std::filesystem::directory_iterator it(folder, error), end; !error && it != end; it.increment(error)) {
    std::error_code entry;  // an entry's own: one gone mid-scan is skipped, never counted as 2^64 - 1 bytes
    if (!it->is_regular_file(entry)) {
      continue;
    }
    // A name of ASCII alone can be a key's; any other is not GraceUI's.
    const std::wstring wide = it->path().filename().wstring();
    if (std::any_of(wide.begin(), wide.end(), [](wchar_t c) { return c <= L' ' || c > L'~'; })) {
      continue;
    }
    std::string name;
    for (const wchar_t c : wide) {
      name.push_back(static_cast<char>(c));
    }
    std::string_view key = name;
    const bool part = key.ends_with(".part");
    if (part) {
      key.remove_suffix(5);
    }
    const bool jpeg = key.ends_with(".jpg");
    if (jpeg) {
      key.remove_suffix(4);
    } else if (key.ends_with(".thumb") || key.ends_with(".panel")) {
      key.remove_suffix(6);
    } else {
      continue;  // not GraceUI's
    }
    if (pic::valid_key(key) && part) {
      strays.emplace_back(std::string(), it->path());
    } else if (pic::valid_key(key)) {
      if (jpeg) {
        pictures.emplace(key);
      } else {
        strays.emplace_back(std::string(key), it->path());
      }
      const std::uintmax_t size = it->file_size(entry);
      if (!entry) {
        sizes[std::string(key)] += size;
      }
    }
  }
  for (const auto& [key, bytes] : sizes) {
    if (pictures.find(key) != pictures.end()) {
      store.put(key, bytes);
    }
  }
  for (const auto& [key, path] : strays) {
    if (pictures.find(key) == pictures.end()) {
      std::error_code ignored;
      std::filesystem::remove(path, ignored);
    }
  }
  return store;
}

// The mod's store, read at its first use: outside the lock (it reads the disk), then kept unless another thread kept
// one meanwhile. Call with neither g_lock nor g_files_lock held.
void ensure_store(std::string_view id) {
  const auto read = [id] {
    const Locked locked;
    return mods().stores.find(id) != mods().stores.end();
  };
  if (read()) {
    return;
  }
  const Files files;
  if (read()) {
    return;  // another thread read it while this one waited
  }
  pic::Store store = read_store(id);
  const Locked locked;
  mods().stores.emplace(std::string(id), std::move(store));
}

// A file's bytes written whole to `part`, closed; false, and no part left, if they could not be.
bool write_part(const std::filesystem::path& part, const std::vector<std::uint8_t>& bytes) {
  bool written = false;
  {
    std::ofstream out(part, std::ios::binary | std::ios::trunc);
    // SAFETY: the bytes as the char a stream writes; read within the call.
    out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    out.close();
    written = !out.fail();
  }
  if (!written) {
    std::error_code ignored;
    std::filesystem::remove(part, ignored);
  }
  return written;
}

// A part moved over its file. No write-through: a picture lost to a crash is a step without its picture, and GraceUI's
// thread does not wait on the disk for it.
bool move_into(const std::filesystem::path& part, const std::filesystem::path& path) noexcept {
  return MoveFileExW(part.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING) != 0;
}

void delete_files(std::string_view id, const std::vector<std::string>& keys) {
  std::filesystem::path folder;
  if (keys.empty() || !folder_of(id, folder)) {
    return;
  }
  for (const std::string& key : keys) {
    std::error_code ignored;
    std::filesystem::remove(folder / std::filesystem::path(key + ".jpg"), ignored);
    std::filesystem::remove(folder / std::filesystem::path(key + ".thumb"), ignored);
    std::filesystem::remove(folder / std::filesystem::path(key + ".panel"), ignored);
  }
}

// ---- Telling a mod (under g_lock).

void tell_locked(std::uint32_t owner, GraceUiConsumer consumer, const Result& result) {
  if (owner == 0 || owner > GRACEUI_MODS_MAX || consumer == 0) {
    return;
  }
  Mods& m = mods();
  if (m.ends_of[owner] != consumer) {
    m.ends[owner].clear();  // the number's earlier mod's
    m.ends_of[owner] = consumer;
  }
  m.ends[owner].push_back(result);
}

// The capture in flight has ended: told to its mod if it is still there, and the queue's next may start. Never throws,
// so that the queue always moves on.
void end_flight(std::uint32_t status, std::uint32_t width = 0, std::uint32_t height = 0,
                std::vector<std::uint8_t>* bytes = nullptr) noexcept {
  std::uint32_t owner = 0;
  {
    const Locked locked;
    Mods& m = mods();
    const std::uint64_t ticket = m.queue.flight().ticket;
    const GraceUiConsumer consumer = m.queue.flight().mod;
    // Told only while its mod is connected: forget_mod marks the flight of a mod that went, under this lock, so that a
    // newcomer given its number is never told, nor loses, another's ends.
    if (ticket != 0 && m.flight_owner != 0 && !m.flight_gone) {
      // A picture forgotten while it was taken is told as failed: it was not kept.
      const std::uint32_t said = status == GRACEUI_CAPTURE_OK && !m.flight_kept ? GRACEUI_CAPTURE_FAILED : status;
      try {
        // A bytes capture's JPEG is held for its mod from its end, which says its length (ABI 1.18, D373).
        std::uint64_t length = 0;
        if (said == GRACEUI_CAPTURE_OK && bytes != nullptr) {
          length = bytes->size();
          m.held.put(consumer, ticket, std::move(*bytes), static_cast<std::int64_t>(GetTickCount64()));
        }
        tell_locked(m.flight_owner, consumer, Result{ticket, said, said == GRACEUI_CAPTURE_OK ? width : 0,
                                                     said == GRACEUI_CAPTURE_OK ? height : 0, length});
        owner = m.flight_owner;
      } catch (...) {
        // An allocation failed: this end goes untold, and the queue moves on all the same.
      }
    }
    m.queue.finish(ticket);
    m.flight_id.clear();
    m.flight_owner = 0;
    m.flight_kept = false;
    m.flight_gone = false;
  }
  if (owner != 0) {
    wake::signal(owner);
  }
#if defined(GRACEUI_TEST_EXPORTS)
  if (status == GRACEUI_CAPTURE_OVERLAID) {
    g_overlaid.fetch_add(1, std::memory_order_relaxed);
  } else if (status == GRACEUI_CAPTURE_FAILED) {
    g_failed.fetch_add(1, std::memory_order_relaxed);
  }
#endif
}

// ---- GraceUI's thread: the objects.

// The crop's copy's format and its view's for the back buffer's: a typeless copy of the same family, read as UNORM
// (or FLOAT), so that an sRGB format's texels are read as they are stored. False for a format GraceUI cannot read.
bool formats_for(DXGI_FORMAT format, DXGI_FORMAT& copy, DXGI_FORMAT& view) noexcept {
  switch (format) {
    case DXGI_FORMAT_R8G8B8A8_UNORM:
    case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB:
    case DXGI_FORMAT_R8G8B8A8_TYPELESS:
      copy = DXGI_FORMAT_R8G8B8A8_TYPELESS;
      view = DXGI_FORMAT_R8G8B8A8_UNORM;
      return true;
    case DXGI_FORMAT_B8G8R8A8_UNORM:
    case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB:
    case DXGI_FORMAT_B8G8R8A8_TYPELESS:
      copy = DXGI_FORMAT_B8G8R8A8_TYPELESS;
      view = DXGI_FORMAT_B8G8R8A8_UNORM;
      return true;
    case DXGI_FORMAT_R10G10B10A2_UNORM:
    case DXGI_FORMAT_R10G10B10A2_TYPELESS:
      copy = DXGI_FORMAT_R10G10B10A2_TYPELESS;
      view = DXGI_FORMAT_R10G10B10A2_UNORM;
      return true;
    case DXGI_FORMAT_R16G16B16A16_FLOAT:
    case DXGI_FORMAT_R16G16B16A16_TYPELESS:
      copy = DXGI_FORMAT_R16G16B16A16_TYPELESS;
      view = DXGI_FORMAT_R16G16B16A16_FLOAT;
      return true;
    default:
      return false;
  }
}

bool compile_pass() noexcept {
  if (g_vs != nullptr && g_ps != nullptr) {
    return true;
  }
  if (g_compile_failed) {
    return false;
  }
  // The compiler's first words, for the log: its message names a line of GraceUI's own source, never a path.
  char why[128] = "no message";
  const auto compile = [&why](const char* entry, const char* target, ID3DBlob** out) {
    ID3DBlob* errors = nullptr;
    const HRESULT result = D3DCompile(pic::kCaptureHlsl, pic::kCaptureHlslLength, "capture", nullptr, nullptr, entry,
                                      target, 0, 0, out, &errors);
    if (errors != nullptr && errors->GetBufferSize() > 0) {
      const auto* text = static_cast<const char*>(errors->GetBufferPointer());
      std::size_t length = 0;
      while (length + 1 < sizeof why && length < errors->GetBufferSize() && text[length] != '\0' &&
             text[length] != '\n' && text[length] != '\r') {
        why[length] = text[length];
        ++length;
      }
      why[length] = '\0';
    }
    release(errors);
    return SUCCEEDED(result) && *out != nullptr;
  };
  if (!compile("vs_main", "vs_5_0", &g_vs) || !compile("ps_main", "ps_5_0", &g_ps)) {
    release(g_vs);
    release(g_ps);
    g_compile_failed = true;
    log_line("the capture pass's shaders could not be compiled (%s): no picture can be taken this session", why);
    return false;
  }
  return true;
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
  D3D12_DESCRIPTOR_RANGE range{};
  range.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
  range.NumDescriptors = 1;
  D3D12_ROOT_PARAMETER parameters[2]{};
  parameters[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
  parameters[0].Constants.ShaderRegister = 0;  // b0: the sizes, the source and the factor
  parameters[0].Constants.Num32BitValues = 8;
  parameters[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
  parameters[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
  parameters[1].DescriptorTable.NumDescriptorRanges = 1;
  parameters[1].DescriptorTable.pDescriptorRanges = &range;  // t0: the crop's copy
  parameters[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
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
  if (FAILED(serialized) || blob == nullptr) {
    release(blob);
    return false;
  }
  const HRESULT made =
      gpu.device->CreateRootSignature(0, blob->GetBufferPointer(), blob->GetBufferSize(), IID_PPV_ARGS(&gpu.root));
  release(blob);
  return SUCCEEDED(made);
}

bool make_pso(Gpu& gpu) noexcept {
  D3D12_GRAPHICS_PIPELINE_STATE_DESC desc{};
  desc.pRootSignature = gpu.root;
  desc.VS = {g_vs->GetBufferPointer(), g_vs->GetBufferSize()};
  desc.PS = {g_ps->GetBufferPointer(), g_ps->GetBufferSize()};
  desc.BlendState.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
  desc.SampleMask = UINT_MAX;
  desc.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
  desc.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
  desc.RasterizerState.DepthClipEnable = TRUE;
  desc.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
  desc.NumRenderTargets = 1;
  desc.RTVFormats[0] = DXGI_FORMAT_R8G8B8A8_UNORM;
  desc.SampleDesc.Count = 1;
  return SUCCEEDED(gpu.device->CreateGraphicsPipelineState(&desc, IID_PPV_ARGS(&gpu.pso)));
}

bool make_texture(ID3D12Device* device, std::uint32_t width, std::uint32_t height, DXGI_FORMAT format,
                  D3D12_RESOURCE_FLAGS flags, D3D12_RESOURCE_STATES state, ID3D12Resource*& out) noexcept {
  D3D12_HEAP_PROPERTIES heap{};
  heap.Type = D3D12_HEAP_TYPE_DEFAULT;
  D3D12_RESOURCE_DESC desc{};
  desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
  desc.Width = width;
  desc.Height = height;
  desc.DepthOrArraySize = 1;
  desc.MipLevels = 1;
  desc.Format = format;
  desc.SampleDesc.Count = 1;
  desc.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
  desc.Flags = flags;
  D3D12_CLEAR_VALUE clear{};
  clear.Format = format;
  const bool target = (flags & D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET) != 0;
  return SUCCEEDED(device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc, state,
                                                   target ? &clear : nullptr, IID_PPV_ARGS(&out)));
}

// Everything a capture needs for the frame described, on GraceUI's thread. The device's reference passes to `gpu`.
bool make_gpu(Gpu& gpu, const Frame& frame, const pic::Job& job) noexcept {
  gpu.device = frame.device;
  gpu.format = frame.format;
  gpu.frame_width = frame.width;
  gpu.frame_height = frame.height;
  DXGI_FORMAT copy = DXGI_FORMAT_UNKNOWN;
  DXGI_FORMAT view = DXGI_FORMAT_UNKNOWN;
  if (!formats_for(frame.format, copy, view) || !compile_pass()) {
    return false;
  }
  gpu.rect = pic::crop_rect(job.cropped ? job.crop : pic::Crop{}, frame.width, frame.height);
  gpu.size = pic::picture_size(gpu.rect.w, gpu.rect.h, job.bytes ? job.side : pic::kPictureSide);
  if (gpu.rect.w == 0 || gpu.size.w == 0) {
    return false;
  }
  ID3D12Device* device = gpu.device;
  if (!make_root(gpu) || !make_pso(gpu) ||
      !make_texture(device, gpu.rect.w, gpu.rect.h, copy, D3D12_RESOURCE_FLAG_NONE, D3D12_RESOURCE_STATE_COPY_DEST,
                    gpu.crop) ||
      !make_texture(device, gpu.size.w, gpu.size.h, DXGI_FORMAT_R8G8B8A8_UNORM,
                    D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET, D3D12_RESOURCE_STATE_RENDER_TARGET, gpu.target)) {
    return false;
  }
  const D3D12_RESOURCE_DESC target_desc = gpu.target->GetDesc();
  UINT64 total = 0;
  device->GetCopyableFootprints(&target_desc, 0, 1, 0, &gpu.footprint, nullptr, nullptr, &total);
  gpu.total = total;
  D3D12_HEAP_PROPERTIES readback_heap{};
  readback_heap.Type = D3D12_HEAP_TYPE_READBACK;
  D3D12_RESOURCE_DESC buffer{};
  buffer.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
  buffer.Width = total;
  buffer.Height = 1;
  buffer.DepthOrArraySize = 1;
  buffer.MipLevels = 1;
  buffer.SampleDesc.Count = 1;
  buffer.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
  if (total == 0 || FAILED(device->CreateCommittedResource(&readback_heap, D3D12_HEAP_FLAG_NONE, &buffer,
                                                           D3D12_RESOURCE_STATE_COPY_DEST, nullptr,
                                                           IID_PPV_ARGS(&gpu.readback)))) {
    return false;
  }
  D3D12_DESCRIPTOR_HEAP_DESC srv{};
  srv.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
  srv.NumDescriptors = 1;
  srv.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
  D3D12_DESCRIPTOR_HEAP_DESC rtv{};
  rtv.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
  rtv.NumDescriptors = 1;
  if (FAILED(device->CreateDescriptorHeap(&srv, IID_PPV_ARGS(&gpu.srv))) ||
      FAILED(device->CreateDescriptorHeap(&rtv, IID_PPV_ARGS(&gpu.rtv)))) {
    return false;
  }
  D3D12_SHADER_RESOURCE_VIEW_DESC view_desc{};
  view_desc.Format = view;
  view_desc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
  view_desc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
  view_desc.Texture2D.MipLevels = 1;
  device->CreateShaderResourceView(gpu.crop, &view_desc, gpu.srv->GetCPUDescriptorHandleForHeapStart());
  device->CreateRenderTargetView(gpu.target, nullptr, gpu.rtv->GetCPUDescriptorHandleForHeapStart());
  if (FAILED(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&gpu.allocator))) ||
      FAILED(device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, gpu.allocator, nullptr,
                                       IID_PPV_ARGS(&gpu.list))) ||
      FAILED(gpu.list->Close()) || FAILED(device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&gpu.fence)))) {
    return false;
  }
  return true;
}

// ---- GraceUI's thread: the phases.

// Starts the queue's next capture, if none is in flight: told at once when it cannot be taken, else wanted.
void start_next() {
  for (int guard = 0; guard < 8; ++guard) {
    pic::Job job;
    {
      const Locked locked;
      Mods& m = mods();
      if (!m.queue.start(job)) {
        return;
      }
      m.flight_kept = true;  // until its mod goes, or forgets its key (forget_mod, forget)
      m.flight_gone = false;
      m.flight_owner = 0;
      m.flight_id.clear();
    }
    // Its mod's number and id, asked outside g_lock.
    const std::uint32_t owner = session::consumers().owner_of(job.mod);
    grace::abi::ConsumerInfo info;
    const bool there = owner != 0 && session::consumers().info_of(owner, info);
    std::string id = there ? std::string(info.id) : std::string();
    {
      const Locked locked;
      Mods& m = mods();
      m.flight_owner = owner;
      m.flight_kept = m.flight_kept && there;
      m.flight_id = id;
      if (!m.flight_kept) {
        id.clear();
      }
    }
    if (id.empty()) {
      end_flight(GRACEUI_CAPTURE_FAILED);  // its mod went before it started
      continue;
    }
    if (off(id)) {
      end_flight(GRACEUI_CAPTURE_OFF);
      continue;
    }
    if (!hooks::present_leads_here()) {
      end_flight(GRACEUI_CAPTURE_OVERLAID);
      continue;
    }
    g_since = GetTickCount64();
    g_phase.store(kWanted, std::memory_order_release);
    return;
  }
}

void arm() {
  const Frame frame = g_frame;
  g_frame = Frame{};
  pic::Job job;
  {
    const Locked locked;
    job = mods().queue.flight();
  }
  Gpu gpu;
  if (!make_gpu(gpu, frame, job)) {
    release_gpu(gpu);
    g_phase.store(kIdle, std::memory_order_release);
    log_line("a capture could not be taken: its objects could not be made for a frame of %ux%u", frame.width,
             frame.height);
    end_flight(GRACEUI_CAPTURE_FAILED);
    return;
  }
  g_gpu = gpu;
  g_since = GetTickCount64();
  g_phase.store(kArmed, std::memory_order_release);
}

// The picture, from the readback, kept: its files written and its store's room counted. False if not written.
// A capture given up with its objects perhaps still in the GPU's hands: let go of when the device was removed (it runs
// no more work, and GraceUI lets a removed device go, L3, so the game can make a new one); kept for the session else.
void give_up(Gpu& gpu) noexcept {
  if (gpu.device != nullptr && gpu.device->GetDeviceRemovedReason() != S_OK) {
    release_gpu(gpu);
  }
  g_gpu = Gpu{};
}

bool keep(const pic::Image& picture) {
  std::string id;
  std::string key;
  bool for_panel = false;
  {
    const Locked locked;
    const Mods& m = mods();
    if (!m.flight_kept) {
      return false;
    }
    id = m.flight_id;
    key = m.queue.flight().key;
    for_panel = m.queue.flight().panel;
  }
  const std::vector<std::uint8_t> jpeg = pic::encode_jpeg(picture);
  const std::vector<std::uint8_t> thumb = pic::encode_thumb(pic::thumbnail(picture));
  const std::vector<std::uint8_t> panel = for_panel ? pic::encode_panel(picture) : std::vector<std::uint8_t>();
  std::filesystem::path folder;
  std::error_code error;
  if (jpeg.empty() || thumb.empty() || (for_panel && panel.empty()) || !folder_of(id, folder)) {
    return false;
  }
  std::filesystem::create_directories(folder, error);
  const std::filesystem::path jpg = folder / std::filesystem::path(key + ".jpg");
  const std::filesystem::path thumb_file = folder / std::filesystem::path(key + ".thumb");
  std::filesystem::path jpg_part = jpg;
  jpg_part += L".part";
  std::filesystem::path thumb_part = thumb_file;
  thumb_part += L".part";
  const std::filesystem::path panel_file = folder / std::filesystem::path(key + ".panel");
  std::filesystem::path panel_part = panel_file;
  panel_part += L".part";
  std::error_code ignored;
  std::error_code held;
  ensure_store(id);
  const Files files;  // a forget of this key waits until the store counts it, and deletes it then (D378)
  // Every part written before any is moved, and the earlier picture's pixels for panels gone before its JPEG is
  // replaced: a key's files are its new picture's, or its earlier one's, or gone with the key from the store, never a
  // picture with another's thumbnail or pixels, even if the process ends in the middle.
  if (error || !write_part(jpg_part, jpeg) || !write_part(thumb_part, thumb) ||
      (for_panel && !write_part(panel_part, panel)) || (std::filesystem::remove(panel_file, held), held) ||
      !move_into(jpg_part, jpg)) {
    std::filesystem::remove(jpg_part, ignored);
    std::filesystem::remove(thumb_part, ignored);
    std::filesystem::remove(panel_part, ignored);
    log_line("a picture of %s's could not be written to GraceUI's store", id.c_str());
    return false;
  }
  if (!move_into(thumb_part, thumb_file) || (for_panel && !move_into(panel_part, panel_file))) {
    std::filesystem::remove(thumb_part, ignored);
    std::filesystem::remove(panel_part, ignored);
    std::filesystem::remove(jpg, ignored);
    std::filesystem::remove(thumb_file, ignored);
    std::filesystem::remove(panel_file, ignored);
    {
      const Locked locked;
      mods().stores[id].drop(key);  // the earlier picture's files went with it
    }
    log_line("a picture of %s's could not be written to GraceUI's store", id.c_str());
    return false;
  }
  {
    const Locked locked;
    Mods& m = mods();
    if (m.flight_kept) {
      m.stores[id].put(key, jpeg.size() + thumb.size() + panel.size());
      return true;
    }
  }
  delete_files(id, {key});  // forgotten while it was written: its files go after all
  return false;
}

void finish_taken() {
  Gpu& gpu = g_gpu;
  if (gpu.fence->GetCompletedValue() < 1) {
    if (GetTickCount64() - g_since > kFenceMs) {
      // The GPU never finished it: its objects may still be in use, so they are let go of only with a removed device.
      give_up(gpu);
      g_phase.store(kIdle, std::memory_order_release);
      log_line("a capture's work on the GPU did not finish within 10 s: it was given up");
      end_flight(GRACEUI_CAPTURE_FAILED);
    }
    return;
  }
  const bool removed = gpu.device->GetDeviceRemovedReason() != S_OK;
  pic::Image picture;
  void* mapped = nullptr;
  const D3D12_RANGE range{0, static_cast<SIZE_T>(gpu.total)};
  if (!removed && SUCCEEDED(gpu.readback->Map(0, &range, &mapped)) && mapped != nullptr) {
    const auto* rows = static_cast<const std::uint8_t*>(mapped) + gpu.footprint.Offset;
    picture = pic::from_rgba_rows(rows, gpu.footprint.Footprint.RowPitch, gpu.size.w, gpu.size.h);
    const D3D12_RANGE written{0, 0};
    gpu.readback->Unmap(0, &written);
  }
  const pic::Size size = gpu.size;
  release_gpu(gpu);
  g_gpu = Gpu{};
  g_phase.store(kIdle, std::memory_order_release);
  bool bytes = false;
  {
    const Locked locked;
    bytes = mods().queue.flight().bytes;
  }
  if (bytes) {
    // For its mod alone (ABI 1.18, D373): encoded here, held for take_capture, never written or kept.
    std::vector<std::uint8_t> jpeg = picture.rgb.empty() ? std::vector<std::uint8_t>() : pic::encode_jpeg(picture);
    if (jpeg.empty()) {
      end_flight(GRACEUI_CAPTURE_FAILED);
      return;
    }
#if defined(GRACEUI_TEST_EXPORTS)
    g_taken.fetch_add(1, std::memory_order_relaxed);
#endif
    end_flight(GRACEUI_CAPTURE_OK, size.w, size.h, &jpeg);
    return;
  }
  if (picture.rgb.empty() || !keep(picture)) {
    end_flight(GRACEUI_CAPTURE_FAILED);
    return;
  }
#if defined(GRACEUI_TEST_EXPORTS)
  g_taken.fetch_add(1, std::memory_order_relaxed);
#endif
  end_flight(GRACEUI_CAPTURE_OK, size.w, size.h);
}

void serve_once() {
  switch (g_phase.load(std::memory_order_acquire)) {
    case kIdle:
      start_next();
      return;
    case kDescribed:
      arm();
      return;
    case kTaken:
      finish_taken();
      return;
    case kMissed:
      release_gpu(g_gpu);
      g_gpu = Gpu{};
      g_phase.store(kIdle, std::memory_order_release);
#if defined(GRACEUI_TEST_EXPORTS)
      g_missed.fetch_add(1, std::memory_order_relaxed);
#endif
      end_flight(GRACEUI_CAPTURE_FAILED);
      return;
    case kLost:
      give_up(g_gpu);  // submitted with no fence to tell its end: let go of only with a removed device
      g_phase.store(kIdle, std::memory_order_release);
      end_flight(GRACEUI_CAPTURE_FAILED);
      return;
    case kWanted:
    case kArmed: {
      if (GetTickCount64() - g_since <= kStallMs) {
        return;
      }
      // No frame came (the overlay off, the game paused in its loading): taken back, unless the present thread has
      // just begun with it.
      std::uint32_t expected = g_phase.load(std::memory_order_acquire);
      if ((expected == kWanted || expected == kArmed) &&
          g_phase.compare_exchange_strong(expected, kIdle, std::memory_order_acq_rel)) {
        if (expected == kArmed) {
          release_gpu(g_gpu);
          g_gpu = Gpu{};
        }
        end_flight(GRACEUI_CAPTURE_FAILED);
      }
      return;
    }
    default:
      return;  // the present thread's, for the length of one call
  }
}

// ---- The present thread.

void barrier(ID3D12GraphicsCommandList* list, ID3D12Resource* resource, D3D12_RESOURCE_STATES before,
             D3D12_RESOURCE_STATES after) noexcept {
  D3D12_RESOURCE_BARRIER b{};
  b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
  b.Transition.pResource = resource;
  b.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
  b.Transition.StateBefore = before;
  b.Transition.StateAfter = after;
  list->ResourceBarrier(1, &b);
}

// Records the capture into its own list: the crop's copy, the pass, the picture's copy into the readback buffer.
bool record_list(Gpu& gpu, ID3D12Resource* buffer, pic::Source source, float factor) noexcept {
  if (FAILED(gpu.allocator->Reset()) || FAILED(gpu.list->Reset(gpu.allocator, gpu.pso))) {
    return false;
  }
  ID3D12GraphicsCommandList* list = gpu.list;
  barrier(list, buffer, D3D12_RESOURCE_STATE_PRESENT, D3D12_RESOURCE_STATE_COPY_SOURCE);
  D3D12_TEXTURE_COPY_LOCATION from{};
  from.pResource = buffer;
  from.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
  D3D12_TEXTURE_COPY_LOCATION to{};
  to.pResource = gpu.crop;
  to.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
  const D3D12_BOX box{gpu.rect.x, gpu.rect.y, 0, gpu.rect.x + gpu.rect.w, gpu.rect.y + gpu.rect.h, 1};
  list->CopyTextureRegion(&to, 0, 0, 0, &from, &box);
  barrier(list, buffer, D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_PRESENT);
  barrier(list, gpu.crop, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
  ID3D12DescriptorHeap* const heaps[] = {gpu.srv};
  list->SetDescriptorHeaps(1, heaps);
  list->SetGraphicsRootSignature(gpu.root);
  std::uint32_t constants[8] = {gpu.rect.w, gpu.rect.h, gpu.size.w, gpu.size.h, 0, 0, 0, 0};
  const float source_value = static_cast<float>(static_cast<std::uint8_t>(source));
  std::memcpy(&constants[4], &source_value, sizeof source_value);
  std::memcpy(&constants[5], &factor, sizeof factor);
  list->SetGraphicsRoot32BitConstants(0, 8, constants, 0);
  list->SetGraphicsRootDescriptorTable(1, gpu.srv->GetGPUDescriptorHandleForHeapStart());
  const D3D12_CPU_DESCRIPTOR_HANDLE rtv = gpu.rtv->GetCPUDescriptorHandleForHeapStart();
  list->OMSetRenderTargets(1, &rtv, FALSE, nullptr);
  const D3D12_VIEWPORT viewport{0.0f, 0.0f, static_cast<float>(gpu.size.w), static_cast<float>(gpu.size.h), 0.0f, 1.0f};
  const D3D12_RECT scissor{0, 0, static_cast<LONG>(gpu.size.w), static_cast<LONG>(gpu.size.h)};
  list->RSSetViewports(1, &viewport);
  list->RSSetScissorRects(1, &scissor);
  list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
  list->DrawInstanced(3, 1, 0, 0);
  barrier(list, gpu.target, D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_COPY_SOURCE);
  D3D12_TEXTURE_COPY_LOCATION picture{};
  picture.pResource = gpu.target;
  picture.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
  D3D12_TEXTURE_COPY_LOCATION readback{};
  readback.pResource = gpu.readback;
  readback.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
  readback.PlacedFootprint = gpu.footprint;
  list->CopyTextureRegion(&readback, 0, 0, 0, &picture, nullptr);
  return SUCCEEDED(list->Close());
}

}  // namespace

// ---- The mods' threads.

GraceUiStatus ask(GraceUiConsumer consumer, std::uint32_t owner, const char* id, std::string_view key,
                  const pic::Crop* crop, bool panel, std::uint64_t& ticket) noexcept {
  ticket = 0;
  try {
    // A mod id of a name Windows keeps for a device before its first '.' (con, nul, com1) names no folder: a key's
    // rule, which ids otherwise keep, refuses it.
    if (owner == 0 || owner > GRACEUI_MODS_MAX || id == nullptr || !pic::valid_key(id) || !pic::valid_key(key)) {
      return GRACEUI_REFUSED;
    }
    ensure_store(id);
    pic::Ask answer = pic::Ask::refused;
    {
      const Locked locked;
      Mods& m = mods();
      m.asked.emplace(id);
      if (m.stores[id].full()) {
        return GRACEUI_REFUSED;
      }
      answer = m.queue.ask(consumer, key, crop, ticket, unread_locked(m, owner, consumer), panel);
    }
    if (answer == pic::Ask::ok) {
      hooks::wake();  // GraceUI's thread starts it
      return GRACEUI_OK;
    }
    return answer == pic::Ask::busy ? GRACEUI_BUSY : GRACEUI_REFUSED;
  } catch (...) {
    return GRACEUI_FAULT;
  }
}

GraceUiStatus ask_bytes(GraceUiConsumer consumer, std::uint32_t owner, const char* id, std::uint32_t side,
                        const pic::Crop* crop, std::uint64_t& ticket) noexcept {
  ticket = 0;
  try {
    if (owner == 0 || owner > GRACEUI_MODS_MAX || id == nullptr || !pic::valid_key(id)) {
      return GRACEUI_REFUSED;
    }
    pic::Ask answer = pic::Ask::refused;
    {
      const Locked locked;
      Mods& m = mods();
      m.asked.emplace(id);  // the Mods page shows its switch from now
      m.held.expire(static_cast<std::int64_t>(GetTickCount64()));
      answer = m.queue.ask_bytes(consumer, side, crop, ticket, unread_locked(m, owner, consumer));
    }
    if (answer == pic::Ask::ok) {
      hooks::wake();  // GraceUI's thread starts it
      return GRACEUI_OK;
    }
    return answer == pic::Ask::busy ? GRACEUI_BUSY : GRACEUI_REFUSED;
  } catch (...) {
    return GRACEUI_FAULT;
  }
}

GraceUiStatus take_bytes(GraceUiConsumer consumer, const char* id, std::uint64_t ticket, std::uint8_t* buffer,
                         std::uint64_t capacity, std::uint64_t& length) noexcept {
  length = 0;
  try {
    const Locked locked;
    Mods& m = mods();
    m.held.expire(static_cast<std::int64_t>(GetTickCount64()));  // past its 10 s, let go before it is asked for
    std::size_t size = 0;
    const std::size_t room = capacity > SIZE_MAX ? SIZE_MAX : static_cast<std::size_t>(capacity);
    const pic::Take taken = m.held.take(consumer, ticket, buffer, buffer == nullptr ? 0 : room, size);
    length = size;
    if (taken == pic::Take::ok) {
      if (id != nullptr) {
        ++m.bytes_read[std::string(id)];
      }
      return GRACEUI_OK;
    }
    return taken == pic::Take::too_small ? GRACEUI_FULL : GRACEUI_REFUSED;
  } catch (...) {
    return GRACEUI_FAULT;
  }
}

std::uint64_t bytes_read(std::string_view id) noexcept {
  const Locked locked;
  const auto found = mods().bytes_read.find(id);
  return found == mods().bytes_read.end() ? 0 : found->second;
}

GraceUiStatus forget(GraceUiConsumer consumer, std::uint32_t owner, const char* id, std::string_view prefix) noexcept {
  try {
    if (owner == 0 || owner > GRACEUI_MODS_MAX || id == nullptr || !pic::valid_key(id) ||
        !pic::valid_prefix(prefix)) {
      return GRACEUI_REFUSED;
    }
    ensure_store(id);
    const Files files;  // to the end: a key captured again meanwhile is written after its old files are gone (D378)
    std::vector<std::string> gone;
    std::vector<std::uint64_t> dropped;
    {
      const Locked locked;
      Mods& m = mods();
      gone = m.stores[id].forget(prefix);
      dropped = m.queue.drop_prefix(consumer, prefix);
      const pic::Job& flight = m.queue.flight();
      if (flight.ticket != 0 && flight.mod == consumer && !flight.bytes &&
          std::string_view(flight.key).substr(0, prefix.size()) == prefix) {
        m.flight_kept = false;  // in flight under the prefix: not kept
      }
      for (const std::uint64_t ticket : dropped) {
        tell_locked(owner, consumer, Result{ticket, GRACEUI_CAPTURE_FAILED, 0, 0});
      }
    }
    delete_files(id, gone);
    bool untold = !dropped.empty();
    {
      // A picture of them that the mod shows goes with its files (D434): after them, so that no read finds them again.
      const Locked locked;
      Mods& m = mods();
      untold = m.shown.forgotten(consumer, prefix) || untold;
      want_shown_locked(m);
    }
    if (untold) {
      wake::signal(owner);
    }
    return GRACEUI_OK;
  } catch (...) {
    return GRACEUI_FAULT;
  }
}

bool take(GraceUiConsumer consumer, std::uint32_t owner, Result& out) noexcept {
  if (owner == 0 || owner > GRACEUI_MODS_MAX) {
    return false;
  }
  const Locked locked;
  Mods& m = mods();
  if (m.ends_of[owner] != consumer || m.ends[owner].empty()) {
    return false;
  }
  out = m.ends[owner].front();
  m.ends[owner].pop_front();
  return true;
}

void forget_mod(GraceUiConsumer consumer, std::uint32_t owner) noexcept {
  try {
    const Locked locked;
    Mods& m = mods();
    m.queue.drop_mod(consumer);
    if (m.queue.in_flight() && m.queue.flight().mod == consumer) {
      m.flight_kept = false;
      m.flight_gone = true;
    }
    if (owner != 0 && owner <= GRACEUI_MODS_MAX && m.ends_of[owner] == consumer) {
      m.ends[owner].clear();
      m.ends_of[owner] = 0;
    }
    m.held.drop_mod(consumer);  // its bytes not taken, let go (D373)
    m.shown.drop_mod(consumer);  // its picture leaves its slot (D434)
    want_shown_locked(m);
  } catch (...) {
    // A drop allocates nothing; nothing to undo.
  }
}

bool off(std::string_view id) noexcept {
  const Locked locked;
  const std::vector<std::string>& set = mods().off;
  return std::find(set.begin(), set.end(), id) != set.end();
}

bool set_off(std::string_view id, bool now_off) noexcept {
  std::uint64_t untold = 0;  // the mod whose picture goes with the switch
  try {
    const Locked locked;
    Mods& m = mods();
    const auto found = std::find(m.off.begin(), m.off.end(), id);
    if (now_off == (found != m.off.end())) {
      return true;
    }
    if (now_off) {
      if (m.off.size() >= kOffMax) {
        return false;
      }
      m.off.emplace_back(id);
      untold = m.shown.turned_off(id);  // the picture it shows goes too (D434)
      want_shown_locked(m);
    } else {
      m.off.erase(found);
    }
    ++m.off_revision;
  } catch (...) {
    return false;
  }
  if (untold != 0) {
    wake::signal_consumer(untold);
  }
  return true;
}

std::vector<std::string> off_ids() {
  const Locked locked;
  return mods().off;
}

std::size_t restore_off(const std::vector<std::string>& ids) {
  const Locked locked;
  Mods& m = mods();
  m.off.clear();
  for (const std::string& id : ids) {
    if (m.off.size() < kOffMax && std::find(m.off.begin(), m.off.end(), id) == m.off.end()) {
      m.off.push_back(id);
    }
  }
  ++m.off_revision;
  return m.off.size();
}

std::uint64_t off_revision() noexcept {
  const Locked locked;
  return mods().off_revision;
}

bool asked(std::string_view id) noexcept {
  const Locked locked;
  return mods().asked.find(id) != mods().asked.end();
}

void kept(std::string_view id, std::uint64_t& count, std::uint64_t& bytes) noexcept {
  count = 0;
  bytes = 0;
  const Locked locked;
  if (const auto found = mods().stores.find(id); found != mods().stores.end()) {
    count = found->second.count();
    bytes = found->second.bytes();
  }
}

bool read_picture(std::string_view id, std::string_view key, std::string& out) noexcept {
  out.clear();
  try {
    std::filesystem::path folder;
    if (!pic::valid_key(id) || !pic::valid_key(key) || off(id) || !folder_of(id, folder)) {
      return false;
    }
    const std::filesystem::path file = folder / std::filesystem::path(std::string(key) + ".jpg");
    const HANDLE handle = CreateFileW(file.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                      nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (handle == INVALID_HANDLE_VALUE) {
      return false;
    }
    LARGE_INTEGER size{};
    bool read = GetFileSizeEx(handle, &size) != 0 && size.QuadPart > 0 &&
                static_cast<std::uint64_t>(size.QuadPart) <= grace::serve::kMaxPictureBytes;
    if (read) {
      out.resize(static_cast<std::size_t>(size.QuadPart));
      DWORD got = 0;
      read = ReadFile(handle, out.data(), static_cast<DWORD>(out.size()), &got, nullptr) != 0 && got == out.size();
    }
    CloseHandle(handle);
    if (!read) {
      out.clear();
    }
    return read;
  } catch (...) {
    out.clear();
    return false;
  }
}

std::vector<std::uint64_t> stamps(std::string_view id, const std::vector<std::string>& keys) {
  std::vector<std::uint64_t> out(keys.size(), 0);
  if (!pic::valid_key(id) || off(id)) {
    return out;
  }
  ensure_store(id);
  const Locked locked;
  const auto store = mods().stores.find(id);
  if (store != mods().stores.end()) {
    for (std::size_t i = 0; i < keys.size(); ++i) {
      out[i] = store->second.stamp(keys[i]);
    }
  }
  return out;
}

namespace {

// The file of the mod `id`'s picture `key` with GraceUI's own ending `ending`, at most `most` bytes, read whole and
// checked by `decode`: false for none.
bool read_own(std::string_view id, std::string_view key, const char* ending, std::size_t most,
              bool (*decode)(const std::uint8_t*, std::size_t, pic::Image&), pic::Image& out) noexcept {
  out = pic::Image{};
  try {
    std::filesystem::path folder;
    if (!pic::valid_key(id) || !pic::valid_key(key) || off(id) || !folder_of(id, folder)) {
      return false;
    }
    const std::filesystem::path file = folder / std::filesystem::path(std::string(key) + ending);
    const HANDLE handle = CreateFileW(file.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                      nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (handle == INVALID_HANDLE_VALUE) {
      return false;
    }
    std::vector<std::uint8_t> bytes(most + 1);  // one more, so that a longer file is seen as not whole
    DWORD got = 0;
    const bool read = ReadFile(handle, bytes.data(), static_cast<DWORD>(bytes.size()), &got, nullptr) != 0;
    CloseHandle(handle);
    return read && decode(bytes.data(), got, out);
  } catch (...) {
    out = pic::Image{};
    return false;
  }
}

// ---- GraceUI's thread: the pictures mods show in their own panels (D434).

// A picture's pixels, read and waiting for their slot (its last offer may still be copied).
struct Handing {
  std::uint32_t slot = 0;
  std::uint32_t serial = 0;
  std::uint32_t width = 0;
  std::uint32_t height = 0;
  std::vector<std::uint8_t> pixels;
};
std::vector<Handing>& handing() {
  static std::vector<Handing>* const all = new std::vector<Handing>();  // never freed: GraceUI never unloads
  return *all;
}
constinit std::uint64_t g_handing_since = 0;
constexpr std::uint64_t kHandingMs = 5000;  // how long GraceUI's thread keeps awake for a slot, frames not coming

void tell_shown(std::uint64_t mod) noexcept {
  if (mod != 0) {
    wake::signal_consumer(mod);
  }
}

void serve_shown() {
  draw::reclaim_maps();
  for (std::uint32_t slot = 0; slot < pic::kShownSlots; ++slot) {
    const std::uint32_t drawn = draw::map_drawable(draw::kPanelSlot + slot);
    const std::uint32_t failed = draw::map_failed(draw::kPanelSlot + slot);
    std::uint64_t mod = 0;
    {
      const Locked locked;
      Mods& m = mods();
      mod = m.shown.drawn(slot, drawn);
      if (mod == 0 && failed != 0 && m.shown.on_its_way(slot, failed)) {
        mod = m.shown.failed(slot, failed, pic::ShownEnd::not_there);
        want_shown_locked(m);
      }
    }
    tell_shown(mod);
  }
  for (;;) {
    pic::ShownJob job;
    {
      const Locked locked;
      if (!mods().shown.next(job)) {
        break;
      }
    }
    const bool is_off = off(job.id);
    Handing made;
    try {
      // The store says which pictures there are, never the folder alone: a file that could not be deleted when its
      // picture was forgotten or replaced is none.
      ensure_store(job.id);
      bool there = false;
      {
        const Locked locked;
        there = mods().stores[job.id].has(job.key);
      }
      pic::Image picture;
      if (there && !is_off && read_own(job.id, job.key, ".panel", pic::kPanelFileMax, pic::decode_panel, picture)) {
        picture = pic::scaled(picture, job.side);
        handing().reserve(pic::kShownSlots);
        made = Handing{job.slot, job.serial, picture.width, picture.height, pic::to_rgba(picture)};
      }
    } catch (...) {
      made.pixels.clear();  // no memory for it: not there, and its mod is told so
    }
    std::uint64_t mod = 0;
    bool coming = false;
    {
      const Locked locked;
      Mods& m = mods();
      coming = !made.pixels.empty() && m.shown.coming(job.slot, job.serial, made.width, made.height);
      if (made.pixels.empty()) {
        mod = m.shown.failed(job.slot, job.serial, is_off ? pic::ShownEnd::off : pic::ShownEnd::not_there);
        want_shown_locked(m);
      }
    }
    tell_shown(mod);
    if (coming) {
      std::erase_if(handing(), [&](const Handing& h) { return h.slot == job.slot; });
      handing().push_back(std::move(made));
      g_handing_since = GetTickCount64();
    }
  }
  std::erase_if(handing(), [](Handing& h) {
    {
      const Locked locked;
      if (!mods().shown.on_its_way(h.slot, h.serial)) {
        return true;  // another was asked meanwhile, or none
      }
    }
    return draw::offer_map(draw::kPanelSlot + h.slot, h.pixels, h.width, h.height, h.serial);
  });
}

}  // namespace

bool read_thumb(std::string_view id, std::string_view key, pic::Image& out) noexcept {
  return read_own(id, key, ".thumb", pic::kThumbFile, pic::decode_thumb, out);
}

GraceUiStatus show(GraceUiConsumer consumer, const char* id, std::string_view key, std::uint32_t side,
                   std::uint64_t& texture) noexcept {
  texture = 0;
  try {
    if (id == nullptr || !pic::valid_key(id) || (!key.empty() && !pic::valid_key(key))) {
      return GRACEUI_REFUSED;
    }
    std::uint32_t slot = pic::kShownSlots;
    {
      const Locked locked;
      Mods& m = mods();
      if (key.empty()) {
        m.shown.let_go(consumer);
        slot = m.shown.slot_of(consumer);
      } else {
        m.asked.emplace(id);  // the Mods page shows its switch from now
        slot = m.shown.ask(consumer, id, key, side);
      }
      want_shown_locked(m);
    }
    if (!key.empty() && slot == pic::kShownSlots) {
      return GRACEUI_FULL;
    }
    texture = slot == pic::kShownSlots ? 0 : draw::kMapTextureBase + draw::kPanelSlot + slot;
    hooks::wake();  // GraceUI's thread reads it
    return GRACEUI_OK;
  } catch (...) {
    return GRACEUI_FAULT;
  }
}

std::uint64_t shown_texture(GraceUiConsumer consumer) noexcept {
  const Locked locked;
  const std::uint32_t slot = mods().shown.slot_of(consumer);
  return slot == pic::kShownSlots ? 0 : draw::kMapTextureBase + draw::kPanelSlot + slot;
}

bool take_shown(GraceUiConsumer consumer, pic::ShownEvent& out) noexcept {
  const Locked locked;
  return mods().shown.take(consumer, out);
}

// ---- The present thread.

bool wanted() noexcept {
  const std::uint32_t phase = g_phase.load(std::memory_order_acquire);
  return phase == kWanted || phase == kArmed;
}

void record(ID3D12Device* device, ID3D12CommandQueue* queue, ID3D12Resource* buffer, DXGI_FORMAT format,
            std::uint32_t width, std::uint32_t height, pic::Source source, float factor) noexcept {
  std::uint32_t phase = g_phase.load(std::memory_order_acquire);
  if (phase == kWanted) {
    if (device == nullptr || !g_phase.compare_exchange_strong(phase, kDescribing, std::memory_order_acq_rel)) {
      return;
    }
    device->AddRef();
    g_frame = Frame{device, format, width, height};
    g_phase.store(kDescribed, std::memory_order_release);
    hooks::wake();
    return;  // taken at a later frame, once GraceUI's thread has made its objects
  }
  if (phase != kArmed || !g_phase.compare_exchange_strong(phase, kRecording, std::memory_order_acq_rel)) {
    return;
  }
  Gpu& gpu = g_gpu;
  if (queue == nullptr || buffer == nullptr || device != gpu.device || format != gpu.format ||
      width != gpu.frame_width || height != gpu.frame_height || !record_list(gpu, buffer, source, factor)) {
    g_phase.store(kMissed, std::memory_order_release);
    hooks::wake();
    return;
  }
  ID3D12CommandList* const lists[] = {gpu.list};
  queue->ExecuteCommandLists(1, lists);
  g_phase.store(SUCCEEDED(queue->Signal(gpu.fence, 1)) ? kTaken : kLost, std::memory_order_release);
  hooks::wake();
}

// ---- GraceUI's thread.

void serve() noexcept {
  try {
    {
      const Locked locked;
      mods().held.expire(static_cast<std::int64_t>(GetTickCount64()));  // bytes not taken in 10 s, let go (D373)
    }
    serve_once();
    if (g_phase.load(std::memory_order_acquire) == kIdle) {
      start_next();  // the next at once, after one ended
    }
    serve_shown();  // the pictures mods show in their own panels (D434)
  } catch (...) {
    log_line("a capture failed: an exception in GraceUI's thread");
    // A flight left with its phase idle (an allocation failed while it was kept or started) is ended, so that the
    // queue moves on rather than answering the mod busy for the session. Only this thread starts or ends one.
    if (g_phase.load(std::memory_order_acquire) == kIdle) {
      bool left = false;
      {
        const Locked locked;
        left = mods().queue.in_flight();
      }
      if (left) {
        end_flight(GRACEUI_CAPTURE_FAILED);
      }
    }
  }
}

bool busy() noexcept {
  if (g_phase.load(std::memory_order_acquire) != kIdle ||
      (!handing().empty() && GetTickCount64() - g_handing_since < kHandingMs)) {
    return true;
  }
  const Locked locked;
  return mods().queue.waiting() != 0;
}

#if defined(GRACEUI_TEST_EXPORTS)
Counts counts() noexcept {
  return Counts{g_taken.load(std::memory_order_relaxed), g_missed.load(std::memory_order_relaxed),
                g_overlaid.load(std::memory_order_relaxed), g_failed.load(std::memory_order_relaxed)};
}
#endif

}  // namespace grace::host::capture
