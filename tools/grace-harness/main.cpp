// grace-harness: graceui.dll without a game (§2.2, D85). A Direct3D 12 window program that plays the game's part: it
// presents frames of known clear colours, reads the keyboard and mouse through DirectInput and pads through XInput,
// loads a test build of graceui.dll, calls GraceUI_RequestApi(1), reads its frames back to check what GraceUI drew on
// them, and drives the input half through injected input, posted messages and the test exports. Every check prints PASS
// or FAIL with what it saw, and the exit code is 0 only if all passed. BUILD.md runs it under Wine on Xvfb.
//
//   grace-harness.exe [--dll <path to graceui.dll>] [--scenario <name>]
//
// With no scenario it runs "main", then itself again in a new process for each of the others: "two-queues" needs a
// process in which the host has not found a present queue yet, "input" one whose XInput DLLs are loaded before GraceUI
// starts, and "input-ansi" one whose game window is an ANSI window; "abi" (ABI 1's table, connect and notices, and the
// example mod finding GraceUI by name), "copies" (two copies asked at once), "copy-beside-mod" and
// "copy-beside-mod-reversed" (a mod beside a second copy, each way round, D240), "found-by-scan" and "found-by-path"
// (the example finding a renamed copy, and GraceUI's own folder), "anti-cheat" and "anti-cheat-parent" (a simulated hit
// by each clause), "anti-cheat-asked-again" and "anti-cheat-unknown" (a list Windows refuses, D401) each need
// a process whose first GraceUI_RequestApi is theirs; "panels" (S10.4.c: panels and draw lists,
// textures, faces and glyph tables, input through ABI 1 and providers, with the second example mod) one whose
// warm-up comes after its mods have registered their faces.
#define DIRECTINPUT_VERSION 0x0800
#include <windows.h>

#include <d3d12.h>
#include <dinput.h>
#include <dxgi1_6.h>
#include <imm.h>
#include <xinput.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <array>
#include <atomic>
#include <cstdarg>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <limits>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <tuple>
#include <type_traits>
#include <vector>

#include "client.h"  // the server suite's test client: the "pages" scenario is a browser too
#include "grace/pages/builtin.h"
#include "grace/pictures/image.h"     // a picture's thumbnail read back, and the capture pass's arithmetic (D369)
#include "grace/protocol/messages.h"  // kProtocolMinor: page data for a newer GraceUI (D264)
#include "grace/serve/codec.h"
#include "grace/tokens.h"  // the HDR scenario's grounds (D321)
#include "graceui_sys.hpp"
#include "graceui_test.h"
#include "hello_debug_view.h"
#include "hello_space.h"
#include "grace_spike.h"
#include "hello_panel.h"
#include "layers.h"  // mods between the game and the swap chain shown (D459)
#include "island.h"  // grace-dev's invented island: the map scenario's mod answers its tiles (D300)

namespace {

// The GraceUI this build is (the project's version), for the floors and the words that name it.
constexpr std::uint32_t kBuildVersion = GRACEUI_VERSION_PACK(GRACE_BUILD_MAJOR, GRACE_BUILD_MINOR, GRACE_BUILD_PATCH);
constexpr std::uint32_t kNextPatch = GRACEUI_VERSION_PACK(GRACE_BUILD_MAJOR, GRACE_BUILD_MINOR, GRACE_BUILD_PATCH + 1);
constexpr std::uint32_t kNextMinor = GRACEUI_VERSION_PACK(GRACE_BUILD_MAJOR, GRACE_BUILD_MINOR + 1, 0);
constexpr std::uint32_t kNextMajor = GRACEUI_VERSION_PACK(GRACE_BUILD_MAJOR + 1, 0, 0);

std::string version_words(std::uint32_t packed) {
  return std::to_string(GRACEUI_VERSION_MAJOR(packed)) + "." + std::to_string(GRACEUI_VERSION_MINOR(packed)) + "." +
         std::to_string(GRACEUI_VERSION_PATCH(packed));
}

// ---- Results

int g_passed = 0;
int g_failed = 0;

void check(bool ok, const char* name, const char* format, ...) {
  char details[600];
  va_list args;
  va_start(args, format);
  std::vsnprintf(details, sizeof details, format, args);
  va_end(args);
  std::printf("%s %s: %s\n", ok ? "PASS" : "FAIL", name, details);
  std::fflush(stdout);
  ++(ok ? g_passed : g_failed);
}

void note(const char* format, ...) {
  char text[600];
  va_list args;
  va_start(args, format);
  std::vsnprintf(text, sizeof text, format, args);
  va_end(args);
  std::printf("     %s\n", text);
  std::fflush(stdout);
}

[[noreturn]] void fatal(const char* what) {
  std::printf("FAIL harness: %s\n", what);
  std::fflush(stdout);
  std::exit(2);
}

void require(HRESULT result, const char* what) {
  if (FAILED(result)) {
    char text[200];
    std::snprintf(text, sizeof text, "%s (0x%08lx)", what, static_cast<unsigned long>(result));
    fatal(text);
  }
}

template <class T>
void release(T*& object) {
  if (object != nullptr) {
    object->Release();
    object = nullptr;
  }
}

ULONG references(IUnknown* object) {
  object->AddRef();
  return object->Release();
}

// ---- Colours: a different clear colour for every check, so that a stale frame can never pass for a new one.

struct Colour {
  std::uint8_t r;
  std::uint8_t g;
  std::uint8_t b;
};

constexpr Colour kBaseline{40, 60, 90};
constexpr Colour kUntouched{12, 120, 70};
constexpr Colour kPresent{90, 20, 30};
constexpr Colour kPresent1{30, 90, 20};
constexpr Colour kResize{20, 30, 90};
constexpr Colour kResize1{70, 70, 10};
constexpr Colour kSecondCopy{10, 70, 70};
constexpr Colour kRecreated{100, 50, 0};
constexpr Colour kPanel{GRACEUI_TEST_PANEL_R, GRACEUI_TEST_PANEL_G, GRACEUI_TEST_PANEL_B};

std::uint32_t packed(Colour c) {
  return std::uint32_t{c.r} | (std::uint32_t{c.g} << 8) | (std::uint32_t{c.b} << 16) | 0xFF000000u;
}

int channel(std::uint32_t pixel, int shift) { return static_cast<int>((pixel >> shift) & 0xFFu); }

bool close_to(std::uint32_t pixel, Colour c, int tolerance) {
  return std::abs(channel(pixel, 0) - c.r) <= tolerance && std::abs(channel(pixel, 8) - c.g) <= tolerance &&
         std::abs(channel(pixel, 16) - c.b) <= tolerance;
}

// A rectangle of a frame cleared to a colour of its own (the pictures' scenario, D369).
struct Patch {
  D3D12_RECT rect;
  Colour colour;
};

struct Frame {
  UINT width = 0;
  UINT height = 0;
  std::vector<std::uint32_t> pixels;  // a 4-byte format's (RGBA8, BGRA8, RGB10A2), as it lies
  std::vector<std::uint16_t> halves;  // a 16-bit float buffer's, four a pixel (D321)
  std::uint32_t at(UINT x, UINT y) const { return pixels[static_cast<std::size_t>(y) * width + x]; }
};

std::string describe(std::uint32_t pixel) {
  char text[48];
  std::snprintf(text, sizeof text, "%d,%d,%d,%d", channel(pixel, 0), channel(pixel, 8), channel(pixel, 16),
                channel(pixel, 24));
  return text;
}

bool in_panel(UINT x, UINT y) {
  return x >= GRACEUI_TEST_PANEL_X0 && x < GRACEUI_TEST_PANEL_X1 && y >= GRACEUI_TEST_PANEL_Y0 &&
         y < GRACEUI_TEST_PANEL_Y1;
}

// Every pixel is the clear colour.
bool untouched(const Frame& frame, Colour clear, std::string& why) {
  const std::uint32_t want = packed(clear);
  for (UINT y = 0; y < frame.height; ++y) {
    for (UINT x = 0; x < frame.width; ++x) {
      if (frame.at(x, y) != want) {
        char text[120];
        std::snprintf(text, sizeof text, "pixel (%u,%u) is %s, not the clear colour %s", x, y,
                      describe(frame.at(x, y)).c_str(), describe(want).c_str());
        why = text;
        return false;
      }
    }
  }
  why = "every pixel is the clear colour";
  return true;
}

// ---- Notices on a frame (D134): boxes of a known width at the top right, each with its accent at its left.

constexpr Colour colour_of(std::uint32_t rgb) {
  return Colour{static_cast<std::uint8_t>(rgb >> 16), static_cast<std::uint8_t>(rgb >> 8),
                static_cast<std::uint8_t>(rgb)};
}
constexpr Colour kNoticeGround = colour_of(GRACEUI_TEST_NOTICE_GROUND);
constexpr Colour kNoticeAccents[] = {colour_of(GRACEUI_TEST_NOTICE_GOLD), colour_of(GRACEUI_TEST_NOTICE_EMBER),
                                     colour_of(GRACEUI_TEST_NOTICE_ROT)};
constexpr const char* kToneNames[] = {"gold", "ember", "rot"};

int notice_left(const Frame& frame) {
  return static_cast<int>(frame.width) - GRACEUI_TEST_NOTICE_MARGIN - GRACEUI_TEST_NOTICE_WIDTH;
}

bool in_notice_column(const Frame& frame, UINT x) {
  return static_cast<int>(x) >= notice_left(frame) && x < frame.width - GRACEUI_TEST_NOTICE_MARGIN;
}

struct NoticeBox {
  UINT top = 0;
  UINT bottom = 0;
  int tone = 0;  // GRACEUI_TONE_*: which accent
  bool ground = false;
  int ink = 0;  // ink.hi pixels of its text
};

// The notice boxes on a frame, top to bottom: runs of an accent's colour down the accent's column.
std::vector<NoticeBox> notice_boxes(const Frame& frame) {
  std::vector<NoticeBox> boxes;
  const int left = notice_left(frame);
  if (left < 0) {
    return boxes;
  }
  const UINT x = static_cast<UINT>(left) + 1;
  int open = -1;
  UINT top = 0;
  for (UINT y = GRACEUI_TEST_NOTICE_MARGIN; y <= frame.height; ++y) {
    int tone = -1;
    for (int i = 0; y < frame.height && i < 3 && tone < 0; ++i) {
      tone = close_to(frame.at(x, y), kNoticeAccents[i], 3) ? i : -1;
    }
    if (tone == open) {
      continue;
    }
    if (open >= 0) {
      NoticeBox box;
      box.top = top;
      box.bottom = y;
      box.tone = open;
      box.ground = close_to(frame.at(static_cast<UINT>(left) + 20, top + 2), kNoticeGround, 3);
      for (UINT row = top + 8; row + 8 < y; ++row) {
        for (UINT column = static_cast<UINT>(left) + 11; column + 8 < frame.width - GRACEUI_TEST_NOTICE_MARGIN;
             ++column) {
          const std::uint32_t pixel = frame.at(column, row);
          box.ink += channel(pixel, 0) >= 200 && channel(pixel, 8) >= 190 && channel(pixel, 16) >= 170 ? 1 : 0;
        }
      }
      boxes.push_back(box);
    }
    open = tone;
    top = y;
  }
  return boxes;
}

std::string boxes_text(const std::vector<NoticeBox>& boxes) {
  std::string text = std::to_string(boxes.size()) + (boxes.size() == 1 ? " notice drawn" : " notices drawn");
  for (const NoticeBox& box : boxes) {
    char one[96];
    std::snprintf(one, sizeof one, "%s %s, rows %u to %u, %s, %d pixels of ink", text.back() == 'n' ? ":" : ";",
                  kToneNames[box.tone], box.top, box.bottom, box.ground ? "on ground.2" : "NOT ON GROUND.2", box.ink);
    text += one;
  }
  return text;
}

// The notices drawn are `tones`, top to bottom, each a whole box with its text; and outside the notices' column every
// pixel is the clear colour, but for the test panel's if `panel` (checked by panel_drawn).
bool notices_drawn(const Frame& frame, Colour clear, const std::vector<int>& tones, bool panel, std::string& why) {
  const std::vector<NoticeBox> boxes = notice_boxes(frame);
  why = boxes_text(boxes);
  bool ok = boxes.size() == tones.size();
  for (std::size_t i = 0; ok && i < boxes.size(); ++i) {
    ok = boxes[i].tone == tones[i] && boxes[i].ground && boxes[i].ink >= 20;
  }
  const std::uint32_t want = packed(clear);
  for (UINT y = 0; ok && y < frame.height; ++y) {
    for (UINT x = 0; ok && x < frame.width; ++x) {
      if (!in_notice_column(frame, x) && !(panel && in_panel(x, y)) && frame.at(x, y) != want) {
        char text[120];
        std::snprintf(text, sizeof text, "; pixel (%u,%u) outside the notices is %s", x, y,
                      describe(frame.at(x, y)).c_str());
        why += text;
        ok = false;
      }
    }
  }
  return ok;
}

// The test panel is there, and nothing else: every pixel outside its rectangle is the clear colour (but in the notices'
// column, if `notices` allows them); inside it, the panel's colour fills most of it and the text's white ink is where
// the text is.
bool panel_drawn(const Frame& frame, Colour clear, std::string& why, bool notices = false) {
  const std::uint32_t want = packed(clear);
  int panel_pixels = 0;
  int ink_pixels = 0;
  int other_pixels = 0;
  for (UINT y = 0; y < frame.height; ++y) {
    for (UINT x = 0; x < frame.width; ++x) {
      const std::uint32_t pixel = frame.at(x, y);
      if (notices && in_notice_column(frame, x)) {
        continue;
      }
      if (!in_panel(x, y)) {
        if (pixel != want) {
          char text[140];
          std::snprintf(text, sizeof text, "pixel (%u,%u) outside the panel is %s, not the clear colour %s", x, y,
                        describe(pixel).c_str(), describe(want).c_str());
          why = text;
          return false;
        }
        continue;
      }
      if (close_to(pixel, kPanel, 2)) {
        ++panel_pixels;
      } else if (channel(pixel, 0) >= 200 && channel(pixel, 8) >= 200 && channel(pixel, 16) >= 200) {
        ++ink_pixels;
      } else {
        ++other_pixels;
      }
    }
  }
  const int area = (GRACEUI_TEST_PANEL_X1 - GRACEUI_TEST_PANEL_X0) * (GRACEUI_TEST_PANEL_Y1 - GRACEUI_TEST_PANEL_Y0);
  char text[200];
  std::snprintf(text, sizeof text, "%d of %d panel pixels in its colour, %d of white ink, %d others; outside it the "
                "clear colour",
                panel_pixels, area, ink_pixels, other_pixels);
  why = text;
  return panel_pixels >= area * 8 / 10 && ink_pixels >= 20;
}

// ---- The game's part: a window, a device, a queue (two in the two-queues scenario) and a swap chain.

// What reached the game's window procedure: the input half keeps some messages from it (D125).
struct Seen {
  int key_down[256];
  int key_up[256];
  int chars;
  int ime;
  int mouse;
  int kill_focus;
};
Seen g_seen{};

void count(UINT message, WPARAM wparam) {
  switch (message) {
    case WM_KEYDOWN:
    case WM_SYSKEYDOWN: ++g_seen.key_down[wparam & 0xFF]; break;
    case WM_KEYUP:
    case WM_SYSKEYUP: ++g_seen.key_up[wparam & 0xFF]; break;
    case WM_CHAR:
    case WM_UNICHAR:
    case WM_IME_CHAR: ++g_seen.chars; break;
    case WM_IME_STARTCOMPOSITION:
    case WM_IME_COMPOSITION:
    case WM_IME_ENDCOMPOSITION: ++g_seen.ime; break;
    case WM_MOUSEMOVE:
    case WM_LBUTTONDOWN:
    case WM_LBUTTONUP:
    case WM_MOUSEWHEEL: ++g_seen.mouse; break;
    case WM_KILLFOCUS: ++g_seen.kill_focus; break;
    default: break;
  }
}

LRESULT CALLBACK window_procedure(HWND window, UINT message, WPARAM wparam, LPARAM lparam) {
  count(message, wparam);
  return DefWindowProcW(window, message, wparam, lparam);
}

LRESULT CALLBACK window_procedure_ansi(HWND window, UINT message, WPARAM wparam, LPARAM lparam) {
  count(message, wparam);
  return DefWindowProcA(window, message, wparam, lparam);
}

bool g_ansi = false;  // the input-ansi scenario: the game's window and message loop are ANSI
bool g_keep_settings = false;  // the settings-read scenarios: GraceUI starts with what an earlier session kept (D179)

// GraceUI's settings file beside `dll`: user\settings.json in its folder (D84, D179).
std::wstring settings_file_of(const std::wstring& dll) {
  const std::size_t slash = dll.find_last_of(L"\\/");
  return (slash == std::wstring::npos ? std::wstring() : dll.substr(0, slash + 1)) + L"user\\settings.json";
}

// The windows' remembered places beside it: user\windows.toml (G46, proposal 0019 §6).
std::wstring windows_file_of(const std::wstring& dll) {
  const std::size_t slash = dll.find_last_of(L"\\/");
  return (slash == std::wstring::npos ? std::wstring() : dll.substr(0, slash + 1)) + L"user\\windows.toml";
}

void pump_messages() {
  MSG message;
  if (g_ansi) {
    while (PeekMessageA(&message, nullptr, 0, 0, PM_REMOVE)) {
      TranslateMessage(&message);
      DispatchMessageA(&message);
    }
    return;
  }
  while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
    TranslateMessage(&message);
    DispatchMessageW(&message);
  }
}

enum class PresentWith { present, present1 };

class Game {
 public:
  // `width` by `height`: the window's client area and the swap chain's buffers (640 by 360 unless a scenario asks).
  explicit Game(bool second_queue, UINT width = 640, UINT height = 360) : width_(width), height_(height) {
    create_window(0);
    start_graphics(second_queue);
  }

  // The window alone, as the real game has it for seconds before its device (D457): start_graphics() makes the rest.
  struct WindowFirst {};
  explicit Game(WindowFirst, UINT width = 640, UINT height = 360) : width_(width), height_(height) { create_window(0); }

  void start_graphics(bool second_queue, bool with_swap_chain = true) {
    require(CreateDXGIFactory2(0, IID_PPV_ARGS(&factory_)), "CreateDXGIFactory2");
    require(D3D12CreateDevice(nullptr, D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&device_)), "D3D12CreateDevice");
    D3D12_COMMAND_QUEUE_DESC queue_desc{};
    queue_desc.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
    require(device_->CreateCommandQueue(&queue_desc, IID_PPV_ARGS(&queue_)), "CreateCommandQueue");
    if (layers::on) {
      layers::stand_in(factory_, device_, queue_);
    }
    create_objects(second_queue);
    if (with_swap_chain) {
      create_swap_chain();
    }
  }

  // A second window, with a swap chain of its own on `shared`'s device and queue.
  explicit Game(Game& shared)
      : factory_(shared.factory_), device_(shared.device_), queue_(shared.queue_), width_(640), height_(360) {
    factory_->AddRef();
    device_->AddRef();
    queue_->AddRef();
    create_window(660);
    create_objects(false);
    create_swap_chain();
  }

  Game(const Game&) = delete;
  Game& operator=(const Game&) = delete;

  void create_window(int x) {
    RECT rect{0, 0, static_cast<LONG>(width_), static_cast<LONG>(height_)};
    AdjustWindowRect(&rect, WS_OVERLAPPEDWINDOW, FALSE);
    if (g_ansi) {
      WNDCLASSEXA window_class{};
      window_class.cbSize = sizeof window_class;
      window_class.lpfnWndProc = &window_procedure_ansi;
      window_class.hInstance = GetModuleHandleW(nullptr);
      window_class.lpszClassName = "GraceHarnessAnsi";
      RegisterClassExA(&window_class);
      window_ = CreateWindowExA(0, "GraceHarnessAnsi", "GraceUI harness", WS_OVERLAPPEDWINDOW | WS_VISIBLE, x, 0,
                                rect.right - rect.left, rect.bottom - rect.top, nullptr, nullptr,
                                window_class.hInstance, nullptr);
    } else {
      WNDCLASSEXW window_class{};
      window_class.cbSize = sizeof window_class;
      window_class.lpfnWndProc = &window_procedure;
      window_class.hInstance = GetModuleHandleW(nullptr);
      window_class.lpszClassName = L"GraceHarness";
      RegisterClassExW(&window_class);
      window_ = CreateWindowExW(0, L"GraceHarness", L"GraceUI harness", WS_OVERLAPPEDWINDOW | WS_VISIBLE, x, 0,
                                rect.right - rect.left, rect.bottom - rect.top, nullptr, nullptr,
                                window_class.hInstance, nullptr);
    }
    if (window_ == nullptr) {
      fatal("no window");
    }
    pump_messages();
  }

  void create_objects(bool second_queue) {
    D3D12_COMMAND_QUEUE_DESC queue_desc{};
    queue_desc.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
    if (second_queue) {
      require(device_->CreateCommandQueue(&queue_desc, IID_PPV_ARGS(&second_queue_)), "a second direct queue");
      require(device_->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&second_allocator_)),
              "CreateCommandAllocator");
      require(device_->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, second_allocator_, nullptr,
                                         IID_PPV_ARGS(&second_list_)),
              "CreateCommandList");
      require(second_list_->Close(), "Close");
      require(device_->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&second_fence_)), "CreateFence");
    }
    D3D12_DESCRIPTOR_HEAP_DESC heap_desc{};
    heap_desc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
    heap_desc.NumDescriptors = DXGI_MAX_SWAP_CHAIN_BUFFERS;
    require(device_->CreateDescriptorHeap(&heap_desc, IID_PPV_ARGS(&rtv_heap_)), "CreateDescriptorHeap");
    rtv_increment_ = device_->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
    for (auto& allocator : allocators_) {
      require(device_->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&allocator)),
              "CreateCommandAllocator");
    }
    require(device_->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&readback_allocator_)),
            "CreateCommandAllocator");
    require(device_->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, allocators_[0], nullptr,
                                       IID_PPV_ARGS(&list_)),
            "CreateCommandList");
    require(list_->Close(), "Close");
    require(device_->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence_)), "CreateFence");
    event_ = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    D3D12_HEAP_PROPERTIES readback_heap{};
    readback_heap.Type = D3D12_HEAP_TYPE_READBACK;
    D3D12_RESOURCE_DESC readback_desc{};
    readback_desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    readback_desc.Width = kReadbackBytes;
    readback_desc.Height = 1;
    readback_desc.DepthOrArraySize = 1;
    readback_desc.MipLevels = 1;
    readback_desc.SampleDesc.Count = 1;
    readback_desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    require(device_->CreateCommittedResource(&readback_heap, D3D12_HEAP_FLAG_NONE, &readback_desc,
                                             D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&readback_)),
            "the readback buffer");
  }

  // Flip-sequential, so that a presented buffer keeps its content for the copy that reads it back.
  void create_swap_chain() {
    DXGI_SWAP_CHAIN_DESC1 desc{};
    desc.Width = width_;
    desc.Height = height_;
    desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    desc.SampleDesc.Count = 1;
    desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    desc.BufferCount = 2;
    desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
    IDXGISwapChain1* chain1 = nullptr;
    require(factory_->CreateSwapChainForHwnd(queue_, window_, &desc, nullptr, nullptr, &chain1),
            "CreateSwapChainForHwnd");
    require(chain1->QueryInterface(IID_PPV_ARGS(&swap_chain_)), "IDXGISwapChain3");
    chain1->Release();
    acquire_buffers();
  }

  // Everything the game holds on its swap chain, let go: as a game does before it releases it.
  void destroy_swap_chain() {
    wait_idle();
    release_buffers();
    release(swap_chain_);
  }

  void acquire_buffers() {
    DXGI_SWAP_CHAIN_DESC1 desc{};
    require(swap_chain_->GetDesc1(&desc), "GetDesc1");
    width_ = desc.Width;
    height_ = desc.Height;
    buffer_count_ = desc.BufferCount;
    for (UINT i = 0; i < buffer_count_; ++i) {
      require(swap_chain_->GetBuffer(i, IID_PPV_ARGS(&buffers_[i])), "GetBuffer");
      D3D12_CPU_DESCRIPTOR_HANDLE rtv = rtv_heap_->GetCPUDescriptorHandleForHeapStart();
      rtv.ptr += static_cast<SIZE_T>(i) * rtv_increment_;
      device_->CreateRenderTargetView(buffers_[i], nullptr, rtv);
      buffer_fences_[i] = 0;
    }
  }

  void release_buffers() {
    for (auto& buffer : buffers_) {
      release(buffer);
    }
  }

  // The references each buffer has, less the game's own one.
  std::vector<ULONG> buffer_references() const {
    std::vector<ULONG> counts;
    for (UINT i = 0; i < buffer_count_; ++i) {
      counts.push_back(references(buffers_[i]) - 1);
    }
    return counts;
  }

  void wait_for(ID3D12Fence* fence, UINT64 value) {
    if (fence->GetCompletedValue() < value) {
      require(fence->SetEventOnCompletion(value, event_), "SetEventOnCompletion");
      if (WaitForSingleObject(event_, 10000) != WAIT_OBJECT_0) {
        fatal("the GPU did not finish within 10 s");
      }
    }
  }

  void wait_idle() {
    require(queue_->Signal(fence_, ++fence_value_), "Signal");
    wait_for(fence_, fence_value_);
  }

  // One frame of the game's: clear the current back buffer (and `patch`, if given, to its own colour), then present it.
  // Answers the presented buffer's index.
  UINT frame(Colour clear, PresentWith with, const Patch* patch = nullptr) {
    if (recentre_) {
      POINT centre{static_cast<LONG>(width_ / 2), static_cast<LONG>(height_ / 2)};
      ClientToScreen(window_, &centre);
      SetCursorPos(centre.x, centre.y);
    }
    const UINT index = swap_chain_->GetCurrentBackBufferIndex();
    wait_for(fence_, buffer_fences_[index]);
    require(allocators_[index]->Reset(), "Reset");
    require(list_->Reset(allocators_[index], nullptr), "Reset");
    transition(buffers_[index], D3D12_RESOURCE_STATE_PRESENT, D3D12_RESOURCE_STATE_RENDER_TARGET);
    D3D12_CPU_DESCRIPTOR_HANDLE rtv = rtv_heap_->GetCPUDescriptorHandleForHeapStart();
    rtv.ptr += static_cast<SIZE_T>(index) * rtv_increment_;
    const float colour[4] = {clear.r / 255.0f, clear.g / 255.0f, clear.b / 255.0f, 1.0f};
    list_->ClearRenderTargetView(rtv, colour, 0, nullptr);
    std::memcpy(layers::scene, colour, sizeof colour);
    if (patch != nullptr) {
      const float second[4] = {patch->colour.r / 255.0f, patch->colour.g / 255.0f, patch->colour.b / 255.0f, 1.0f};
      list_->ClearRenderTargetView(rtv, second, 1, &patch->rect);
    }
    transition(buffers_[index], D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_PRESENT);
    require(list_->Close(), "Close");
    ID3D12CommandList* lists[] = {list_};
    queue_->ExecuteCommandLists(1, lists);
    if (second_queue_ != nullptr) {
      // The two-queues scenario: a second direct queue executes too, every frame (an empty list).
      wait_for(second_fence_, second_fence_value_);
      require(second_allocator_->Reset(), "Reset");
      require(second_list_->Reset(second_allocator_, nullptr), "Reset");
      require(second_list_->Close(), "Close");
      ID3D12CommandList* second[] = {second_list_};
      second_queue_->ExecuteCommandLists(1, second);
      require(second_queue_->Signal(second_fence_, ++second_fence_value_), "Signal");
    }
    if (with == PresentWith::present) {
      require(swap_chain_->Present(0, 0), "Present");
    } else {
      DXGI_PRESENT_PARAMETERS parameters{};
      require(swap_chain_->Present1(0, 0, &parameters), "Present1");
    }
    require(queue_->Signal(fence_, ++fence_value_), "Signal");
    buffer_fences_[index] = fence_value_;
    pump_messages();
    return index;
  }

  // The presented buffer `index`, copied back once the GPU is done with everything before it on the present queue,
  // GraceUI's drawing included. Beside a frame generator (layers.h): the buffer shown `back` Presents before the last.
  Frame read_back(UINT index, UINT back = 0) {
    wait_idle();
    ID3D12Resource* const read = layers::latest != nullptr ? layers::latest->frame(back) : buffers_[index];
    D3D12_RESOURCE_DESC desc = read->GetDesc();
    D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint{};
    UINT64 bytes = 0;
    device_->GetCopyableFootprints(&desc, 0, 1, 0, &footprint, nullptr, nullptr, &bytes);
    if (bytes > kReadbackBytes) {
      fatal("a frame larger than the readback buffer");
    }
    require(readback_allocator_->Reset(), "Reset");
    require(list_->Reset(readback_allocator_, nullptr), "Reset");
    transition(read, D3D12_RESOURCE_STATE_PRESENT, D3D12_RESOURCE_STATE_COPY_SOURCE);
    D3D12_TEXTURE_COPY_LOCATION target{};
    target.pResource = readback_;
    target.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    target.PlacedFootprint = footprint;
    D3D12_TEXTURE_COPY_LOCATION source{};
    source.pResource = read;
    source.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    source.SubresourceIndex = 0;
    list_->CopyTextureRegion(&target, 0, 0, 0, &source, nullptr);
    transition(read, D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_PRESENT);
    require(list_->Close(), "Close");
    ID3D12CommandList* lists[] = {list_};
    queue_->ExecuteCommandLists(1, lists);
    wait_idle();
    Frame frame;
    frame.width = static_cast<UINT>(desc.Width);
    frame.height = desc.Height;
    const bool wide = desc.Format == DXGI_FORMAT_R16G16B16A16_FLOAT;  // D321's scenario
    if (wide) {
      frame.halves.resize(static_cast<std::size_t>(frame.width) * frame.height * 4);
    } else {
      frame.pixels.resize(static_cast<std::size_t>(frame.width) * frame.height);
    }
    void* mapped = nullptr;
    const D3D12_RANGE everything{0, static_cast<SIZE_T>(bytes)};
    require(readback_->Map(0, &everything, &mapped), "Map");
    const unsigned char* rows = static_cast<const unsigned char*>(mapped) + footprint.Offset;
    for (UINT y = 0; y < frame.height; ++y) {
      const unsigned char* row = rows + static_cast<std::size_t>(y) * footprint.Footprint.RowPitch;
      if (wide) {
        std::memcpy(&frame.halves[static_cast<std::size_t>(y) * frame.width * 4], row, frame.width * 8u);
      } else {
        std::memcpy(&frame.pixels[static_cast<std::size_t>(y) * frame.width], row, frame.width * 4u);
      }
    }
    const D3D12_RANGE nothing{0, 0};
    readback_->Unmap(0, &nothing);
    return frame;
  }

  Frame frame_and_read(Colour clear, PresentWith with) { return read_back(frame(clear, with)); }

  HRESULT resize(UINT width, UINT height) {
    wait_idle();
    release_buffers();
    const HRESULT result = swap_chain_->ResizeBuffers(0, width, height, DXGI_FORMAT_UNKNOWN, 0);
    acquire_buffers();
    return result;
  }

  // ResizeBuffers to a new format, as a game's HDR switch does (D321).
  HRESULT reformat(DXGI_FORMAT format) {
    wait_idle();
    release_buffers();
    const HRESULT result = swap_chain_->ResizeBuffers(0, width_, height_, format, 0);
    acquire_buffers();
    return result;
  }

  // The game's word on how its buffers are encoded (G51).
  HRESULT name_space(DXGI_COLOR_SPACE_TYPE space) { return swap_chain_->SetColorSpace1(space); }

  HRESULT resize1(UINT count, UINT width, UINT height) {
    wait_idle();
    release_buffers();
    UINT node_masks[DXGI_MAX_SWAP_CHAIN_BUFFERS];
    IUnknown* queues[DXGI_MAX_SWAP_CHAIN_BUFFERS];
    for (UINT i = 0; i < DXGI_MAX_SWAP_CHAIN_BUFFERS; ++i) {
      node_masks[i] = 1;
      queues[i] = queue_;
    }
    const HRESULT result =
        swap_chain_->ResizeBuffers1(count, width, height, DXGI_FORMAT_UNKNOWN, 0, node_masks, queues);
    acquire_buffers();
    return result;
  }

  UINT width() const { return width_; }
  UINT height() const { return height_; }
  HWND window() const { return window_; }

  // A game that turns its camera by the mouse (D232's case): it reads the mouse as raw input, and puts the cursor back
  // at its window's centre before every frame, whatever holds input.
  void recentre() {
    read_raw_mouse(true);
    recentre_ = true;
  }

  // The mouse read as raw input, or no longer.
  void read_raw_mouse(bool on) {
    RAWINPUTDEVICE mouse{};
    mouse.usUsagePage = 0x01;  // generic desktop
    mouse.usUsage = 0x02;      // mouse
    mouse.hwndTarget = on ? window_ : nullptr;
    mouse.dwFlags = on ? 0 : RIDEV_REMOVE;
    if (!RegisterRawInputDevices(&mouse, 1, sizeof mouse)) {
      fatal("RegisterRawInputDevices for the mouse");
    }
  }
  ID3D12Device* device() const { return device_; }
  IDXGISwapChain3* swap_chain() const { return swap_chain_; }

 private:
  static constexpr UINT64 kReadbackBytes = 1920ull * 1088 * 8;  // a 1920 x 1080 frame of 8-byte pixels, rows aligned

  void transition(ID3D12Resource* resource, D3D12_RESOURCE_STATES before, D3D12_RESOURCE_STATES after) {
    D3D12_RESOURCE_BARRIER barrier{};
    barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Transition.pResource = resource;
    barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    barrier.Transition.StateBefore = before;
    barrier.Transition.StateAfter = after;
    list_->ResourceBarrier(1, &barrier);
  }

  HWND window_ = nullptr;
  bool recentre_ = false;
  IDXGIFactory4* factory_ = nullptr;
  ID3D12Device* device_ = nullptr;
  ID3D12CommandQueue* queue_ = nullptr;
  ID3D12CommandQueue* second_queue_ = nullptr;
  ID3D12CommandAllocator* second_allocator_ = nullptr;
  ID3D12GraphicsCommandList* second_list_ = nullptr;
  ID3D12Fence* second_fence_ = nullptr;
  UINT64 second_fence_value_ = 0;
  IDXGISwapChain3* swap_chain_ = nullptr;
  ID3D12DescriptorHeap* rtv_heap_ = nullptr;
  UINT rtv_increment_ = 0;
  ID3D12Resource* buffers_[DXGI_MAX_SWAP_CHAIN_BUFFERS] = {};
  UINT64 buffer_fences_[DXGI_MAX_SWAP_CHAIN_BUFFERS] = {};
  ID3D12CommandAllocator* allocators_[DXGI_MAX_SWAP_CHAIN_BUFFERS] = {};
  ID3D12CommandAllocator* readback_allocator_ = nullptr;
  ID3D12GraphicsCommandList* list_ = nullptr;
  ID3D12Fence* fence_ = nullptr;
  UINT64 fence_value_ = 0;
  HANDLE event_ = nullptr;
  ID3D12Resource* readback_ = nullptr;
  UINT width_ = 0;
  UINT height_ = 0;
  UINT buffer_count_ = 0;
};

// ---- graceui.dll, found by name through GetProcAddress, as a mod finds it.

template <class T>
T function_of(HMODULE module, const char* name) {
  const FARPROC found = GetProcAddress(module, name);
  if (found == nullptr) {
    return nullptr;
  }
  // The export's own type, from graceui.h or graceui_test.h (through the one function type every cast may pass).
  return reinterpret_cast<T>(reinterpret_cast<void (*)()>(found));
}

struct GraceUi {
  HMODULE module = nullptr;
  decltype(&GraceUI_Version) version = nullptr;
  decltype(&GraceUI_RequestApi) request_api = nullptr;
  decltype(&GraceUI_Test_SetAntiCheatNames) set_anti_cheat_names = nullptr;
  decltype(&GraceUI_Test_SetSteamModule) set_steam_module = nullptr;
  decltype(&GraceUI_Test_GetNotice) get_notice = nullptr;
  decltype(&GraceUI_Test_ClearNotices) clear_notices = nullptr;
  decltype(&GraceUI_Test_GetConsumer) get_consumer = nullptr;
  decltype(&GraceUI_Test_SetPanel) set_panel = nullptr;
  decltype(&GraceUI_Test_GetState) get_state = nullptr;
  decltype(&GraceUI_Test_ResetCounters) reset_counters = nullptr;
  decltype(&GraceUI_Test_GetFrameCosts) frame_costs = nullptr;
  decltype(&GraceUI_Test_GetMenuFrameCosts) menu_frame_costs = nullptr;  // D338
  decltype(&GraceUI_Test_GetPanelFrameCosts) panel_frame_costs = nullptr;  // D340
  decltype(&GraceUI_Test_GetLogLine) log_line = nullptr;
  decltype(&GraceUI_Test_GetHookName) hook_name = nullptr;
  decltype(&GraceUI_Test_GetHookLead) get_hook_lead = nullptr;
  decltype(&GraceUI_Test_RequestInput) request_input = nullptr;
  decltype(&GraceUI_Test_ReleaseInput) release_input = nullptr;
  decltype(&GraceUI_Test_SetWorld) set_world = nullptr;
  decltype(&GraceUI_Test_SetCaret) set_caret = nullptr;
  decltype(&GraceUI_Test_SetCodePage) set_code_page = nullptr;
  decltype(&GraceUI_Test_Pad) pad = nullptr;
  decltype(&GraceUI_Test_PadState) pad_state = nullptr;
  decltype(&GraceUI_Test_PadRead) pad_read = nullptr;
  decltype(&GraceUI_Test_GetInput) get_input = nullptr;
  decltype(&GraceUI_Test_GetChars) get_chars = nullptr;
  decltype(&GraceUI_Test_GetInputCosts) input_costs = nullptr;
  decltype(&GraceUI_Test_SetFirstRequestDelay) set_first_request_delay = nullptr;
  decltype(&GraceUI_Test_TurnOffRender) turn_off_render = nullptr;
  decltype(&GraceUI_Test_SetAtlasLimit) set_atlas_limit = nullptr;
  decltype(&GraceUI_Test_GetPanelPublished) panel_published = nullptr;
  decltype(&GraceUI_Test_GetMenu) get_menu = nullptr;
  decltype(&GraceUI_Test_GetSetting) get_setting = nullptr;
  decltype(&GraceUI_Test_GetTopic) get_topic = nullptr;
  decltype(&GraceUI_Test_GetMenuBounds) get_menu_bounds = nullptr;
  decltype(&GraceUI_Test_GetDesktop) get_desktop = nullptr;  // G46
  decltype(&GraceUI_Test_GetWindow) get_window = nullptr;
  decltype(&GraceUI_Test_SetAntiCheatRecheck) set_anti_cheat_recheck = nullptr;
  decltype(&GraceUI_Test_RefuseModuleLists) refuse_module_lists = nullptr;
  decltype(&GraceUI_Test_OpenFiles) open_files = nullptr;  // D470
  decltype(&GraceUI_Test_MenuShows) menu_shows = nullptr;
  decltype(&GraceUI_Test_MenuPage) menu_page = nullptr;
  decltype(&GraceUI_Test_InitStep) init_step = nullptr;
  decltype(&GraceUI_Test_GetServer) get_server = nullptr;
  decltype(&GraceUI_Test_GetHeapGuard) get_heap_guard = nullptr;      // D235
  decltype(&GraceUI_Test_HeapGuardProbe) heap_guard_probe = nullptr;
  decltype(&GraceUI_Test_HeapGuardHeld) heap_guard_held = nullptr;  // D473
  decltype(&GraceUI_Test_GetPairingCode) get_pairing_code = nullptr;
  decltype(&GraceUI_Test_SetNetworkAddresses) set_network_addresses = nullptr;

  bool load(const std::wstring& path) {
    if (!g_keep_settings) {  // every scenario starts from GraceUI's defaults, unless it reads what another kept (D179)
      DeleteFileW(settings_file_of(path).c_str());
      DeleteFileW(windows_file_of(path).c_str());  // and with no window's place remembered (G46)
    }
    module = LoadLibraryW(path.c_str());
    return module != nullptr && bind();
  }

  // A copy that something else loaded (a mod, through graceui-sys).
  bool attach(HMODULE loaded) {
    module = loaded;
    return module != nullptr && bind();
  }

  bool bind() {
    version = function_of<decltype(version)>(module, "GraceUI_Version");
    request_api = function_of<decltype(request_api)>(module, "GraceUI_RequestApi");
    set_panel = function_of<decltype(set_panel)>(module, "GraceUI_Test_SetPanel");
    get_state = function_of<decltype(get_state)>(module, "GraceUI_Test_GetState");
    reset_counters = function_of<decltype(reset_counters)>(module, "GraceUI_Test_ResetCounters");
    frame_costs = function_of<decltype(frame_costs)>(module, "GraceUI_Test_GetFrameCosts");
    menu_frame_costs = function_of<decltype(menu_frame_costs)>(module, "GraceUI_Test_GetMenuFrameCosts");
    panel_frame_costs = function_of<decltype(panel_frame_costs)>(module, "GraceUI_Test_GetPanelFrameCosts");
    log_line = function_of<decltype(log_line)>(module, "GraceUI_Test_GetLogLine");
    hook_name = function_of<decltype(hook_name)>(module, "GraceUI_Test_GetHookName");
    get_hook_lead = function_of<decltype(get_hook_lead)>(module, "GraceUI_Test_GetHookLead");
    request_input = function_of<decltype(request_input)>(module, "GraceUI_Test_RequestInput");
    release_input = function_of<decltype(release_input)>(module, "GraceUI_Test_ReleaseInput");
    set_world = function_of<decltype(set_world)>(module, "GraceUI_Test_SetWorld");
    set_caret = function_of<decltype(set_caret)>(module, "GraceUI_Test_SetCaret");
    set_code_page = function_of<decltype(set_code_page)>(module, "GraceUI_Test_SetCodePage");
    pad = function_of<decltype(pad)>(module, "GraceUI_Test_Pad");
    pad_state = function_of<decltype(pad_state)>(module, "GraceUI_Test_PadState");
    pad_read = function_of<decltype(pad_read)>(module, "GraceUI_Test_PadRead");
    get_input = function_of<decltype(get_input)>(module, "GraceUI_Test_GetInput");
    get_chars = function_of<decltype(get_chars)>(module, "GraceUI_Test_GetChars");
    input_costs = function_of<decltype(input_costs)>(module, "GraceUI_Test_GetInputCosts");
    set_anti_cheat_names = function_of<decltype(set_anti_cheat_names)>(module, "GraceUI_Test_SetAntiCheatNames");
    set_steam_module = function_of<decltype(set_steam_module)>(module, "GraceUI_Test_SetSteamModule");
    get_notice = function_of<decltype(get_notice)>(module, "GraceUI_Test_GetNotice");
    clear_notices = function_of<decltype(clear_notices)>(module, "GraceUI_Test_ClearNotices");
    get_consumer = function_of<decltype(get_consumer)>(module, "GraceUI_Test_GetConsumer");
    set_first_request_delay =
        function_of<decltype(set_first_request_delay)>(module, "GraceUI_Test_SetFirstRequestDelay");
    turn_off_render = function_of<decltype(turn_off_render)>(module, "GraceUI_Test_TurnOffRender");
    set_atlas_limit = function_of<decltype(set_atlas_limit)>(module, "GraceUI_Test_SetAtlasLimit");
    panel_published = function_of<decltype(panel_published)>(module, "GraceUI_Test_GetPanelPublished");
    get_menu = function_of<decltype(get_menu)>(module, "GraceUI_Test_GetMenu");
    get_setting = function_of<decltype(get_setting)>(module, "GraceUI_Test_GetSetting");
    get_topic = function_of<decltype(get_topic)>(module, "GraceUI_Test_GetTopic");
    get_menu_bounds = function_of<decltype(get_menu_bounds)>(module, "GraceUI_Test_GetMenuBounds");
    get_desktop = function_of<decltype(get_desktop)>(module, "GraceUI_Test_GetDesktop");
    get_window = function_of<decltype(get_window)>(module, "GraceUI_Test_GetWindow");
    set_anti_cheat_recheck = function_of<decltype(set_anti_cheat_recheck)>(module, "GraceUI_Test_SetAntiCheatRecheck");
    refuse_module_lists = function_of<decltype(refuse_module_lists)>(module, "GraceUI_Test_RefuseModuleLists");
    open_files = function_of<decltype(open_files)>(module, "GraceUI_Test_OpenFiles");
    menu_shows = function_of<decltype(menu_shows)>(module, "GraceUI_Test_MenuShows");
    menu_page = function_of<decltype(menu_page)>(module, "GraceUI_Test_MenuPage");
    init_step = function_of<decltype(init_step)>(module, "GraceUI_Test_InitStep");
    get_server = function_of<decltype(get_server)>(module, "GraceUI_Test_GetServer");
    get_heap_guard = function_of<decltype(get_heap_guard)>(module, "GraceUI_Test_GetHeapGuard");
    heap_guard_probe = function_of<decltype(heap_guard_probe)>(module, "GraceUI_Test_HeapGuardProbe");
    heap_guard_held = function_of<decltype(heap_guard_held)>(module, "GraceUI_Test_HeapGuardHeld");
    get_pairing_code = function_of<decltype(get_pairing_code)>(module, "GraceUI_Test_GetPairingCode");
    set_network_addresses = function_of<decltype(set_network_addresses)>(module, "GraceUI_Test_SetNetworkAddresses");
    return pad_state != nullptr && get_hook_lead != nullptr && get_server != nullptr && get_heap_guard != nullptr && heap_guard_probe != nullptr && heap_guard_held != nullptr && get_pairing_code != nullptr && set_network_addresses != nullptr && get_menu != nullptr && get_setting != nullptr && get_topic != nullptr &&
           refuse_module_lists != nullptr && open_files != nullptr &&
           get_menu_bounds != nullptr && set_anti_cheat_recheck != nullptr && menu_shows != nullptr && menu_page != nullptr &&
           get_desktop != nullptr && get_window != nullptr &&
           init_step != nullptr &&
           panel_published != nullptr && set_first_request_delay != nullptr && turn_off_render != nullptr && set_atlas_limit != nullptr &&
           version != nullptr && request_api != nullptr && set_panel != nullptr && get_state != nullptr &&
           reset_counters != nullptr && frame_costs != nullptr && menu_frame_costs != nullptr &&
           panel_frame_costs != nullptr && log_line != nullptr &&
           hook_name != nullptr &&
           request_input != nullptr && release_input != nullptr && set_world != nullptr && set_caret != nullptr &&
           set_code_page != nullptr && pad != nullptr && pad_read != nullptr && get_input != nullptr && get_chars != nullptr && input_costs != nullptr &&
           set_anti_cheat_names != nullptr && set_steam_module != nullptr && get_notice != nullptr &&
           clear_notices != nullptr &&
           get_consumer != nullptr;
  }

  // ABI 1's table, as a mod asks for it.
  const GraceUiApi1* table() const { return static_cast<const GraceUiApi1*>(request_api(GRACEUI_ABI_MAJOR)); }

  std::vector<GraceUiTestNotice> notices() const {
    std::vector<GraceUiTestNotice> out;
    for (std::uint32_t i = 0;; ++i) {
      GraceUiTestNotice notice{};
      notice.size = sizeof notice;
      if (get_notice(i, &notice) == 0) {
        return out;
      }
      out.push_back(notice);
    }
  }

  std::vector<GraceUiTestConsumer> consumers() const {
    std::vector<GraceUiTestConsumer> out;
    for (std::uint32_t i = 0;; ++i) {
      GraceUiTestConsumer consumer{};
      consumer.size = sizeof consumer;
      if (get_consumer(i, &consumer) == 0) {
        return out;
      }
      out.push_back(consumer);
    }
  }

  // Whether GraceUI's log holds a line that contains `text`.
  bool logged(const char* text) const {
    char line[200];
    for (std::uint32_t i = 0; log_line(i, line, sizeof line) > 0; ++i) {
      if (std::strstr(line, text) != nullptr) {
        return true;
      }
    }
    return false;
  }

  std::size_t times_logged(const char* text) const {
    char line[200];
    std::size_t times = 0;
    for (std::uint32_t i = 0; log_line(i, line, sizeof line) > 0; ++i) {
      times += std::strstr(line, text) != nullptr ? 1 : 0;
    }
    return times;
  }

  GraceUiTestState state() const {
    GraceUiTestState out{};
    out.size = sizeof out;
    if (get_state(&out) == 0) {
      fatal("GraceUI_Test_GetState refused");
    }
    return out;
  }

  GraceUiTestServer server() const {
    GraceUiTestServer out{};
    out.size = sizeof out;
    if (get_server(&out) == 0) {
      fatal("GraceUI_Test_GetServer refused");
    }
    return out;
  }

  GraceUiTestHeapGuard heap_guard() const {
    GraceUiTestHeapGuard out{};
    out.size = sizeof out;
    if (get_heap_guard(&out) == 0) {
      fatal("GraceUI_Test_GetHeapGuard refused");
    }
    return out;
  }

  GraceUiTestDesktop desktop() const {
    GraceUiTestDesktop out{};
    out.size = sizeof out;
    if (get_desktop(&out) == 0) {
      fatal("GraceUI_Test_GetDesktop refused");
    }
    return out;
  }

  GraceUiTestMenu menu() const {
    GraceUiTestMenu out{};
    out.size = sizeof out;
    if (get_menu(&out) == 0) {
      fatal("GraceUI_Test_GetMenu refused");
    }
    return out;
  }

  // A setting of GraceUI's own space, as JSON text, or "" if the menu has not opened yet.
  std::string setting(const char* key) const {
    char text[256];
    return get_setting(key, text, sizeof text) != 0 ? std::string(text) : std::string();
  }

  GraceUiTestInput input() const {
    GraceUiTestInput out{};
    out.size = sizeof out;
    if (get_input(&out) == 0) {
      fatal("GraceUI_Test_GetInput refused");
    }
    return out;
  }

  GraceUiTestAnswer request(std::uint32_t owner, std::uint32_t kind, std::uint32_t wants) const {
    GraceUiTestAnswer answer{};
    if (request_input(owner, kind, wants, &answer) == 0) {
      fatal("GraceUI_Test_RequestInput refused");
    }
    return answer;
  }

  std::vector<std::string> hooks() const {
    std::vector<std::string> names;
    char name[128];
    for (std::uint32_t i = 0; hook_name(i, name, sizeof name) > 0; ++i) {
      names.emplace_back(name);
    }
    return names;
  }

  // Where each installed hook leads now, in the order of hooks() (D240).
  std::vector<GraceUiTestHookLead> leads() const {
    std::vector<GraceUiTestHookLead> out;
    for (std::uint32_t i = 0;; ++i) {
      GraceUiTestHookLead lead{};
      lead.size = sizeof lead;
      if (get_hook_lead(i, &lead) == 0) {
        return out;
      }
      out.push_back(lead);
    }
  }

  // The code the pairing sheet shows (G9), or "" while none shows.
  std::string pairing_code() const {
    char code[16] = {};
    return get_pairing_code(code, sizeof code) > 0 ? std::string(code) : std::string();
  }

  void print_log() const {
    char line[200];
    for (std::uint32_t i = 0; log_line(i, line, sizeof line) > 0; ++i) {
      note("log: %s", line);
    }
  }
};

const char* method_name(std::uint32_t method) {
  switch (method) {
    case GRACEUI_TEST_QUEUE_SWAP_CHAIN: return "the swap chain named it";
    case GRACEUI_TEST_QUEUE_RESIZE1: return "named in ResizeBuffers1";
    case GRACEUI_TEST_QUEUE_PRESENT: return "executed inside the original Present";
    case GRACEUI_TEST_QUEUE_ONLY_DIRECT: return "the device's only direct queue seen executing";
    case GRACEUI_TEST_QUEUE_MADE: return "given to the call that made the swap chain";
    default: return "not found";
  }
}

// D102's published list: the only names a hook of GraceUI's may carry.
constexpr const char* kPublishedHooks[] = {"IDXGISwapChain::Present", "IDXGISwapChain1::Present1",
                                           "IDXGISwapChain::ResizeBuffers", "IDXGISwapChain3::ResizeBuffers1",
                                           "ID3D12CommandQueue::ExecuteCommandLists", "the game's window procedure",
                                           "IDirectInputDevice8::GetDeviceState", "XInputGetState",
                                           "IDXGIFactory::CreateSwapChain", "IDXGIFactory2::CreateSwapChainForHwnd",
                                           "IDXGISwapChain3::SetColorSpace1"};

// Every installed hook is named in D102's list (its name up to " in <DLL>"); answers the list, for the report.
bool hooks_published(const GraceUi& grace, std::string& text) {
  bool ok = true;
  text.clear();
  for (const std::string& name : grace.hooks()) {
    const std::string base = name.substr(0, name.find(" in "));
    bool listed = false;
    for (const char* published : kPublishedHooks) {
      listed = listed || base == published;
    }
    ok = ok && listed;
    text += (text.empty() ? "" : ", ") + name + (listed ? "" : " (NOT PUBLISHED)");
  }
  return ok;
}

// Every installed hook leads now into this copy's own detour, in this copy's module, and nowhere else (D240; invariant
// 16): one hook holder in the process. `text` names any that lead elsewhere, and the jumps each took.
bool hooks_lead_here(const GraceUi& grace, std::string& text) {
  const std::vector<std::string> names = grace.hooks();
  const std::vector<GraceUiTestHookLead> leads = grace.leads();
  const auto self = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(grace.module));
  bool ok = !leads.empty() && leads.size() == names.size();
  std::string jumps;
  std::string elsewhere;
  for (std::size_t i = 0; i < leads.size() && i < names.size(); ++i) {
    const bool here = leads[i].leads_here == 1 && leads[i].module_base == self;
    ok = ok && here;
    jumps += (jumps.empty() ? "" : ",") + std::to_string(leads[i].jumps);
    if (!here) {
      elsewhere += "; " + names[i] + " leads into " + (leads[i].module[0] != '\0' ? leads[i].module : "no module") +
                   (leads[i].module_base == self ? " (this copy, not its detour)" : "");
    }
  }
  text = std::to_string(leads.size()) + " of " + std::to_string(names.size()) + " hooks read, " +
         (ok ? "each leading into this graceui.dll's own detour" : "NOT each leading here") + " (jumps " + jumps +
         ")" + elsewhere;
  return ok;
}

// The hooks this process should hold: the render half's six, GetDeviceState where DirectInput is loaded (one function
// for the keyboard and the mouse under Wine), XInputGetState in each of the `xinput` XInput DLLs loaded before the
// start, and the window procedure's filter; all of them in D102's list, installed in one run.
bool hooks_as_expected(const GraceUi& grace, std::uint32_t xinput, std::string& why) {
  const GraceUiTestState state = grace.state();
  const GraceUiTestInput input = grace.input();
  std::string names;
  const bool published = hooks_published(grace, names);
  char text[900];
  std::snprintf(text, sizeof text,
                "%u hooks in %u install run: the render half's %u, GetDeviceState %u, XInputGetState %u (of %u XInput "
                "DLLs loaded), the window procedure %u; %s: %s; the init's step %u",
                state.hooks_installed, state.hook_install_runs, input.render_hooks, input.dinput_hooks,
                input.xinput_hooks, xinput, input.window_filter, published ? "all in D102's list" : "NOT all in D102's list",
                names.c_str(), grace.init_step());
  std::string lead;
  const bool here = hooks_lead_here(grace, lead);
  why = std::string(text) + "; " + lead;
  return published && here && state.hook_install_runs == 1 && grace.init_step() == 7 && input.render_hooks == 6 &&
         input.dinput_hooks >= 1 &&
         input.dinput_hooks <= 2 && input.xinput_hooks == xinput && input.window_filter == 1 &&
         state.hooks_installed == input.render_hooks + input.dinput_hooks + input.xinput_hooks + input.window_filter +
                                      input.factory_hooks;
}

std::wstring folder_of_this_program() {
  wchar_t path[MAX_PATH];
  const DWORD length = GetModuleFileNameW(nullptr, path, MAX_PATH);
  std::wstring folder(path, length);
  return folder.substr(0, folder.find_last_of(L"\\/") + 1);
}

// Starts graceui.dll's host as a mod would, and waits (presenting) until its hooks are installed; answers ABI 1's table.
const GraceUiApi1* start_host(Game& game, const GraceUi& grace) {
  const GraceUiApi1* table = grace.table();
  if (table == nullptr) {
    grace.print_log();
    fatal("GraceUI_RequestApi(1) answered null: no table");
  }
  for (int i = 0; i < 1500; ++i) {  // 30 s
    const GraceUiTestState state = grace.state();
    if (state.host == GRACEUI_TEST_HOST_HOOKED) {
      return table;
    }
    if (state.host == GRACEUI_TEST_HOST_FAILED || state.host == GRACEUI_TEST_HOST_IDLE_COPY) {
      grace.print_log();
      fatal("the host did not start");
    }
    game.frame(kBaseline, PresentWith::present);
    Sleep(20);
  }
  grace.print_log();
  fatal("the hooks were not installed within 30 s");
}

struct Spread {
  double median_us = 0;
  double p99_us = 0;
};

Spread spread_of(std::vector<std::uint32_t> ns) {
  Spread spread;
  if (!ns.empty()) {
    std::sort(ns.begin(), ns.end());
    spread.median_us = ns[ns.size() / 2] / 1000.0;
    spread.p99_us = ns[std::min(ns.size() - 1, ns.size() * 99 / 100)] / 1000.0;
  }
  return spread;
}

// The detour's cost per frame: its whole time, the part inside the runtime's ExecuteCommandLists and Signal on
// GraceUI's own submission, and the rest, GraceUI's own work (Dear ImGui's frame, the recording, the bookkeeping).
struct Costs {
  std::uint32_t count = 0;
  Spread total;
  Spread submit;
  Spread own;
};

// How many frames since the counters' reset drew the menu (D338), as the spike's observer reads them.
std::uint32_t menu_frames(const GraceUi& grace) {
  std::vector<GraceUiTestFrameCost> samples(4096);
  return grace.menu_frame_costs(samples.data(), static_cast<std::uint32_t>(samples.size()));
}

// How many frames since the counters' reset drew a mod's panel with the menu not drawn (D340), as the observer reads.
std::uint32_t panel_cost_frames(const GraceUi& grace) {
  std::vector<GraceUiTestFrameCost> samples(4096);
  return grace.panel_frame_costs(samples.data(), static_cast<std::uint32_t>(samples.size()));
}

Costs frame_costs(const GraceUi& grace) {
  std::vector<GraceUiTestFrameCost> samples(4096);
  samples.resize(grace.frame_costs(samples.data(), static_cast<std::uint32_t>(samples.size())));
  std::vector<std::uint32_t> total;
  std::vector<std::uint32_t> submit;
  std::vector<std::uint32_t> own;
  for (const GraceUiTestFrameCost& sample : samples) {
    total.push_back(sample.total_ns);
    submit.push_back(sample.submit_ns);
    own.push_back(sample.total_ns > sample.submit_ns ? sample.total_ns - sample.submit_ns : 0);
  }
  Costs costs;
  costs.count = static_cast<std::uint32_t>(samples.size());
  costs.total = spread_of(total);
  costs.submit = spread_of(submit);
  costs.own = spread_of(own);
  return costs;
}

// ---- Frame-cost windows (D154). A frame's cost is wall time: under Wine no clock measures the present thread's own
// time per frame (QueryThreadCycleTime fails, GetThreadTimes counts in 10 ms ticks, and the kernel's per-thread
// schedstat updates its runtime a tick late and cannot see a virtual machine's stolen time). Interference, from other
// processes or from the host, can only lengthen a frame's wall time, never shorten it: so a budget is held against the
// least p99 of up to five windows (three before D154's amendment) of the same frames, each as long as the one window
// was. A cost of GraceUI's own shows in every window, a busy spell of the machine's in one; the budget and the
// percentile are unchanged, every window's figures are printed, and what a window must do besides (frames drawn, no
// allocation) holds in every one. A window after one over its budget waits first, up to 20 s, for a calm half second of
// the machine's (D293): a spell longer than five windows no longer fails a check whose medians are as ever, and a cost of
// GraceUI's own still shows in every window, calm or not.
constexpr int kCostWindows = 5;  // D154 as amended after 0.2.74: five (EST)
constexpr DWORD kCalmWaitMs = 20000;
constexpr double kCalmCores = 0.75;  // the other processes' work, in cores, below which a half second is calm

std::uint64_t ticks_of(const FILETIME& t) { return (std::uint64_t{t.dwHighDateTime} << 32) | t.dwLowDateTime; }

// The other processes' work over `ms`, in cores: every core's time less its idle (GetSystemTimes' kernel time holds the
// idle time), less this process's own (the game, GraceUI and Mesa's render threads); negative if the clocks disagree.
double others_busy(DWORD ms) {
  FILETIME idle0{}, kernel0{}, user0{}, idle1{}, kernel1{}, user1{};
  FILETIME made{}, ended{}, own_kernel0{}, own_user0{}, own_kernel1{}, own_user1{};
  if (GetSystemTimes(&idle0, &kernel0, &user0) == 0 ||
      GetProcessTimes(GetCurrentProcess(), &made, &ended, &own_kernel0, &own_user0) == 0) {
    return 0.0;  // no clock: never wait
  }
  Sleep(ms);
  if (GetSystemTimes(&idle1, &kernel1, &user1) == 0 ||
      GetProcessTimes(GetCurrentProcess(), &made, &ended, &own_kernel1, &own_user1) == 0) {
    return 0.0;
  }
  const double all = static_cast<double>((ticks_of(kernel1) - ticks_of(kernel0)) + (ticks_of(user1) - ticks_of(user0)) -
                                         (ticks_of(idle1) - ticks_of(idle0)));
  const double own = static_cast<double>((ticks_of(own_kernel1) - ticks_of(own_kernel0)) +
                                         (ticks_of(own_user1) - ticks_of(own_user0)));
  return (all - own) / (static_cast<double>(ms) * 10000.0);  // FILETIME counts 100 ns
}

// Waits for a calm half second, at most kCalmWaitMs; answers the milliseconds waited.
DWORD wait_for_calm() {
  const DWORD start = GetTickCount();
  while (GetTickCount() - start < kCalmWaitMs && others_busy(500) >= kCalmCores) {
  }
  return GetTickCount() - start;
}

struct CostWindow {
  Costs costs;
  GraceUiTestState before{};
  GraceUiTestState after{};
  DWORD waited_ms = 0;  // for a calm spell before it (D293)
};

struct CostWindows {
  std::vector<CostWindow> runs;

  const CostWindow& best() const {
    return *std::min_element(runs.begin(), runs.end(), [](const CostWindow& a, const CostWindow& b) {
      return a.costs.own.p99_us < b.costs.own.p99_us;
    });
  }
  // Allocations and frees on the present thread, in all of them.
  std::uint64_t allocations() const {
    std::uint64_t total = 0;
    for (const CostWindow& run : runs) {
      total += run.after.allocations + run.after.frees;
    }
    return total;
  }
  template <class Each>
  bool every(Each&& each) const {
    return std::all_of(runs.begin(), runs.end(), each);
  }
  // Each window's own work, median / p99 in us.
  std::string text() const {
    std::string out;
    char part[64];
    for (const CostWindow& run : runs) {
      std::snprintf(part, sizeof part, "%s%.1f / %.1f", out.empty() ? "" : ", ", run.costs.own.median_us,
                    run.costs.own.p99_us);
      out += part;
      if (run.waited_ms > 0) {
        std::snprintf(part, sizeof part, " (after %.1f s for calm)", static_cast<double>(run.waited_ms) / 1000.0);
        out += part;
      }
    }
    return out;
  }
};

// Runs `run` (one window's frames) with the counters reset before it, until a window's own work is within
// `budget_us` at p99, at most kCostWindows times.
template <class Run>
CostWindows cost_windows(const GraceUi& grace, double budget_us, Run&& run) {
  CostWindows windows;
  for (int i = 0; i < kCostWindows; ++i) {
    CostWindow window;
    if (i > 0) {
      window.waited_ms = wait_for_calm();  // the window before was over its budget: a calm spell first (D293)
    }
    grace.reset_counters();
    window.before = grace.state();
    run();
    window.after = grace.state();
    window.costs = frame_costs(grace);
    windows.runs.push_back(window);
    if (window.costs.own.p99_us <= budget_us) {
      break;
    }
  }
  return windows;
}

std::string counts_text(const std::vector<ULONG>& counts) {
  std::string text;
  for (const ULONG count : counts) {
    text += (text.empty() ? "" : ",") + std::to_string(count);
  }
  return text;
}

// ---- The main scenario: one direct queue, as most games have.

void run_main(const std::wstring& dll) {
  Game game(false);
  std::string why;

  // The harness itself, before GraceUI: its frames read back as their clear colour.
  bool ok = untouched(game.frame_and_read(kBaseline, PresentWith::present), kBaseline, why);
  check(ok, "harness", "before GraceUI is loaded, %s", why.c_str());
  const std::vector<ULONG> references_before = game.buffer_references();

  GraceUi grace;
  if (!grace.load(dll)) {
    fatal("graceui.dll did not load, or lacks the test exports (build it with -DGRACEUI_TEST_EXPORTS=ON)");
  }
  const std::uint32_t version = grace.version();
  check(version == kBuildVersion, "version",
        "GraceUI_Version answers %u.%u.%u", GRACEUI_VERSION_MAJOR(version), GRACEUI_VERSION_MINOR(version),
        GRACEUI_VERSION_PATCH(version));

  const GraceUiApi1* table = start_host(game, grace);
  GraceUiTestState state = grace.state();
  std::string hooks_why;
  ok = hooks_as_expected(grace, 0, hooks_why);
  const std::uint32_t hooks = state.hooks_installed;
  check(ok && state.init_threads_started == 1 && table->size == sizeof(GraceUiApi1) &&
            table->abi_minor == GRACEUI_ABI1_MINOR && table->graceui_version == version && state.notice_only == 0 &&
            state.anti_cheat == GRACEUI_TEST_ANTI_CHEAT_NONE,
        "start",
        "GraceUI_RequestApi(1) answered ABI 1's table (%u bytes, ABI 1.%u, GraceUI %u.%u.%u); the anti-cheat check "
        "found %s; %u init thread started, which installed %s",
        table->size, table->abi_minor, GRACEUI_VERSION_MAJOR(table->graceui_version),
        GRACEUI_VERSION_MINOR(table->graceui_version), GRACEUI_VERSION_PATCH(table->graceui_version),
        state.anti_cheat == GRACEUI_TEST_ANTI_CHEAT_NONE ? "nothing" : "A HIT", state.init_threads_started,
        hooks_why.c_str());

  // 1. Nothing to draw: every frame passes through untouched, and the host still binds and warms up.
  Frame frame;
  for (int i = 0; i < 20; ++i) {
    frame = game.frame_and_read(kUntouched, PresentWith::present);
  }
  ok = untouched(frame, kUntouched, why);
  state = grace.state();
  check(ok && state.bound == 1 && state.frames_drawn == 0, "untouched",
        "with the test panel off, %s; bound %u, %llu frames drawn", why.c_str(), state.bound,
        static_cast<unsigned long long>(state.frames_drawn));
  // The atlas is baked on GraceUI's own thread, and the menu's faces make it larger (D167): wait for it, at most 3 s.
  for (int i = 0; i < 150 && (state.renderer_ready == 0 || state.atlas_ready == 0); ++i) {
    game.frame(kUntouched, PresentWith::present);
    Sleep(20);
    state = grace.state();
  }
  check(state.queue_method != GRACEUI_TEST_QUEUE_NONE && state.renderer_ready == 1 && state.atlas_ready == 1,
        "warm-up", "present queue: %s; renderer ready %u; atlas %ux%u uploaded %u",
        method_name(state.queue_method), state.renderer_ready, state.atlas_width, state.atlas_height,
        state.atlas_ready);
  check(state.present_prologue == GRACEUI_TEST_PROLOGUE_PLAIN, "present prologue",
        "with no other overlay, Present's first bytes held no jump at install (D86's cue: %u, 1 plain)",
        state.present_prologue);

  // 2. The test panel through Present.
  grace.set_panel(1);
  int frames_until_seen = 0;
  ok = false;
  for (int i = 1; i <= 60 && !ok; ++i) {
    frame = game.frame_and_read(kPresent, PresentWith::present);
    ok = panel_drawn(frame, kPresent, why);
    frames_until_seen = i;
  }
  check(ok, "Present", "the test panel drawn on the game's frame, in frame %d: %s", frames_until_seen, why.c_str());

  // 3. The test panel through Present1.
  const std::uint64_t drawn_before = grace.state().frames_drawn;
  for (int i = 0; i < 5; ++i) {
    frame = game.frame_and_read(kPresent1, PresentWith::present1);
  }
  ok = panel_drawn(frame, kPresent1, why);
  const std::uint64_t drawn_with_present1 = grace.state().frames_drawn - drawn_before;
  check(ok && drawn_with_present1 == 5, "Present1", "%llu of 5 frames drawn through Present1; %s",
        static_cast<unsigned long long>(drawn_with_present1), why.c_str());

  // 4. GraceUI holds no reference to any back buffer between frames.
  std::vector<ULONG> references_now = game.buffer_references();
  check(references_now == references_before, "references", "each back buffer's references besides the game's own: "
        "%s before GraceUI, %s after it drew", counts_text(references_before).c_str(),
        counts_text(references_now).c_str());

  // 5. ResizeBuffers to another size: it succeeds (it would fail if anyone held a buffer), and GraceUI draws again.
  HRESULT result = game.resize(800, 450);
  std::vector<ULONG> references_resized = game.buffer_references();
  for (int i = 0; i < 5; ++i) {
    frame = game.frame_and_read(kResize, PresentWith::present);
  }
  ok = SUCCEEDED(result) && frame.width == 800 && frame.height == 450 && panel_drawn(frame, kResize, why);
  references_now = game.buffer_references();
  check(ok && references_now == references_resized, "ResizeBuffers",
        "0x%08lx; at %ux%u %s; references %s after the resize, %s after drawing", static_cast<unsigned long>(result),
        frame.width, frame.height, why.c_str(), counts_text(references_resized).c_str(),
        counts_text(references_now).c_str());

  // 6. ResizeBuffers1 to another size and buffer count, naming the present queue for every buffer.
  result = game.resize1(3, 480, 270);
  references_resized = game.buffer_references();
  for (int i = 0; i < 6; ++i) {
    frame = game.frame_and_read(kResize1, PresentWith::present);
  }
  ok = SUCCEEDED(result) && frame.width == 480 && frame.height == 270 && panel_drawn(frame, kResize1, why);
  references_now = game.buffer_references();
  state = grace.state();
  check(ok && references_now == references_resized, "ResizeBuffers1",
        "0x%08lx; at %ux%u with 3 buffers %s; references %s after the resize, %s after drawing; present queue now: %s",
        static_cast<unsigned long>(result), frame.width, frame.height, why.c_str(),
        counts_text(references_resized).c_str(), counts_text(references_now).c_str(),
        method_name(state.queue_method));

  // 7. A second GraceUI_RequestApi starts nothing, and answers the same table.
  const GraceUiApi1* table_again = grace.table();
  state = grace.state();
  check(table_again == table && state.init_threads_started == 1 && state.hook_install_runs == 1 &&
            state.hooks_installed == hooks,
        "second request", "answered %s; init threads %u, install runs %u, hooks %u",
        table_again == table ? "the same table" : "ANOTHER TABLE", state.init_threads_started, state.hook_install_runs,
        state.hooks_installed);

  // 8. The same DLL loaded again is the same module: nothing new.
  const HMODULE again = LoadLibraryW(dll.c_str());
  const GraceUiApi1* table_loaded_again = grace.table();
  state = grace.state();
  check(again == grace.module && table_loaded_again == table && state.init_threads_started == 1 &&
            state.hook_install_runs == 1 && state.hooks_installed == hooks,
        "second load",
        "LoadLibrary of the same file gave %s module and %s; init threads %u, install runs %u, hooks %u",
        again == grace.module ? "the same" : "another", table_loaded_again == table ? "the same table" : "ANOTHER",
        state.init_threads_started, state.hook_install_runs, state.hooks_installed);
  if (again != nullptr) {
    FreeLibrary(again);
  }

  // 9. A second copy of GraceUI from another folder idles (D72, invariant 18); the active one names it once, by its
  // name relative to the game's folder, in a notice it draws, and draws on.
  const std::wstring copy_folder = folder_of_this_program() + L"second-copy";
  CreateDirectoryW(copy_folder.c_str(), nullptr);
  const std::wstring copy = copy_folder + L"\\graceui.dll";
  GraceUi second;
  if (!CopyFileW(dll.c_str(), copy.c_str(), FALSE) || !second.load(copy)) {
    fatal("the second copy of graceui.dll did not load");
  }
  const void* second_table = second.request_api(1);
  const void* second_again = second.request_api(1);
  const GraceUiTestState second_state = second.state();
  const std::size_t second_leads = second.leads().size();
  for (int i = 0; i < 5; ++i) {
    frame = game.frame_and_read(kSecondCopy, PresentWith::present);
  }
  std::string lead_why;
  const bool first_leads = hooks_lead_here(grace, lead_why);
  ok = panel_drawn(frame, kSecondCopy, why, true);
  std::string notice_why;
  const bool notice_shown = notices_drawn(frame, kSecondCopy, {GRACEUI_TONE_WARNING}, true, notice_why);
  const std::vector<GraceUiTestNotice> named = grace.notices();
  const bool named_once = named.size() == 1 && named[0].owner == 0 &&
                          std::strstr(named[0].text, "second-copy\\graceui.dll") != nullptr &&
                          std::strstr(named[0].text, ":\\") == nullptr;
  state = grace.state();
  check(second.module != grace.module && second_table == nullptr && second_again == nullptr &&
            second_state.host == GRACEUI_TEST_HOST_IDLE_COPY && second_state.init_threads_started == 0 &&
            second_state.hooks_installed == 0 && second_leads == 0 && state.hooks_installed == hooks &&
            state.hook_install_runs == 1 && first_leads && ok && named_once && state.copies_named == 1 && notice_shown,
        "second copy",
        "another module (%s) answered null twice, idles (state %u) with %u init threads and %u hooks (%zu to read); "
        "the first keeps its %u hooks (%s) and %s; it named %u copy in %zu notice: \"%s\"; %s",
        second.module != grace.module ? "yes" : "no", second_state.host, second_state.init_threads_started,
        second_state.hooks_installed, second_leads, state.hooks_installed, lead_why.c_str(), why.c_str(),
        state.copies_named, named.size(), named.empty() ? "" : named[0].text, notice_why.c_str());
  second.print_log();
  grace.clear_notices();  // the frames read from here on hold the test panel alone

  // 10. The detour's own cost per frame and its allocations after warm-up, with the panel drawn on every frame. First
  // as a game runs its frames, without waiting for the GPU between them (reported); then with the GPU idle before
  // each frame (the check): under Wine the GPU is Mesa's software Vulkan on the same four cores, whose threads would
  // otherwise be rasterising earlier frames while the detour runs.
  for (int i = 0; i < 120; ++i) {
    game.frame(kPresent, PresentWith::present);
  }
  grace.reset_counters();
  GraceUiTestState before = grace.state();
  for (int i = 0; i < 600; ++i) {
    game.frame(kPresent, PresentWith::present);
  }
  state = grace.state();
  const Costs pipelined = frame_costs(grace);
  note("as a game runs, over %u frames: GraceUI's own work median %.1f us, p99 %.1f us; the whole detour median %.1f "
       "us, p99 %.1f us, of which the runtime's submission calls median %.1f us, p99 %.1f us; %llu drawn, %llu "
       "skipped with their slot still on the GPU",
       pipelined.count, pipelined.own.median_us, pipelined.own.p99_us, pipelined.total.median_us,
       pipelined.total.p99_us, pipelined.submit.median_us, pipelined.submit.p99_us,
       static_cast<unsigned long long>(state.frames_drawn - before.frames_drawn),
       static_cast<unsigned long long>(state.frames_skipped_busy - before.frames_skipped_busy));
  const std::uint64_t pipelined_allocations = state.allocations;
  const std::uint64_t pipelined_frees = state.frees;

  const CostWindows drawing_windows = cost_windows(grace, 1000.0, [&] {
    for (int i = 0; i < 600; ++i) {
      game.frame(kPresent, PresentWith::present);
      game.wait_idle();
    }
  });
  const Costs& drawing = drawing_windows.best().costs;
  const bool all_drawn = drawing_windows.every([](const CostWindow& w) {
    return w.costs.count >= 600 && w.after.frames_drawn - w.before.frames_drawn == 600;
  });
  check(all_drawn && drawing.own.p99_us <= 1000.0, "frame cost",
        "drawing the panel, the GPU idle before each frame, in %zu window(s) of 600 frames, all drawn: %s; GraceUI's "
        "own work median / p99 in us: %s (budget: p99 1000 us, the least window's); in that window the whole detour "
        "median %.1f us, p99 %.1f us, of which the runtime's submission calls median %.1f us, p99 %.1f us",
        drawing_windows.runs.size(), all_drawn ? "yes" : "NO", drawing_windows.text().c_str(), drawing.total.median_us,
        drawing.total.p99_us, drawing.submit.median_us, drawing.submit.p99_us);
  check(pipelined_allocations == 0 && pipelined_frees == 0 && drawing_windows.allocations() == 0, "allocations",
        "on the present thread in the detours, after warm-up: %llu allocations and %llu frees over the 600 pipelined "
        "frames, %llu of either over the %zu x 600 others",
        static_cast<unsigned long long>(pipelined_allocations), static_cast<unsigned long long>(pipelined_frees),
        static_cast<unsigned long long>(drawing_windows.allocations()), drawing_windows.runs.size());

  grace.set_panel(0);
  for (int i = 0; i < 30; ++i) {
    game.frame(kUntouched, PresentWith::present);
  }
  grace.reset_counters();
  for (int i = 0; i < 300; ++i) {
    game.frame(kUntouched, PresentWith::present);
  }
  const Costs idle = frame_costs(grace);
  state = grace.state();
  check(idle.count >= 300 && idle.total.p99_us <= 1000.0 && state.allocations == 0 && state.frees == 0, "idle cost",
        "nothing to draw, over %u frames: the whole detour median %.1f us, p99 %.1f us; %llu allocations, %llu frees",
        idle.count, idle.total.median_us, idle.total.p99_us, static_cast<unsigned long long>(state.allocations),
        static_cast<unsigned long long>(state.frees));

  // 11. The game releases its swap chain and makes a new one on the same window: that succeeds (no reference of
  // GraceUI's keeps the old one), and GraceUI binds the new one and draws on it.
  grace.set_panel(1);
  game.destroy_swap_chain();
  game.create_swap_chain();
  for (int i = 0; i < 10; ++i) {
    frame = game.frame_and_read(kRecreated, PresentWith::present);
  }
  ok = panel_drawn(frame, kRecreated, why);
  state = grace.state();
  check(ok && state.binds == 2 && state.bound == 1, "new swap chain",
        "a new swap chain on the same window: bound (binds %u), %s; present queue: %s", state.binds, why.c_str(),
        method_name(state.queue_method));

  // 12. A second swap chain, on another window, while one is bound: it passes through untouched. Once the bound one
  // ends, the second is bound and drawn on.
  constexpr Colour kSecondChain{60, 0, 100};
  Game second_window(game);
  for (int i = 0; i < 5; ++i) {
    game.frame(kRecreated, PresentWith::present);
    frame = second_window.frame_and_read(kSecondChain, PresentWith::present);
  }
  const bool passed_through = untouched(frame, kSecondChain, why);
  const std::string passed_why = why;
  game.destroy_swap_chain();
  for (int i = 0; i < 10; ++i) {
    frame = second_window.frame_and_read(kSecondChain, PresentWith::present);
  }
  ok = panel_drawn(frame, kSecondChain, why);
  state = grace.state();
  check(passed_through && ok && state.binds == 3 && state.bound == 1, "second swap chain",
        "while the first was bound, the second's frame: %s; once the first ended: bound (binds %u), %s",
        passed_why.c_str(), state.binds, why.c_str());

  state = grace.state();
  check(state.render_off == 0, "render path", "still on after every check; %llu presents, %llu frames drawn",
        static_cast<unsigned long long>(state.presents), static_cast<unsigned long long>(state.frames_drawn));

  // An older graceui_test.h (EldenNet's slice 9 note, GraceUI 0.2.91): a harness whose structs are their first forms
  // reads every field it knows, and nothing past its own struct is written; one smaller still is refused.
  const auto older = [&](auto* get, auto probe, std::size_t first) {
    using T = std::remove_pointer_t<decltype(probe)>;
    alignas(T) unsigned char buffer[sizeof(T) + 64];
    std::memset(buffer, 0xA5, sizeof buffer);
    T* old = reinterpret_cast<T*>(buffer);
    old->size = static_cast<std::uint32_t>(first);
    const std::uint32_t answered = get(old);
    const bool kept = std::all_of(buffer + first, buffer + sizeof buffer, [](unsigned char b) { return b == 0xA5; });
    old->size = static_cast<std::uint32_t>(first - 4);
    const std::uint32_t smaller = get(old);
    return std::tuple{answered, kept, smaller};
  };
  const auto [state_answered, state_kept, state_smaller] =
      older(grace.get_state, static_cast<GraceUiTestState*>(nullptr), offsetof(GraceUiTestState, present_prologue));
  const auto [input_answered, input_kept, input_smaller] =
      older(grace.get_input, static_cast<GraceUiTestInput*>(nullptr), offsetof(GraceUiTestInput, passed_presses));
  check(state_answered == 1 && state_kept && state_smaller == 0 && input_answered == 1 && input_kept &&
            input_smaller == 0,
        "older test header", "GetState with 0.1's struct: %s, nothing past it written %s, a smaller one %s; GetInput "
        "likewise: %s, %s, %s",
        state_answered == 1 ? "filled" : "REFUSED", state_kept ? "yes" : "NO",
        state_smaller == 0 ? "refused" : "FILLED", input_answered == 1 ? "filled" : "REFUSED",
        input_kept ? "yes" : "NO", input_smaller == 0 ? "refused" : "FILLED");
  grace.print_log();
}

// ---- Two direct queues: the host must not guess which one presents (D116), until the game names it.

void run_two_queues(const std::wstring& dll) {
  Game game(true);
  std::string why;
  GraceUi grace;
  if (!grace.load(dll)) {
    fatal("graceui.dll did not load, or lacks the test exports");
  }
  start_host(game, grace);
  grace.set_panel(1);
  Frame frame;
  for (int i = 0; i < 30; ++i) {
    frame = game.frame_and_read(kUntouched, PresentWith::present);
  }
  bool ok = untouched(frame, kUntouched, why);
  GraceUiTestState state = grace.state();
  check(ok && state.queue_method == GRACEUI_TEST_QUEUE_NONE && state.direct_queues_seen >= 2, "two queues",
        "%u direct queues executing and the panel on: no queue taken (%s), %s", state.direct_queues_seen,
        method_name(state.queue_method), why.c_str());

  const HRESULT result = game.resize1(2, game.width(), game.height());
  // The queue named, warm-up bakes the atlas on GraceUI's own thread (the menu's faces among its faces, D167): the
  // panel is drawn once it is on the GPU.
  for (int i = 0; i < 150 && grace.state().atlas_ready == 0; ++i) {
    game.frame(kPresent, PresentWith::present);
    Sleep(20);
  }
  for (int i = 0; i < 6; ++i) {
    frame = game.frame_and_read(kPresent, PresentWith::present);
  }
  ok = SUCCEEDED(result) && panel_drawn(frame, kPresent, why);
  state = grace.state();
  check(ok && state.queue_method == GRACEUI_TEST_QUEUE_RESIZE1, "named queue",
        "after ResizeBuffers1 named the present queue (0x%08lx): %s; present queue: %s",
        static_cast<unsigned long>(result), why.c_str(), method_name(state.queue_method));
  grace.print_log();
}

// ---- The input half (D77, D125): a game that reads its keyboard and mouse through DirectInput and its pads through
// XInput, and whose window gets the messages Windows sends it. Injected input (SendInput) reaches DirectInput and the
// window alike; posted and sent messages reach the window only. The test panel stays on, so that Dear ImGui's frames run
// with and without a holder.

constexpr Colour kInputColour{30, 30, 30};
constexpr std::uint32_t kPanelKind = GRACEUI_TEST_KIND_PANEL;
constexpr UINT kScanA = 0x1E;
constexpr UINT kScanK = 0x25;
constexpr UINT kScanEscape = 0x01;
constexpr UINT kScanF5 = 0x3F;

class GameInput {
 public:
  void open(HWND window) {
    require(DirectInput8Create(GetModuleHandleW(nullptr), DIRECTINPUT_VERSION, IID_IDirectInput8W,
                               reinterpret_cast<void**>(&input_), nullptr),
            "DirectInput8Create");
    require(input_->CreateDevice(GUID_SysKeyboard, &keyboard_, nullptr), "a DirectInput keyboard");
    require(keyboard_->SetDataFormat(&c_dfDIKeyboard), "c_dfDIKeyboard");
    require(keyboard_->SetCooperativeLevel(window, DISCL_NONEXCLUSIVE | DISCL_BACKGROUND), "the keyboard's level");
    require(input_->CreateDevice(GUID_SysMouse, &mouse_, nullptr), "a DirectInput mouse");
    require(mouse_->SetDataFormat(&c_dfDIMouse2), "c_dfDIMouse2");
    require(mouse_->SetCooperativeLevel(window, DISCL_NONEXCLUSIVE | DISCL_BACKGROUND), "the mouse's level");
    keyboard_->Acquire();
    mouse_->Acquire();
  }

  std::array<std::uint8_t, 256> keys() {
    std::array<std::uint8_t, 256> state{};
    if (FAILED(keyboard_->GetDeviceState(256, state.data()))) {
      keyboard_->Acquire();
      keyboard_->GetDeviceState(256, state.data());
    }
    return state;
  }

  DIMOUSESTATE2 mouse() {
    DIMOUSESTATE2 state{};
    if (FAILED(mouse_->GetDeviceState(sizeof state, &state))) {
      mouse_->Acquire();
      mouse_->GetDeviceState(sizeof state, &state);
    }
    return state;
  }

 private:
  IDirectInput8W* input_ = nullptr;
  IDirectInputDevice8W* keyboard_ = nullptr;
  IDirectInputDevice8W* mouse_ = nullptr;
};

bool none_down(const std::array<std::uint8_t, 256>& keys) {
  return std::all_of(keys.begin(), keys.end(), [](std::uint8_t key) { return key == 0; });
}

// A key as a keyboard sends it, with its virtual key and its scan code: Wine 9.0 leaves a key injected by scan code
// alone without a virtual key in its window messages, and one injected by virtual key alone without a DirectInput code.
void inject_key(UINT vk, UINT scan, bool down) {
  INPUT input{};
  input.type = INPUT_KEYBOARD;
  input.ki.wVk = static_cast<WORD>(vk);
  input.ki.wScan = static_cast<WORD>(scan);
  input.ki.dwFlags = down ? 0u : static_cast<DWORD>(KEYEVENTF_KEYUP);
  SendInput(1, &input, sizeof input);
}

void inject_mouse(LONG dx, LONG dy, DWORD flags) {
  INPUT input{};
  input.type = INPUT_MOUSE;
  input.mi.dx = dx;
  input.mi.dy = dy;
  input.mi.dwFlags = flags;
  SendInput(1, &input, sizeof input);
}

// Wine hands injected input to DirectInput from a thread of its own: a moment for it, and the window its messages.
void settle() {
  Sleep(60);
  pump_messages();
}

// The cursor in the middle of the game window's client area, with the window in front and holding the keyboard focus:
// a click elsewhere would hand the focus to whatever is under the cursor (the desktop, under Xvfb). Wine brings its key
// state into line with the X server's on X focus and pointer-grab events, releasing any key injected before them (the
// X server never saw it), so those events are let pass before any key is injected.
void cursor_to_centre(HWND window) {
  RECT client{};
  GetClientRect(window, &client);
  POINT middle{(client.left + client.right) / 2, (client.top + client.bottom) / 2};
  ClientToScreen(window, &middle);
  SetCursorPos(middle.x, middle.y);
}

void cursor_into(HWND window) {
  cursor_to_centre(window);
  if (GetForegroundWindow() != window) {
    SetForegroundWindow(window);
  }
  if (GetFocus() != window) {
    SetFocus(window);
  }
  Sleep(100);
  settle();
}

// A key message's lParam: the scan code, a repeat count of 1, and whether the key was down before (a repeat, or a
// release).
LPARAM key_lparam(UINT scan, bool was_down, bool releasing) {
  LPARAM value = 1 | (static_cast<LPARAM>(scan) << 16);
  if (was_down) {
    value |= LPARAM{1} << 30;
  }
  if (releasing) {
    value |= LPARAM{1} << 31;
  }
  return value;
}

void post_key(HWND window, UINT vk, UINT scan, bool down, bool repeat) {
  PostMessageW(window, down ? WM_KEYDOWN : WM_KEYUP, vk, key_lparam(scan, down ? repeat : true, !down));
}

using XInputGetStateFn = DWORD(WINAPI*)(DWORD, XINPUT_STATE*);

// A second hook's detour, laid over GraceUI's on XInputGetState for a moment and never called (D240).
DWORD WINAPI layered_get_state(DWORD, XINPUT_STATE*) { return ERROR_DEVICE_NOT_CONNECTED; }

// Writes `bytes` over the code at `at`, keeping what was there in `saved` if it is given (12 bytes at most).
bool write_code(void* at, const std::uint8_t* bytes, std::size_t size, std::uint8_t* saved) {
  DWORD old = 0;
  if (size > 12 || !VirtualProtect(at, size, PAGE_EXECUTE_READWRITE, &old)) {
    return false;
  }
  if (saved != nullptr) {
    std::memcpy(saved, at, size);
  }
  std::memcpy(at, bytes, size);
  VirtualProtect(at, size, old, &old);
  FlushInstructionCache(GetCurrentProcess(), at, size);
  return true;
}

// A mod that stands in D3D12CreateDevice, as an upscaler or a frame generator does (D457): a jump of the harness's own at
// the function's entry, which counts every call and those of another thread than the game's, and answers each by the
// function itself, its first bytes put back for the call.
struct DeviceLayer {
  std::mutex guard;
  void* target = nullptr;
  std::uint8_t jump[12] = {0x48, 0xB8, 0, 0, 0, 0, 0, 0, 0, 0, 0xFF, 0xE0};  // mov rax, imm64; jmp rax
  std::uint8_t saved[12] = {};
  DWORD game_thread = 0;
  std::atomic<int> calls{0};
  std::atomic<int> strangers{0};
};
DeviceLayer g_device_layer;

using CreateDeviceFn = HRESULT(WINAPI*)(IUnknown*, D3D_FEATURE_LEVEL, REFIID, void**);

HRESULT WINAPI layered_create_device(IUnknown* adapter, D3D_FEATURE_LEVEL level, REFIID iid, void** device) {
  DeviceLayer& layer = g_device_layer;
  const std::lock_guard<std::mutex> held(layer.guard);
  ++layer.calls;
  if (GetCurrentThreadId() != layer.game_thread) {
    ++layer.strangers;
  }
  write_code(layer.target, layer.saved, sizeof layer.saved, nullptr);
  const HRESULT made = reinterpret_cast<CreateDeviceFn>(layer.target)(adapter, level, iid, device);
  write_code(layer.target, layer.jump, sizeof layer.jump, nullptr);
  return made;
}

bool lay_device_layer() {
  DeviceLayer& layer = g_device_layer;
  const HMODULE d3d12 = LoadLibraryW(L"d3d12.dll");
  layer.target = d3d12 != nullptr ? reinterpret_cast<void*>(GetProcAddress(d3d12, "D3D12CreateDevice")) : nullptr;
  layer.game_thread = GetCurrentThreadId();
  const auto detour = reinterpret_cast<std::uintptr_t>(&layered_create_device);
  std::memcpy(layer.jump + 2, &detour, sizeof detour);
  return layer.target != nullptr && write_code(layer.target, layer.jump, sizeof layer.jump, layer.saved);
}

// A mod in CreateDXGIFactory1, which answers with a factory of its own (layers.h): a jump as above.
struct FactoryLayer {
  void* target = nullptr;
  std::uint8_t jump[12] = {0x48, 0xB8, 0, 0, 0, 0, 0, 0, 0, 0, 0xFF, 0xE0};
  std::uint8_t saved[12] = {};
};
FactoryLayer g_factory_layer;

using CreateFactoryFn = HRESULT(WINAPI*)(REFIID, void**);

HRESULT WINAPI layered_create_factory(REFIID iid, void** out) {
  FactoryLayer& layer = g_factory_layer;
  write_code(layer.target, layer.saved, sizeof layer.saved, nullptr);
  IDXGIFactory4* made = nullptr;
  const HRESULT result = reinterpret_cast<CreateFactoryFn>(layer.target)(IID_PPV_ARGS(&made));
  write_code(layer.target, layer.jump, sizeof layer.jump, nullptr);
  if (FAILED(result)) {
    return result;
  }
  IDXGIFactory4* const stand_in = layers::factory_before(made);
  const HRESULT answered = stand_in->QueryInterface(iid, out);
  stand_in->Release();
  return answered;
}

bool lay_factory_layer() {
  FactoryLayer& layer = g_factory_layer;
  const HMODULE dxgi = GetModuleHandleW(L"dxgi.dll");
  layer.target = dxgi != nullptr ? reinterpret_cast<void*>(GetProcAddress(dxgi, "CreateDXGIFactory1")) : nullptr;
  const auto detour = reinterpret_cast<std::uintptr_t>(&layered_create_factory);
  std::memcpy(layer.jump + 2, &detour, sizeof detour);
  return layer.target != nullptr && write_code(layer.target, layer.jump, sizeof layer.jump, layer.saved);
}

// The mods of layers.h, before GraceUI is loaded.
void lay_layers() {
  if (!lay_device_layer() || (layers::own_factory && !lay_factory_layer())) {
    fatal("no jump could be laid over D3D12CreateDevice or CreateDXGIFactory1");
  }
  if (!layers::own_factory) {
    layers::write_over_factory();
  }
}

// GraceUI started, until it watches for the game's swap chain (D457), the game's graphics not yet made.
void wait_beside(const GraceUi& grace) {
  if (grace.table() == nullptr) {  // the first request starts GraceUI
    grace.print_log();
    fatal("GraceUI_RequestApi(1) answered null: no table");
  }
  for (int i = 0; i < 1500 && grace.init_step() != 8; ++i) {
    pump_messages();
    Sleep(20);
  }
}

// Every pad's answer through every XInput DLL loaded, and the states they filled.
std::vector<DWORD> read_pads(const std::vector<XInputGetStateFn>& pads) {
  std::vector<DWORD> answers;
  for (const XInputGetStateFn get_state : pads) {
    for (DWORD user = 0; user < 4; ++user) {
      XINPUT_STATE state{};
      answers.push_back(get_state(user, &state));
    }
  }
  return answers;
}

void frames(Game& game, int count) {
  for (int i = 0; i < count; ++i) {
    game.frame(kInputColour, PresentWith::present);
  }
}

// Frames until the atlas is on the GPU, at most 3 s: a holder is granted, and the menu opens, only once the overlay can
// draw, and warm-up's bake takes its time on GraceUI's own thread (the menu's eleven faces among its faces, D167).
void until_atlas(Game& game, const GraceUi& grace) {
  for (int i = 0; i < 150 && grace.state().atlas_ready == 0; ++i) {
    game.frame(kInputColour, PresentWith::present);
    Sleep(20);
  }
}

std::vector<std::uint32_t> chars_of(const GraceUi& grace) {
  std::vector<std::uint32_t> chars(1024);
  chars.resize(grace.get_chars(chars.data(), static_cast<std::uint32_t>(chars.size())));
  return chars;
}

std::string code_points(const std::vector<std::uint32_t>& points) {
  std::string text;
  for (const std::uint32_t point : points) {
    char one[16];
    std::snprintf(one, sizeof one, "%sU+%04X", text.empty() ? "" : " ", point);
    text += one;
  }
  return text;
}

const char* reason_name(std::uint32_t reason) {
  switch (reason) {
    case GRACEUI_TEST_CLOSED_RELEASED: return "released";
    case GRACEUI_TEST_CLOSED_MENU_KEY: return "the menu key";
    case GRACEUI_TEST_CLOSED_DANGER: return "danger";
    case GRACEUI_TEST_CLOSED_LOADING: return "loading";
    case GRACEUI_TEST_CLOSED_FOCUS_LOST: return "focus lost";
    case GRACEUI_TEST_CLOSED_NO_RENDER: return "no render";
    case GRACEUI_TEST_CLOSED_FAULT: return "a fault";
    case GRACEUI_TEST_CLOSED_PLAYER: return "the player's exit";
    default: return "none";
  }
}

// A holder that takes everything; its cursor confinement's X events are let pass before anything is injected.
bool take(const GraceUi& grace, Game& game, std::uint32_t owner, std::uint32_t kind) {
  const GraceUiTestAnswer answer = grace.request(owner, kind, GRACEUI_TEST_WANT_ALL);
  frames(game, 2);
  Sleep(100);
  settle();
  return answer.answer == GRACEUI_TEST_GRANTED;
}

Spread spread_ns(std::vector<std::uint32_t> ns) { return spread_of(std::move(ns)); }

std::vector<std::uint32_t> input_costs_of(const GraceUi& grace, std::uint32_t kind) {
  std::vector<std::uint32_t> ns(4096);
  ns.resize(grace.input_costs(kind, ns.data(), static_cast<std::uint32_t>(ns.size())));
  return ns;
}

const char* status_name(GraceUiStatus status);

void run_input(const std::wstring& dll) {
  Game game(false);
  const HWND window = game.window();
  cursor_into(window);
  pump_messages();
  GameInput reads;
  reads.open(window);
  // Three XInput DLLs, loaded before GraceUI starts: each is hooked, found by name (D69).
  std::vector<XInputGetStateFn> pads;
  for (const wchar_t* name : {L"xinput1_4.dll", L"xinput1_3.dll", L"xinput9_1_0.dll"}) {
    if (const HMODULE module = LoadLibraryW(name)) {
      if (const XInputGetStateFn get_state = function_of<XInputGetStateFn>(module, "XInputGetState")) {
        pads.push_back(get_state);
      }
    }
  }
  const std::vector<DWORD> pads_before = read_pads(pads);

  // The game's own reads, before GraceUI: an injected key and mouse movement reach DirectInput.
  inject_key('A', kScanA, true);
  settle();
  const bool sees_key = (reads.keys()[DIK_A] & 0x80) != 0;
  inject_key('A', kScanA, false);
  settle();
  reads.keys();
  reads.mouse();
  inject_mouse(30, 20, MOUSEEVENTF_MOVE);
  settle();
  const DIMOUSESTATE2 moved = reads.mouse();
  cursor_into(window);
  check(sees_key && moved.lX != 0 && !pads.empty(), "input harness",
        "before GraceUI, DirectInput reads an injected key (%s) and mouse movement (%ld,%ld); %zu XInput DLLs loaded, "
        "pad 0 answering %lu (Wine has no pad)",
        sees_key ? "yes" : "no", moved.lX, moved.lY, pads.size(), pads_before.empty() ? 0ul : pads_before[0]);

  GraceUi grace;
  if (!grace.load(dll)) {
    fatal("graceui.dll did not load, or lacks the test exports");
  }
  start_host(game, grace);
  grace.set_panel(1);
  frames(game, 30);
  until_atlas(game, grace);
  std::string why;
  bool ok = hooks_as_expected(grace, static_cast<std::uint32_t>(pads.size()), why);
  check(ok, "input hooks", "%s", why.c_str());

  // A second hook on one of GraceUI's functions, as invariant 16 forbids a consumer: a jump of the harness's own laid
  // over xinput1_4.dll's XInputGetState, over GraceUI's, while nothing reads the pad; the lead then names the harness
  // for that hook alone; taken off again, every hook leads here once more (D240).
  {
    const HMODULE xinput = GetModuleHandleW(L"xinput1_4.dll");
    void* const target =
        xinput != nullptr ? reinterpret_cast<void*>(GetProcAddress(xinput, "XInputGetState")) : nullptr;
    const std::vector<std::string> names = grace.hooks();
    std::size_t index = names.size();
    for (std::size_t i = 0; i < names.size(); ++i) {
      index = names[i] == "XInputGetState in xinput1_4.dll" ? i : index;
    }
    std::uint8_t jump[12] = {0x48, 0xB8, 0, 0, 0, 0, 0, 0, 0, 0, 0xFF, 0xE0};  // mov rax, imm64; jmp rax
    const auto detour = reinterpret_cast<std::uintptr_t>(&layered_get_state);
    std::memcpy(jump + 2, &detour, sizeof detour);
    std::uint8_t saved[12] = {};
    const bool laid = target != nullptr && index < names.size() && write_code(target, jump, sizeof jump, saved);
    const std::vector<GraceUiTestHookLead> layered = grace.leads();
    const bool restored = laid && write_code(target, saved, sizeof saved, nullptr);
    const auto program = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr)));
    const auto self = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(grace.module));
    bool others_here = layered.size() == names.size();
    for (std::size_t i = 0; i < layered.size(); ++i) {
      others_here = others_here && (i == index || (layered[i].leads_here == 1 && layered[i].module_base == self));
    }
    const bool seen = index < layered.size() && layered[index].leads_here == 0 &&
                      layered[index].module_base == program && layered[index].jumps == 1 &&
                      std::strcmp(layered[index].module, "grace-harness.exe") == 0;
    std::string after;
    const bool back = hooks_lead_here(grace, after);
    check(laid && restored && seen && others_here && back, "a hook over GraceUI's",
          "a jump laid over XInputGetState in xinput1_4.dll (%s, hook %zu): it leads into \"%s\" (%s, %u jump), "
          "every other hook still here (%s); taken off (%s): %s",
          laid ? "laid" : "NOT LAID", index, index < layered.size() ? layered[index].module : "?",
          index < layered.size() && layered[index].leads_here == 0 ? "not GraceUI's detour" : "STILL GRACEUI'S",
          index < layered.size() ? layered[index].jumps : 0u, others_here ? "yes" : "NO", restored ? "yes" : "NO",
          after.c_str());
  }

  // 1. No holder: the game's reads pass untouched, but for the menu key, which never reaches the game (§5.1): it opens
  // GraceUI's menu, and a second press closes it (D167).
  g_seen = Seen{};
  inject_key('A', kScanA, true);
  settle();
  std::array<std::uint8_t, 256> keys = reads.keys();
  const bool key_passes = (keys[DIK_A] & 0x80) != 0;
  inject_key('A', kScanA, false);
  settle();
  reads.keys();
  inject_key(VK_F5, kScanF5, true);
  settle();
  frames(game, 2);
  keys = reads.keys();
  const bool menu_opened = grace.menu().open == 1;
  bool menu_key_hidden = keys[DIK_F5] == 0;
  inject_key(VK_F5, kScanF5, false);
  settle();
  inject_key(VK_F5, kScanF5, true);
  settle();
  menu_key_hidden = menu_key_hidden && reads.keys()[DIK_F5] == 0;
  inject_key(VK_F5, kScanF5, false);
  settle();
  frames(game, 2);
  const bool menu_closed = grace.menu().open == 0;
  const bool released = none_down(reads.keys());
  cursor_into(window);
  reads.mouse();
  inject_mouse(25, 10, MOUSEEVENTF_MOVE);
  settle();
  const DIMOUSESTATE2 move = reads.mouse();
  inject_mouse(0, 0, MOUSEEVENTF_LEFTDOWN);
  settle();
  const DIMOUSESTATE2 button = reads.mouse();
  inject_mouse(0, 0, MOUSEEVENTF_LEFTUP);
  settle();
  reads.mouse();
  const bool pads_untouched = read_pads(pads) == pads_before;
  check(key_passes && menu_key_hidden && menu_opened && menu_closed && released && move.lX != 0 &&
            button.rgbButtons[0] == 0x80 && pads_untouched && g_seen.key_down['A'] == 1 &&
            g_seen.key_down[VK_F5] == 0 && g_seen.key_up[VK_F5] == 0,
        "pass-through",
        "with no holder: A read %s; F5 %s the menu and again %s it, read %s and its messages kept from the game (%d "
        "down, %d up), A's messages the game's (%d down); mouse moved %ld,%ld and its button read 0x%02x; "
        "XInputGetState %s",
        key_passes ? "down" : "UP", menu_opened ? "opened" : "DID NOT OPEN", menu_closed ? "closed" : "DID NOT CLOSE",
        menu_key_hidden ? "up" : "DOWN", g_seen.key_down[VK_F5], g_seen.key_up[VK_F5],
        g_seen.key_down['A'], move.lX, move.lY, button.rgbButtons[0],
        pads_untouched ? "answered as before GraceUI" : "ANSWERED OTHERWISE");

  // 2. request_input: granted; refused naming the holder; the holder asking again is told it holds input.
  const GraceUiTestAnswer granted = grace.request(1, kPanelKind, GRACEUI_TEST_WANT_ALL);
  const GraceUiTestAnswer refused = grace.request(2, GRACEUI_TEST_KIND_MODAL, GRACEUI_TEST_WANT_ALL);
  const GraceUiTestAnswer again = grace.request(1, kPanelKind, GRACEUI_TEST_WANT_ALL);
  const bool other_released = grace.release_input(2) != 0;
  Sleep(100);
  settle();
  check(granted.answer == GRACEUI_TEST_GRANTED && refused.answer == GRACEUI_TEST_REFUSED && refused.owner == 1 &&
            refused.kind == kPanelKind && again.answer == GRACEUI_TEST_GRANTED && again.generation == granted.generation &&
            !other_released && grace.input().holder_owner == 1,
        "request_input",
        "answered granted (%u), then refused (%u) naming owner %u, kind %u; the holder asking again: %u, generation "
        "%u; a release by another: %s",
        granted.answer, refused.answer, refused.owner, refused.kind, again.answer, again.generation,
        other_released ? "TAKEN" : "ignored");

  // 3. While the holder has input: the game reads nothing, and the holder's view gets the keys. The button goes down
  // before the key: under Xvfb, Wine releases a key injected before a click (see cursor_into). The cursor goes back to
  // its centre as in play, so that it is not put aside (D442): under Xvfb that too would release the key.
  frames(game, 3);
  cursor_into(window);
  g_seen = Seen{};
  reads.mouse();
  inject_mouse(25, 10, MOUSEEVENTF_MOVE);
  cursor_to_centre(window);
  inject_mouse(0, 0, MOUSEEVENTF_LEFTDOWN);
  Sleep(100);
  settle();
  const DIMOUSESTATE2 held_mouse = reads.mouse();
  inject_key('A', kScanA, true);
  settle();
  keys = reads.keys();
  const bool a_really_down = (GetAsyncKeyState('A') & 0x8000) != 0;
  const bool keys_neutral = none_down(keys) && a_really_down;
  const bool pads_still = read_pads(pads) == pads_before;
  frames(game, 3);
  GraceUiTestInput input = grace.input();
  check(keys_neutral && held_mouse.lX == 0 && held_mouse.lY == 0 && held_mouse.rgbButtons[0] == 0 && pads_still &&
            g_seen.key_down['A'] == 0 && input.imgui_keys_down >= 1 && input.imgui_draws_cursor == 1,
        "neutral",
        "while a panel holds input, with A (down: %s) and the left button held: the keyboard reads %s, the mouse "
        "%ld,%ld with its button 0x%02x; XInputGetState %s; A's messages kept from the game (%d); Dear ImGui sees %u "
        "key down and draws its own cursor (%u)",
        a_really_down ? "yes" : "NO", none_down(keys) ? "nothing" : "KEYS", held_mouse.lX, held_mouse.lY,
        held_mouse.rgbButtons[0],
        pads_still ? "untouched" : "CHANGED", g_seen.key_down['A'], input.imgui_keys_down, input.imgui_draws_cursor);
  // The spikes' counters (D175) say the same: nothing passed to the game while held, and DirectInput's reads masked.
  check(input.passed_presses == 0 && input.passed_characters == 0 && input.passed_mouse == 0 &&
            input.passed_raw == 0 && input.masked_keyboard_held >= 1 && input.masked_mouse_held >= 1,
        "spike counters: held",
        "passed to the game while held: %u presses, %u characters, %u mouse, %u raw; DirectInput reads masked: %u of "
        "the keyboard, %u of the mouse",
        input.passed_presses, input.passed_characters, input.passed_mouse, input.passed_raw, input.masked_keyboard_held,
        input.masked_mouse_held);
  const GraceUiTestInput before_close = input;

  // 4. The closing press (invariant 8): the holder ends with A and the left button still held; the game reads neither
  // until each is released, and never sees the press that began while the holder had input.
  const bool closed = grace.release_input(1) != 0;
  frames(game, 2);
  keys = reads.keys();
  const DIMOUSESTATE2 after_close = reads.mouse();
  const bool held = (GetAsyncKeyState('A') & 0x8000) != 0 && (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;
  const bool masked = keys[DIK_A] == 0 && after_close.rgbButtons[0] == 0 && held;
  Sleep(300);
  const bool still_masked = reads.keys()[DIK_A] == 0 && (GetAsyncKeyState('A') & 0x8000) != 0;
  inject_key('A', kScanA, false);
  inject_mouse(0, 0, MOUSEEVENTF_LEFTUP);
  settle();
  reads.keys();
  reads.mouse();
  const GraceUiTestInput before_again = grace.input();  // D238: what reaches the game with no holder, counted
  inject_key('A', kScanA, true);
  inject_mouse(0, 0, MOUSEEVENTF_LEFTDOWN);
  settle();
  keys = reads.keys();
  const DIMOUSESTATE2 pressed_again = reads.mouse();
  frames(game, 1);
  const GraceUiTestInput after_again = grace.input();
  const bool games_again = (keys[DIK_A] & 0x80) != 0 && pressed_again.rgbButtons[0] == 0x80;
  inject_key('A', kScanA, false);
  inject_mouse(0, 0, MOUSEEVENTF_LEFTUP);
  settle();
  reads.keys();
  reads.mouse();
  input = grace.input();
  check(input.masked_keyboard_free > before_close.masked_keyboard_free &&
            input.masked_mouse_free > before_close.masked_mouse_free && input.passed_presses == 0,
        "spike counters: closing press",
        "after the close, DirectInput reads masked until the press was released: %u of the keyboard, %u of the mouse",
        input.masked_keyboard_free - before_close.masked_keyboard_free,
        input.masked_mouse_free - before_close.masked_mouse_free);
  check(after_again.free_dinput_keys > before_again.free_dinput_keys &&
            after_again.free_dinput_buttons > before_again.free_dinput_buttons &&
            after_again.free_window_keys > before_again.free_window_keys &&
            after_again.free_window_buttons > before_again.free_window_buttons && after_again.foreground == 1 &&
            after_again.has_focus == 1,
        "spike counters: presses with no holder (D238)",
        "A and the left button pressed with no holder: DirectInput %u key(s) and %u button(s) down, window messages %u "
        "key(s) and %u button(s); the window %s, %s",
        after_again.free_dinput_keys - before_again.free_dinput_keys,
        after_again.free_dinput_buttons - before_again.free_dinput_buttons,
        after_again.free_window_keys - before_again.free_window_keys,
        after_again.free_window_buttons - before_again.free_window_buttons,
        after_again.foreground == 1 ? "in front" : "NOT IN FRONT", after_again.has_focus == 1 ? "focused" : "NOT FOCUSED");
  // D239: the detours' longest calls are kept, and the 300 ms between two of the harness's keyboard reads above is a
  // gap over 100 ms.
  check(after_again.window_max_us > 0 && after_again.dinput_max_us > 0 && after_again.keyboard_gap_max_ms >= 250 &&
            after_again.keyboard_gaps_over_100ms >= 1 && after_again.mouse_gap_max_ms > 0,
        "spike counters: the detours' longest calls and the reads' gaps (D239)",
        "longest calls: window filter %u us, DirectInput %u us, XInput %u us (over 8 ms: %u, %u, %u); longest gaps "
        "between reads: keyboard %u ms (%u over 100 ms), mouse %u ms",
        after_again.window_max_us, after_again.dinput_max_us, after_again.xinput_max_us, after_again.window_over_8ms,
        after_again.dinput_over_8ms, after_again.xinput_over_8ms, after_again.keyboard_gap_max_ms,
        after_again.keyboard_gaps_over_100ms, after_again.mouse_gap_max_ms);
  check(closed && masked && still_masked && games_again && g_seen.key_down['A'] == 1 && g_seen.key_up['A'] == 1 &&
            input.last_close_reason == GRACEUI_TEST_CLOSED_RELEASED && input.holder_owner == 0,
        "closing press",
        "released (%s) with A and the button held: read %s, and A still %s 300 ms later; once released and pressed "
        "again, the game's (%s); A's messages reaching the game: %d down and %d up, those of the second press only",
        reason_name(input.last_close_reason), masked ? "up" : "DOWN", still_masked ? "up" : "DOWN",
        games_again ? "yes" : "NO", g_seen.key_down['A'], g_seen.key_up['A']);

  // 5. Characters: posted WM_CHAR units, a pair, a lone high half, a lone low half and swapped halves among them, and
  // WM_UNICHAR, reach Dear ImGui as code points, and the game none of them.
  take(grace, game, 1, kPanelKind);
  grace.reset_counters();
  g_seen = Seen{};
  const std::uint16_t units[] = {'G', 'r', 0xE2, 0xD83D, 0xDE00, 0xD83D, 'x', 0xDE00, 'z', 0xDE00, 0xD83D, 'y'};
  for (const std::uint16_t unit : units) {
    PostMessageW(window, WM_CHAR, unit, 1);
  }
  PostMessageW(window, WM_UNICHAR, 0x1F642, 0);
  const LRESULT takes_unichar = SendMessageW(window, WM_UNICHAR, UNICODE_NOCHAR, 0);
  frames(game, 6);
  const std::vector<std::uint32_t> got = chars_of(grace);
  const std::vector<std::uint32_t> want = {'G', 'r', 0xE2, 0x1F600, 0xFFFD, 'x', 0xFFFD, 'z', 0xFFFD, 0xFFFD, 'y',
                                           0x1F642};
  check(got == want && takes_unichar == TRUE && g_seen.chars == 0, "characters",
        "Dear ImGui received %s (wanted %s); WM_UNICHAR taken (%s); character messages reaching the game: %d",
        code_points(got).c_str(), code_points(want).c_str(), takes_unichar == TRUE ? "yes" : "NO", g_seen.chars);

  // 6. The IME's composition window at the holder's caret, and its messages kept from the game.
  grace.set_caret(120, 80, 18);
  SendMessageW(window, WM_IME_STARTCOMPOSITION, 0, 0);
  COMPOSITIONFORM composition{};
  const HIMC context = ImmGetContext(window);
  const bool read_form = context != nullptr && ImmGetCompositionWindow(context, &composition) != FALSE;
  if (context != nullptr) {
    ImmReleaseContext(window, context);
  }
  SendMessageW(window, WM_IME_ENDCOMPOSITION, 0, 0);
  check(read_form && composition.dwStyle == CFS_FORCE_POSITION && composition.ptCurrentPos.x == 120 &&
            composition.ptCurrentPos.y == 80 && g_seen.ime == 0,
        "IME", "the composition window placed at %ld,%ld (style 0x%lx) for a caret at 120,80; IME messages reaching the "
        "game: %d",
        composition.ptCurrentPos.x, composition.ptCurrentPos.y, static_cast<unsigned long>(composition.dwStyle),
        g_seen.ime);

  // 7. The player's exit: Escape held 1 s ends any holder, and neither its press, its repeats nor its release reach
  // the game (its menu would open).
  g_seen = Seen{};
  post_key(window, VK_ESCAPE, kScanEscape, true, false);
  const DWORD escape_start = GetTickCount();
  while (GetTickCount() - escape_start < 1500 && grace.input().holder_owner != 0) {
    post_key(window, VK_ESCAPE, kScanEscape, true, true);
    game.frame(kInputColour, PresentWith::present);
    Sleep(30);
  }
  const DWORD held_for = GetTickCount() - escape_start;
  input = grace.input();
  post_key(window, VK_ESCAPE, kScanEscape, true, true);
  post_key(window, VK_ESCAPE, kScanEscape, false, false);
  frames(game, 2);
  const int escape_messages = g_seen.key_down[VK_ESCAPE] + g_seen.key_up[VK_ESCAPE];
  post_key(window, VK_ESCAPE, kScanEscape, true, false);
  post_key(window, VK_ESCAPE, kScanEscape, false, false);
  frames(game, 2);
  check(input.holder_owner == 0 && input.last_close_reason == GRACEUI_TEST_CLOSED_PLAYER && held_for >= 950 &&
            escape_messages == 0 && g_seen.key_down[VK_ESCAPE] == 1 && g_seen.key_up[VK_ESCAPE] == 1,
        "Escape held",
        "the holder ended (%s) after %lu ms of Escape held; Escape's messages reaching the game meanwhile: %d; the next "
        "press: %d down, %d up",
        reason_name(input.last_close_reason), static_cast<unsigned long>(held_for), escape_messages,
        g_seen.key_down[VK_ESCAPE], g_seen.key_up[VK_ESCAPE]);

  // 8. The menu key: with a panel holding input, the first press says "‹Mod› has the controls" and the second within
  // 2 s is the player's exit; with the menu holding it, one press closes it. The game never sees it.
  take(grace, game, 1, kPanelKind);
  g_seen = Seen{};
  const std::uint32_t notices = grace.input().notices;
  post_key(window, VK_F5, kScanF5, true, false);
  post_key(window, VK_F5, kScanF5, false, false);
  frames(game, 2);
  input = grace.input();
  const bool warned = input.notices == notices + 1 && input.holder_owner == 1;
  post_key(window, VK_F5, kScanF5, true, false);
  post_key(window, VK_F5, kScanF5, false, false);
  frames(game, 2);
  const GraceUiTestInput exited = grace.input();
  take(grace, game, 3, GRACEUI_TEST_KIND_MENU);
  post_key(window, VK_F5, kScanF5, true, false);
  post_key(window, VK_F5, kScanF5, false, false);
  frames(game, 2);
  input = grace.input();
  check(warned && exited.holder_owner == 0 && exited.last_close_reason == GRACEUI_TEST_CLOSED_PLAYER &&
            input.holder_owner == 0 && input.last_close_reason == GRACEUI_TEST_CLOSED_MENU_KEY &&
            g_seen.key_down[VK_F5] == 0 && g_seen.key_up[VK_F5] == 0,
        "menu key",
        "a panel: the first press %s, the second ended it (%s); the menu: one press ended it (%s); F5's messages "
        "reaching the game: %d",
        warned ? "warned" : "DID NOT WARN", reason_name(exited.last_close_reason), reason_name(input.last_close_reason),
        g_seen.key_down[VK_F5] + g_seen.key_up[VK_F5]);

  // 9. The opening press: K held as the holder takes input does nothing in it until released.
  inject_key('K', kScanK, true);
  settle();
  reads.keys();
  take(grace, game, 1, kPanelKind);
  frames(game, 2);
  const std::uint32_t inert = grace.input().imgui_keys_down;
  inject_key('K', kScanK, false);
  settle();
  frames(game, 2);
  inject_key('K', kScanK, true);
  settle();
  frames(game, 3);
  const std::uint32_t fresh = grace.input().imgui_keys_down;
  check(inert == 0 && fresh >= 1, "opening press",
        "K held as the panel took input: Dear ImGui saw %u key down; released and pressed again: %u", inert, fresh);

  // 10. Focus loss ends the holder and releases every key Dear ImGui saw held (K is still down).
  const HWND other = CreateWindowExW(0, L"GraceHarness", L"other", WS_OVERLAPPEDWINDOW, 700, 400, 200, 120, nullptr,
                                     nullptr, GetModuleHandleW(nullptr), nullptr);
  const std::uint32_t keys_before = grace.input().imgui_keys_down;
  const bool focused_before = GetFocus() == window && grace.input().holder_owner == 1;
  g_seen = Seen{};
  ShowWindow(other, SW_SHOW);  // a new window shown in front takes the activation and the focus
  SetForegroundWindow(other);
  SetFocus(other);
  pump_messages();
  frames(game, 3);
  input = grace.input();
  check(focused_before && keys_before >= 1 && input.holder_owner == 0 &&
            input.last_close_reason == GRACEUI_TEST_CLOSED_FOCUS_LOST && input.imgui_keys_down == 0 &&
            g_seen.kill_focus >= 1,
        "focus loss",
        "with a panel holding input and %u key down in Dear ImGui, the window lost the focus (WM_KILLFOCUS reached the "
        "game: %d): the holder ended (%s), and Dear ImGui sees %u key down",
        keys_before, g_seen.kill_focus, reason_name(input.last_close_reason), input.imgui_keys_down);
  inject_key('K', kScanK, false);
  settle();
  cursor_into(window);
  if (other != nullptr) {
    DestroyWindow(other);
  }
  pump_messages();
  frames(game, 3);

  // 11. A provider's danger: request_input answers not_now, and a holder ends (invariant 9).
  grace.set_world(GRACEUI_TEST_WORLD_DANGER);
  const GraceUiTestAnswer in_danger = grace.request(1, kPanelKind, GRACEUI_TEST_WANT_ALL);
  grace.set_world(0);
  take(grace, game, 1, kPanelKind);
  grace.set_world(GRACEUI_TEST_WORLD_DANGER);
  input = grace.input();
  grace.set_world(0);
  check(in_danger.answer == GRACEUI_TEST_NOT_NOW && in_danger.why == GRACEUI_TEST_NOT_NOW_DANGER &&
            input.holder_owner == 0 && input.last_close_reason == GRACEUI_TEST_CLOSED_DANGER,
        "danger", "request_input in danger: answer %u, reason %u; a holder when danger came: ended (%s)",
        in_danger.answer, in_danger.why, reason_name(input.last_close_reason));

  // 12. 2 s without an overlay frame ends the holder (the game reads input on, presenting nothing).
  frames(game, 3);
  take(grace, game, 1, kPanelKind);
  const DWORD quiet_start = GetTickCount();
  while (GetTickCount() - quiet_start < 4000 && grace.input().holder_owner != 0) {
    reads.keys();
    pump_messages();
    Sleep(100);
  }
  const DWORD quiet_for = GetTickCount() - quiet_start;
  input = grace.input();
  frames(game, 5);
  check(input.holder_owner == 0 && input.last_close_reason == GRACEUI_TEST_CLOSED_NO_RENDER && quiet_for >= 1900,
        "no render", "with no frame presented, the holder ended (%s) after %lu ms", reason_name(input.last_close_reason),
        static_cast<unsigned long>(quiet_for));

  // 13. The input half's own cost per message and per read, and no allocation in it or on the present thread, with a
  // holder's frames fed every frame.
  grace.reset_counters();
  for (int i = 0; i < 1000; ++i) {
    reads.keys();
    reads.mouse();
    read_pads(pads);
    PostMessageW(window, WM_MOUSEMOVE, 0, MAKELPARAM(i % 600, 100));
    if (i % 20 == 0) {
      pump_messages();
    }
  }
  pump_messages();
  const Spread idle_window = spread_ns(input_costs_of(grace, GRACEUI_TEST_COST_WINDOW));
  const Spread idle_dinput = spread_ns(input_costs_of(grace, GRACEUI_TEST_COST_DINPUT));
  const Spread idle_xinput = spread_ns(input_costs_of(grace, GRACEUI_TEST_COST_XINPUT));
  const GraceUiTestState idle_state = grace.state();

  // A holder's frames as a player types and moves the mouse: a move every frame, a key pressed or released and a
  // character every fourth (15 characters a second at 60 frames a second), the GPU idle before each frame as for
  // the render half's frame cost.
  take(grace, game, 1, kPanelKind);
  const auto busy_frame = [&](int i) {
    PostMessageW(window, WM_MOUSEMOVE, 0, MAKELPARAM(100 + i % 300, 120));
    if (i % 4 == 0) {
      PostMessageW(window, WM_CHAR, 'a' + i % 26, 1);
      post_key(window, 'J', 0x24, i % 8 == 0, false);
    }
    reads.keys();
    reads.mouse();
    read_pads(pads);
    game.frame(kInputColour, PresentWith::present);
    game.wait_idle();
  };
  for (int i = 0; i < 60; ++i) {
    busy_frame(i);
  }
  // The held figures in windows (D154): each kept at its least p99 across the windows run, the frames' and the input's.
  Spread held_window{1e9, 1e9};
  Spread held_dinput{1e9, 1e9};
  Spread held_xinput{1e9, 1e9};
  const auto least = [](Spread& kept, const Spread& now) {
    if (now.p99_us < kept.p99_us) {
      kept = now;
    }
  };
  bool held_events_kept = true;
  const CostWindows held_windows = cost_windows(grace, 1000.0, [&] {
    for (int i = 0; i < 300; ++i) {
      busy_frame(i);
    }
    least(held_window, spread_ns(input_costs_of(grace, GRACEUI_TEST_COST_WINDOW)));
    least(held_dinput, spread_ns(input_costs_of(grace, GRACEUI_TEST_COST_DINPUT)));
    least(held_xinput, spread_ns(input_costs_of(grace, GRACEUI_TEST_COST_XINPUT)));
    held_events_kept = held_events_kept && grace.input().events_dropped == 0;
  });
  const GraceUiTestState busy = held_windows.runs.back().after;
  const GraceUiTestState busy_before = held_windows.runs.back().before;
  input = grace.input();
  const Costs& held_frames = held_windows.best().costs;
  grace.release_input(1);
  frames(game, 2);
  check(idle_state.allocations == 0 && idle_state.frees == 0 && held_windows.allocations() == 0 && held_events_kept,
        "input allocations",
        "in the filter, the detours and the present thread: %llu allocations and %llu frees over 1000 reads and "
        "messages with no holder; %llu of either over %zu x %llu frames with a holder fed every frame; events "
        "dropped: %s",
        static_cast<unsigned long long>(idle_state.allocations), static_cast<unsigned long long>(idle_state.frees),
        static_cast<unsigned long long>(held_windows.allocations()), held_windows.runs.size(),
        static_cast<unsigned long long>(busy.frames_drawn - busy_before.frames_drawn),
        held_events_kept ? "none" : "SOME");
  check(idle_window.p99_us <= 50 && idle_dinput.p99_us <= 50 && idle_xinput.p99_us <= 50 && held_window.p99_us <= 50 &&
            held_dinput.p99_us <= 50 && held_xinput.p99_us <= 50,
        "input cost",
        "GraceUI's own work (budget: p99 50 us each, EST), median / p99 in us: with no holder, the window filter "
        "%.2f / %.2f per message, GetDeviceState %.2f / %.2f per read, XInputGetState %.2f / %.2f; with a holder, "
        "%.2f / %.2f, %.2f / %.2f, %.2f / %.2f",
        idle_window.median_us, idle_window.p99_us, idle_dinput.median_us, idle_dinput.p99_us, idle_xinput.median_us,
        idle_xinput.p99_us, held_window.median_us, held_window.p99_us, held_dinput.median_us, held_dinput.p99_us,
        held_xinput.median_us, held_xinput.p99_us);
  check(held_windows.every([](const CostWindow& w) { return w.costs.count >= 300; }) &&
            held_frames.own.p99_us <= 1000.0,
        "holder frame cost",
        "with a holder fed every frame and its cursor drawn, in %zu window(s) of 300 frames: GraceUI's own work median "
        "/ p99 in us: %s (budget: p99 1000 us, the least window's); in that window the whole detour median %.1f us, "
        "p99 %.1f us",
        held_windows.runs.size(), held_windows.text().c_str(), held_frames.total.median_us, held_frames.total.p99_us);

  // Hotkeys through ABI 1 (D155): two mods; a bare F11 and Ctrl+K fire once each, through poll, and never reach the
  // game, by DirectInput or as messages; K alone does; a taken default registers unbound; nothing fires while a holder
  // has input; a mod's hotkeys go with it.
  {
    const graceui::Api api(grace.table());
    GraceUiConnectAnswer first_answer{};
    GraceUiConnectAnswer second_answer{};
    api.connect(graceui::Mod{"harness-keys", "Harness keys", GRACEUI_VERSION_PACK(1, 0, 0), 0, "hotkeys"},
                first_answer);
    api.connect(graceui::Mod{"harness-keys-two", "Harness keys two", GRACEUI_VERSION_PACK(1, 0, 0), 0, "hotkeys"},
                second_answer);
    const GraceUiConsumer first = first_answer.consumer;
    const GraceUiConsumer second = second_answer.consumer;
    std::uint32_t f11 = 0;
    std::uint32_t chat = 0;
    std::uint32_t taken = 0;
    std::uint32_t unused = 0;
    const GraceUiStatus f11_status = api.register_hotkey(first, "debug-view", "Debug view", VK_F11, 0, f11);
    const GraceUiStatus chat_status = api.register_hotkey(first, "chat", "Chat", 'K', GRACEUI_MOD_CTRL, chat);
    const GraceUiStatus taken_status = api.register_hotkey(second, "debug-view", "Debug view", VK_F11, 0, taken);
    const GraceUiStatus escape_status = api.register_hotkey(first, "escape", "Escape", VK_ESCAPE, 0, unused);
    const GraceUiStatus again_status = api.register_hotkey(first, "chat", "Chat", 'L', 0, unused);
    const GraceUiStatus bad_action = api.register_hotkey(first, "Chat Two", "Chat", 'L', 0, unused);
    GraceUiHotkeyDesc chord{};
    chord.size = sizeof chord;
    chord.pad_chord = XINPUT_GAMEPAD_BACK | XINPUT_GAMEPAD_START;
    chord.action = "pad";
    chord.action_length = 3;
    chord.name = "Pad";
    chord.name_length = 3;
    const GraceUiStatus chord_status = grace.table()->register_hotkey(first, &chord, &unused);
    const bool unbound_logged = grace.logged("hotkey debug-view is unbound");
    const auto poll_all = [&](GraceUiConsumer mod, std::uint32_t& id, std::uint32_t& count) {
      std::uint32_t events = 0;
      GraceUiEvent event{};
      while (api.poll(mod, event) == GRACEUI_OK && event.kind == GRACEUI_EVENT_HOTKEY && events < 16) {
        id = event.hotkey_id;
        count += event.count;
        ++events;
      }
      return events;
    };
    std::uint32_t id = 0;
    std::uint32_t count = 0;
    std::uint32_t second_id = 0;
    std::uint32_t second_count = 0;
    const std::uint32_t nothing_yet = poll_all(first, id, count);

    // F11, bound with no modifier.
    cursor_into(window);
    reads.keys();
    g_seen = Seen{};
    inject_key(VK_F11, 0x57, true);
    settle();
    const bool f11_read = (reads.keys()[DIK_F11] & 0x80) != 0;
    inject_key(VK_F11, 0x57, false);
    settle();
    reads.keys();
    id = 0;
    count = 0;
    const std::uint32_t f11_events = poll_all(first, id, count);
    const bool f11_fired = f11_events == 1 && id == f11 && count == 1;
    const std::uint32_t second_events = poll_all(second, second_id, second_count);
    const int f11_messages = g_seen.key_down[VK_F11] + g_seen.key_up[VK_F11];

    // Ctrl+K: the hotkey's; K alone: the game's.
    g_seen = Seen{};
    inject_key(VK_CONTROL, 0x1D, true);
    settle();
    inject_key('K', kScanK, true);
    settle();
    const std::array<std::uint8_t, 256> chord_keys = reads.keys();
    const bool k_hidden = chord_keys[DIK_K] == 0 && (chord_keys[DIK_LCONTROL] & 0x80) != 0;
    inject_key('K', kScanK, false);
    settle();
    inject_key(VK_CONTROL, 0x1D, false);
    settle();
    reads.keys();
    id = 0;
    count = 0;
    const bool chat_fired = poll_all(first, id, count) == 1 && id == chat && count == 1;
    const int k_with_ctrl = g_seen.key_down['K'];
    g_seen = Seen{};
    inject_key('K', kScanK, true);
    settle();
    const bool k_read = (reads.keys()[DIK_K] & 0x80) != 0;
    inject_key('K', kScanK, false);
    settle();
    reads.keys();
    const int k_alone = g_seen.key_down['K'];
    id = 0;
    count = 0;
    const std::uint32_t after_k = poll_all(first, id, count);

    // A holder has input: hotkeys stand aside.
    const bool held = take(grace, game, 7, kPanelKind);
    inject_key(VK_F11, 0x57, true);
    settle();
    inject_key(VK_F11, 0x57, false);
    settle();
    reads.keys();
    grace.release_input(7);
    frames(game, 2);
    id = 0;
    count = 0;
    const std::uint32_t while_held = poll_all(first, id, count);

    // The first mod disconnects: its F11 goes, and F11 is the game's again (the second's stays unbound).
    api.disconnect(first);
    cursor_into(window);
    reads.keys();
    g_seen = Seen{};
    inject_key(VK_F11, 0x57, true);
    settle();
    const bool f11_free = (reads.keys()[DIK_F11] & 0x80) != 0;
    inject_key(VK_F11, 0x57, false);
    settle();
    reads.keys();
    const int f11_free_messages = g_seen.key_down[VK_F11];
    GraceUiEvent gone{};
    const GraceUiStatus gone_status = api.poll(first, gone);
    second_count = 0;
    const std::uint32_t second_after = poll_all(second, second_id, second_count);
    api.disconnect(second);
    check(first_answer.status == GRACEUI_OK && second_answer.status == GRACEUI_OK && api.has_cap("hotkeys") &&
              f11_status == GRACEUI_OK && chat_status == GRACEUI_OK && taken_status == GRACEUI_UNBOUND && taken != 0 &&
              unbound_logged && escape_status == GRACEUI_REFUSED && again_status == GRACEUI_REFUSED &&
              bad_action == GRACEUI_REFUSED && chord_status == GRACEUI_REFUSED && nothing_yet == 0 && !f11_read &&
              f11_fired && second_events == 0 && f11_messages == 0 && k_hidden && chat_fired && k_with_ctrl == 0 &&
              k_read && k_alone >= 1 && after_k == 0 && held && while_held == 0 && f11_free &&
              f11_free_messages >= 1 && gone_status == GRACEUI_NOT_CONNECTED && second_after == 0,
          "hotkeys",
          "two mods connected (%s, %s); F11 %s, Ctrl+K %s, F11 again by the second %s (unbound, logged: %s), Escape "
          "%s, an action again %s, an action not an id %s, a pad chord as a mask %s; F11 pressed: DirectInput %s, %u event(s) "
          "(%s), the second mod %u, its messages reaching the game %d; Ctrl+K: K %s from DirectInput, the hotkey %s, "
          "K's messages reaching the game %d; K alone: read %s, messages %d, events %u; with a holder (%s): %u "
          "event(s); after the first's disconnect: F11 read %s, messages %d, its poll %s, the second's events %u",
          status_name(first_answer.status), status_name(second_answer.status), status_name(f11_status),
          status_name(chat_status), status_name(taken_status), unbound_logged ? "yes" : "NO",
          status_name(escape_status), status_name(again_status), status_name(bad_action), status_name(chord_status),
          f11_read ? "SAW IT" : "did not see it", f11_events, f11_fired ? "fired once" : "NOT AS EXPECTED",
          second_events, f11_messages, k_hidden ? "hidden" : "NOT HIDDEN", chat_fired ? "fired once" : "DID NOT FIRE",
          k_with_ctrl, k_read ? "yes" : "NO", k_alone, after_k, held ? "granted" : "NOT GRANTED", while_held,
          f11_free ? "yes" : "NO", f11_free_messages, status_name(gone_status), second_after);
  }

  const GraceUiTestState state = grace.state();
  check(state.render_off == 0 && grace.input().input_off == 0 && state.hook_install_runs == 1, "input path",
        "the render path and input still on after every check; %llu presents, %llu frames drawn, %llu fed by a holder",
        static_cast<unsigned long long>(state.presents), static_cast<unsigned long long>(state.frames_drawn),
        static_cast<unsigned long long>(grace.input().frames_fed));

  // Last, as it is for the session: the render path turned off, as a fault turns it off (the review's L4). Nothing can
  // open a menu now, so input goes off with it: F5 reaches the game again, through DirectInput and as messages, and a
  // request is not now.
  take(grace, game, 7, kPanelKind);
  grace.turn_off_render();
  frames(game, 3);
  cursor_into(window);
  reads.keys();
  g_seen = Seen{};
  inject_key(VK_F5, kScanF5, true);
  settle();
  const bool f5_read = (reads.keys()[DIK_F5] & 0x80) != 0;
  inject_key(VK_F5, kScanF5, false);
  settle();
  reads.keys();
  const GraceUiTestAnswer after_off = grace.request(1, kPanelKind, GRACEUI_TEST_WANT_ALL);
  const GraceUiTestState off_state = grace.state();
  const GraceUiTestInput off_input = grace.input();
  check(off_state.render_off == 1 && off_input.input_off == 1 && off_input.holder_owner == 0 &&
            off_input.last_close_reason == GRACEUI_TEST_CLOSED_FAULT && f5_read && g_seen.key_down[VK_F5] >= 1 &&
            after_off.answer == GRACEUI_TEST_NOT_NOW,
        "render off",
        "the render path off (%u), input off with it (%u), its holder ended (%s); F5 read by DirectInput: %s, its "
        "messages reaching the game: %d; a request %s",
        off_state.render_off, off_input.input_off, reason_name(off_input.last_close_reason), f5_read ? "yes" : "no",
        g_seen.key_down[VK_F5], after_off.answer == GRACEUI_TEST_NOT_NOW ? "not now" : "answered otherwise");
  grace.print_log();
}

// ---- An ANSI game window: its character messages carry bytes in the keyboard's code page, a double-byte character in
// two of them, or whole in WM_IME_CHAR; the filter joins and decodes them before Dear ImGui sees them.

void run_input_ansi(const std::wstring& dll) {
  g_ansi = true;
  Game game(false);
  const HWND window = game.window();
  SetForegroundWindow(window);
  SetFocus(window);
  pump_messages();
  GraceUi grace;
  if (!grace.load(dll)) {
    fatal("graceui.dll did not load, or lacks the test exports");
  }
  start_host(game, grace);
  grace.set_panel(1);
  frames(game, 30);
  until_atlas(game, grace);
  GraceUiTestInput input = grace.input();
  const bool ansi = input.window_filter == 1 && input.window_unicode == 0 && IsWindowUnicode(window) == FALSE;
  const bool granted = take(grace, game, 1, kPanelKind);
  grace.reset_counters();
  g_seen = Seen{};
  grace.set_code_page(1252);
  PostMessageA(window, WM_CHAR, 'a', 1);
  PostMessageA(window, WM_CHAR, 0xE9, 1);  // é in Windows-1252
  frames(game, 4);
  grace.set_code_page(932);
  PostMessageA(window, WM_CHAR, 0x82, 1);  // あ in Shift-JIS, a lead byte and a trail byte in two messages
  PostMessageA(window, WM_CHAR, 0xA0, 1);
  frames(game, 4);
  SendMessageA(window, WM_IME_CHAR, 0x82A2, 1);  // い, whole, as an IME sends it (the lead byte high)
  SendMessageA(window, WM_UNICHAR, 0x1F600, 0);
  frames(game, 4);
  // UTF-8 as the ANSI code page (Windows' "use Unicode UTF-8" setting, the review's L13): each character's bytes in
  // messages of their own, joined: é in two, € in three, U+1F642 in four, and a sequence cut short by an 'x'.
  grace.set_code_page(65001);
  for (const unsigned byte : {0xC3u, 0xA9u, 0xE2u, 0x82u, 0xACu, 0xF0u, 0x9Fu, 0x99u, 0x82u, 0xE2u, 0x82u, 0x78u}) {
    PostMessageA(window, WM_CHAR, byte, 1);
  }
  frames(game, 4);
  grace.set_code_page(0);
  const std::vector<std::uint32_t> got = chars_of(grace);
  const std::vector<std::uint32_t> want = {'a', 0xE9, 0x3042, 0x3044, 0x1F600, 0xE9, 0x20AC, 0x1F642, 0xFFFD, 'x'};
  input = grace.input();
  check(ansi && granted && got == want && g_seen.chars == 0, "ANSI characters",
        "an ANSI window, filtered as one (%s); in Windows-1252, Shift-JIS and UTF-8, Dear ImGui received %s (wanted "
        "%s); character messages reaching the game: %d",
        ansi ? "yes" : "NO", code_points(got).c_str(), code_points(want).c_str(), g_seen.chars);
  grace.release_input(1);
  grace.print_log();
}

// ---- S10.4.b: ABI 1's table, connect and notices; the example mod; two copies; the anti-cheat check (D131 to D136).

constexpr Colour kAbiColour{24, 48, 72};
constexpr Colour kAntiCheatColour{64, 24, 48};

// A connect request as a mod fills it.
GraceUiConnectRequest request_for(const char* id, std::uint32_t floor = GRACEUI_VERSION_PACK(0, 1, 0),
                                  const char* name = "An invented mod", const char* caps = "notices") {
  GraceUiConnectRequest request{};
  request.size = sizeof request;
  request.abi_minor = GRACEUI_ABI1_MINOR;
  request.version = GRACEUI_VERSION_PACK(2, 3, 4);
  request.floor = floor;
  request.id = id;
  request.id_length = std::strlen(id);
  request.name = name;
  request.name_length = std::strlen(name);
  request.caps = caps;
  request.caps_length = std::strlen(caps);
  return request;
}

struct Connected {
  GraceUiStatus status = GRACEUI_FAULT;
  GraceUiConnectAnswer answer{};
};

Connected connect(const GraceUiApi1* table, const GraceUiConnectRequest& request) {
  Connected out;
  out.answer.size = sizeof out.answer;
  out.status = table->connect(&request, &out.answer);
  return out;
}

GraceUiStatus post(const GraceUiApi1* table, GraceUiConsumer consumer, const char* text,
                   std::uint32_t tone = GRACEUI_TONE_NORMAL, std::uint32_t key = 0, std::uint32_t duration_ms = 0) {
  GraceUiNotice notice{};
  notice.size = sizeof notice;
  notice.tone = tone;
  notice.key = key;
  notice.duration_ms = duration_ms;
  notice.text = text;
  notice.text_length = std::strlen(text);
  return table->notice(consumer, &notice);
}

const char* status_name(GraceUiStatus status) {
  switch (status) {
    case GRACEUI_OK: return "ok";
    case GRACEUI_TOO_OLD: return "too_old";
    case GRACEUI_DUPLICATE_ID: return "duplicate_id";
    case GRACEUI_INACTIVE: return "inactive";
    case GRACEUI_REFUSED: return "refused";
    case GRACEUI_NOT_CONNECTED: return "not_connected";
    case GRACEUI_NOT_YET: return "not_yet";
    case GRACEUI_FULL: return "full";
    case GRACEUI_FAULT: return "fault";
    case GRACEUI_NOT_READY: return "not_ready";
    case GRACEUI_TOO_LATE: return "too_late";
    case GRACEUI_UNBOUND: return "unbound";
    case GRACEUI_UNAVAILABLE: return "unavailable";
    default: return "UNKNOWN";
  }
}

// What the sixteen slots after connect, disconnect and notice answer for `consumer`, in the table's order, each called
// with empty arguments: for a handle that names nobody, not connected; for a mod while GraceUI is inactive, inactive.
std::vector<GraceUiStatus> unbuilt_answers(const GraceUiApi1* table, GraceUiConsumer consumer) {
  std::uint64_t id64 = 0;
  std::uint32_t id32 = 0;
  GraceUiTextureDesc texture{};
  texture.size = sizeof texture;
  GraceUiFaceDesc face{};
  face.size = sizeof face;
  GraceUiGlyphTable glyphs{};
  glyphs.size = sizeof glyphs;
  GraceUiPanelDesc panel{};
  panel.size = sizeof panel;
  GraceUiDrawList list{};
  list.size = sizeof list;
  GraceUiInputRequest input{};
  input.size = sizeof input;
  GraceUiInputAnswer input_answer{};
  input_answer.size = sizeof input_answer;
  GraceUiHotkeyDesc hotkey{};
  hotkey.size = sizeof hotkey;
  GraceUiWorldState world{};
  world.size = sizeof world;
  GraceUiEvent event{};
  event.size = sizeof event;
  return {table->register_pages(consumer, nullptr),
          table->publish(consumer, nullptr, 0),
          table->poll(consumer, &event),
          table->answer(consumer, 0, nullptr, 0),
          table->register_texture(consumer, &texture, &id64),
          table->register_face(consumer, &face, &id32),
          table->glyph_table(consumer, 1, &glyphs),
          table->create_panel(consumer, &panel, &id64),
          table->submit(consumer, 1, &list),
          table->show_panel(consumer, 1),
          table->hide_panel(consumer, 1),
          table->request_input(consumer, &input, &input_answer),
          table->release_input(consumer),
          table->register_hotkey(consumer, &hotkey, &id32),
          table->set_world_state(consumer, &world),
          table->log(consumer, GRACEUI_LOG_INFO, "invented", 8)};
}

// The one slot GraceUI 0.2 still only declares, log: not yet (the bridge protocol's three are built, D169).
// The bridge protocol's three with nothing to read: refused, before anything else (D169).
std::vector<GraceUiStatus> protocol_nulls(const GraceUiApi1* table, GraceUiConsumer consumer) {
  return {table->register_pages(consumer, nullptr), table->publish(consumer, nullptr, 0),
          table->answer(consumer, 0, nullptr, 0)};
}

// "16 slots: not_yet", or each slot's answer where they differ.
std::string answers_text(const std::vector<GraceUiStatus>& answers) {
  bool same = true;
  for (const GraceUiStatus answer : answers) {
    same = same && answer == answers.front();
  }
  if (same && !answers.empty()) {
    return std::to_string(answers.size()) + " slots: " + status_name(answers.front());
  }
  std::string text;
  for (const GraceUiStatus answer : answers) {
    text += (text.empty() ? "" : ",") + std::string(status_name(answer));
  }
  return text;
}

bool all_answer(const std::vector<GraceUiStatus>& answers, GraceUiStatus want) {
  return !answers.empty() && std::all_of(answers.begin(), answers.end(), [&](GraceUiStatus s) { return s == want; });
}

// Presents frames (every 20 ms) until `done` holds, for at most `ms`; answers whether it held.
template <class Done>
bool present_until(Game* game, Colour clear, int ms, Done done) {
  for (int waited = 0; waited <= ms; waited += 20) {
    if (done()) {
      return true;
    }
    if (game != nullptr) {
      game->frame(clear, PresentWith::present);
    }
    Sleep(20);
  }
  return done();
}

// The example mod's connection and notice as GraceUI holds them: its id, and the notice's text ("" if none).
bool example_connected(const GraceUi& grace, std::string& notice_text, std::uint32_t& owner) {
  for (const GraceUiTestConsumer& consumer : grace.consumers()) {
    if (std::string_view(consumer.id) != "hello-notice") {
      continue;
    }
    owner = consumer.owner;
    for (const GraceUiTestNotice& notice : grace.notices()) {
      if (notice.owner == consumer.owner) {
        notice_text = notice.text;
        return true;
      }
    }
  }
  return false;
}

// The look at which the example found GraceUI, from its notice ("... at look N."); 0 if it does not say.
unsigned look_of(const std::string& text) {
  const std::size_t at = text.rfind("at look ");
  return at == std::string::npos ? 0u : static_cast<unsigned>(std::strtoul(text.c_str() + at + 8, nullptr, 10));
}

std::wstring example_path() { return folder_of_this_program() + L"hello-notice.dll"; }

// GraceUI's own topic `topic`, read until `until` holds (defined with the Mods page's steps).
grace::protocol::Json own_topic(Game& game, const GraceUi& grace, const char* topic,
                                const std::function<bool(const grace::protocol::Json&)>& until);

void run_abi(const std::wstring& dll) {
  Game game(false);
  std::string why;

  // 1. The example mod, loaded before GraceUI: its own thread looks for GraceUI every 250 ms (graceui-sys), finds it by
  // name once it is loaded, and its request is the first, so it starts the host.
  if (LoadLibraryW(example_path().c_str()) == nullptr) {
    fatal("hello-notice.dll did not load");
  }
  present_until(&game, kAbiColour, 800, [] { return false; });  // three of its looks, or more, find nothing
  GraceUi grace;
  if (!grace.load(dll)) {
    fatal("graceui.dll did not load, or lacks the test exports");
  }
  std::string example_text;
  std::uint32_t example_owner = 0;
  const bool example_seen =
      present_until(&game, kAbiColour, 10000, [&] { return example_connected(grace, example_text, example_owner); });
  const GraceUiTestState started = grace.state();
  const GraceUiApi1* table = start_host(game, grace);
  const std::vector<GraceUiTestConsumer> consumers = grace.consumers();
  const bool example_as_named = consumers.size() == 1 && std::string_view(consumers[0].name) == "Hello notice" &&
                                consumers[0].version == GRACEUI_VERSION_PACK(1, 0, 0) &&
                                consumers[0].floor == GRACEUI_VERSION_PACK(0, 1, 0) &&
                                std::string_view(consumers[0].caps) == "notices";
  check(example_seen && example_as_named && started.init_threads_started == 1 &&
            example_text.find("GraceUI " + version_words(kBuildVersion) + ", found by name") != std::string::npos &&
            look_of(example_text) >= 2,
        "example mod",
        "hello-notice.dll, loaded before GraceUI, %s (%zu mod connected, as it names itself: %s), and its request "
        "started the host (%u init thread before ours); its notice: \"%s\"",
        example_seen ? "connected through graceui-sys" : "DID NOT CONNECT", consumers.size(),
        example_as_named ? "yes" : "NO", started.init_threads_started, example_text.c_str());

  // The hooks are in, but the renderer warms up over the frames that follow (D116, D117): the notice is drawn once it is.
  Frame frame;
  bool ok = false;
  int frames_until_seen = 0;
  for (int i = 1; i <= 60 && !ok; ++i) {
    frame = game.frame_and_read(kAbiColour, PresentWith::present);
    ok = notices_drawn(frame, kAbiColour, {GRACEUI_TONE_NORMAL}, false, why);
    frames_until_seen = i;
  }
  check(ok, "example's notice", "on the game's frame, in frame %d after the hooks, with nothing else drawn: %s",
        frames_until_seen, why.c_str());

  // 2. The table: ABI 1 only, the size this header gives it, and the one cap GraceUI 0.1 provides.
  const std::uint32_t version = grace.version();
  const bool only_major_1 = grace.request_api(0) == nullptr && grace.request_api(2) == nullptr &&
                            grace.request_api(0xFFFFFFFFu) == nullptr && grace.table() == table;
  const graceui::Api api(table);
  const bool caps_ok = api.has_cap(GRACEUI_CAP_NOTICES) && api.has_cap(GRACEUI_CAP_PANELS) &&
                       api.has_cap(GRACEUI_CAP_TEXTURES) && api.has_cap(GRACEUI_CAP_FACES) &&
                       api.has_cap(GRACEUI_CAP_INPUT) && api.has_cap(GRACEUI_CAP_WORLD_STATE) &&
                       api.has_cap(GRACEUI_CAP_HOTKEYS) && api.has_cap(GRACEUI_CAP_PAGES) &&
                       api.has_cap(GRACEUI_CAP_HOLDER_EVENTS) && api.has_cap(GRACEUI_CAP_DISPLAY) &&
                       api.has_cap(GRACEUI_CAP_LOG) &&  // since ABI 1.14 (D323)
                       !api.has_cap("Panels") &&
                       !api.has_cap("") &&
                       !api.has_cap("Notices") && table->has_cap(nullptr, 0) == 0 && table->has_cap(nullptr, 7) == 0;
  bool slots_present = true;
  for (std::size_t offset = offsetof(GraceUiApi1, has_cap); offset < sizeof(GraceUiApi1); offset += sizeof(void*)) {
    void* slot = nullptr;
    std::memcpy(&slot, reinterpret_cast<const unsigned char*>(table) + offset, sizeof slot);
    slots_present = slots_present && slot != nullptr;
  }
  check(table->size == sizeof(GraceUiApi1) && table->abi_minor == GRACEUI_ABI1_MINOR &&
            table->graceui_version == version && table->reserved == 0 && only_major_1 && caps_ok && slots_present &&
            GRACEUI_API1_COVERS(table, log),
        "table",
        "%u bytes (this header's %zu), ABI 1.%u, GraceUI %u.%u.%u; every one of the 20 slots %s; majors 0, 2 and "
        "0xFFFFFFFF %s; has_cap: notices, panels, textures, faces, input, world-state, hotkeys, pages, holder-events, "
        "display and log yes, \"Panels\", \"\", \"Notices\" and a null name %s",
        table->size, sizeof(GraceUiApi1), table->abi_minor, GRACEUI_VERSION_MAJOR(table->graceui_version),
        GRACEUI_VERSION_MINOR(table->graceui_version), GRACEUI_VERSION_PATCH(table->graceui_version),
        slots_present ? "set" : "NOT SET", only_major_1 ? "answered null" : "ANSWERED A TABLE",
        caps_ok ? "no" : "NOT AS EXPECTED");

  // graceui-sys finds the loaded graceui.dll by its name, and calls it installed (D164; EldenNet's part 12 found the
  // by-name branch left installed at 0).
  GraceUiSysFound by_name{};
  by_name.size = sizeof by_name;
  const GraceUiApi1* named = graceui_sys_find(0, 0, &by_name);
  check(named == table && by_name.how == GRACEUI_SYS_BY_NAME && by_name.installed == 1 && by_name.attempts == 1,
        "found by name", "graceui-sys: %s, how %u, installed %u, after %u look(s)",
        named == table ? "this table" : "ANOTHER ANSWER", by_name.how, by_name.installed, by_name.attempts);

  // 3. connect's answers, across versions and ids: ok, duplicate_id, too_old naming both versions, refused naming why.
  struct Case {
    const char* what;
    GraceUiConnectRequest request;
    GraceUiStatus status;
    std::uint32_t reason;
  };
  const std::string long_id(33, 'a');
  const std::string long_name(65, 'n');
  const std::vector<Case> cases = {
      {"a new id", request_for("abi-alpha"), GRACEUI_OK, 0},
      {"the same id again", request_for("abi-alpha"), GRACEUI_DUPLICATE_ID, 0},
      {"the example's id", request_for("hello-notice"), GRACEUI_DUPLICATE_ID, 0},
      {"floor 0 (any)", request_for("abi-any", 0), GRACEUI_OK, 0},
      {"floor 0.0.1", request_for("abi-older", GRACEUI_VERSION_PACK(0, 0, 1)), GRACEUI_OK, 0},
      {"floor 0.1.0", request_for("abi-low"), GRACEUI_OK, 0},
      {"floor this version", request_for("abi-same", kBuildVersion), GRACEUI_OK, 0},
      {"floor the next patch", request_for("abi-patch", kNextPatch), GRACEUI_TOO_OLD, 0},
      {"floor the next minor", request_for("abi-minor", kNextMinor), GRACEUI_TOO_OLD, 0},
      {"floor the next major", request_for("abi-major", kNextMajor), GRACEUI_TOO_OLD, 0},
      {"id \"ab\"", request_for("ab"), GRACEUI_REFUSED, GRACEUI_REFUSED_ID},
      {"id \"Abi-Upper\"", request_for("Abi-Upper"), GRACEUI_REFUSED, GRACEUI_REFUSED_ID},
      {"an id of 33 bytes", request_for(long_id.c_str()), GRACEUI_REFUSED, GRACEUI_REFUSED_ID},
      {"id \"abi_under\"", request_for("abi_under"), GRACEUI_REFUSED, GRACEUI_REFUSED_ID},
      {"an empty name", request_for("abi-name", 0, ""), GRACEUI_REFUSED, GRACEUI_REFUSED_NAME},
      {"a name not UTF-8", request_for("abi-name", 0, "bad \xC3"), GRACEUI_REFUSED, GRACEUI_REFUSED_NAME},
      {"a name of 65 bytes", request_for("abi-name", 0, long_name.c_str()), GRACEUI_REFUSED, GRACEUI_REFUSED_NAME},
      {"caps with two spaces", request_for("abi-caps", 0, "Invented", "notices  panels"), GRACEUI_REFUSED,
       GRACEUI_REFUSED_CAPS},
  };
  std::string wrong;
  std::vector<GraceUiConsumer> handles;
  GraceUiConnectAnswer too_old{};
  for (const Case& c : cases) {
    const Connected got = connect(table, c.request);
    const bool handle_ok = (got.status == GRACEUI_OK) == (got.answer.consumer != 0);
    if (got.status != c.status || got.answer.status != c.status || got.answer.reason != c.reason || !handle_ok ||
        got.answer.graceui_version != version || got.answer.abi_minor != GRACEUI_ABI1_MINOR) {
      wrong += std::string(wrong.empty() ? "" : "; ") + c.what + " answered " + status_name(got.status) + " (reason " +
               std::to_string(got.answer.reason) + ")";
    }
    if (got.status == GRACEUI_OK) {
      handles.push_back(got.answer.consumer);
    }
    if (c.status == GRACEUI_TOO_OLD && c.request.floor == kNextMinor) {
      too_old = got.answer;
    }
  }
  // The arguments themselves: a null request, one below its first size, and an answer GraceUI cannot write.
  GraceUiConnectRequest undersized = request_for("abi-small");
  undersized.size = 60;
  Connected null_request;
  null_request.answer.size = sizeof null_request.answer;
  null_request.status = table->connect(nullptr, &null_request.answer);
  const Connected small_request = connect(table, undersized);
  const GraceUiConnectRequest unanswered = request_for("abi-unanswered");
  const GraceUiStatus null_answer = table->connect(&unanswered, nullptr);
  GraceUiConnectAnswer short_answer{};
  short_answer.size = 16;
  short_answer.reason = 0xABCDu;
  const GraceUiStatus short_status = table->connect(&unanswered, &short_answer);
  const bool arguments_ok = null_request.status == GRACEUI_REFUSED &&
                            null_request.answer.reason == GRACEUI_REFUSED_ARGUMENT &&
                            small_request.status == GRACEUI_REFUSED &&
                            small_request.answer.reason == GRACEUI_REFUSED_ARGUMENT && null_answer == GRACEUI_REFUSED &&
                            short_status == GRACEUI_REFUSED && short_answer.reason == 0xABCDu;
  std::string too_old_notice;
  const std::string needs =
      "needs GraceUI " + version_words(kNextMinor) + " or newer; this is GraceUI " + version_words(kBuildVersion);
  for (const GraceUiTestNotice& notice : grace.notices()) {
    if (notice.owner == 0 && std::strstr(notice.text, needs.c_str())) {
      too_old_notice = notice.text;
    }
  }
  check(wrong.empty() && arguments_ok && too_old.graceui_version == version &&
            too_old.floor == kNextMinor && too_old_notice.rfind("An invented mod needs", 0) == 0 &&
            grace.logged(("abi-minor " + needs).c_str()),
        "connect answers",
        "%zu requests answered as they should%s%s; a null request, one of 60 bytes, a null answer and one of 16 bytes "
        "%s; too_old named GraceUI %u.%u.%u and the floor %u.%u.%u, GraceUI's notice \"%s\" and its log line %s",
        cases.size(), wrong.empty() ? "" : ", but: ", wrong.c_str(), arguments_ok ? "refused, writing nothing they "
        "should not" : "NOT AS EXPECTED", GRACEUI_VERSION_MAJOR(too_old.graceui_version),
        GRACEUI_VERSION_MINOR(too_old.graceui_version), GRACEUI_VERSION_PATCH(too_old.graceui_version),
        GRACEUI_VERSION_MAJOR(too_old.floor), GRACEUI_VERSION_MINOR(too_old.floor),
        GRACEUI_VERSION_PATCH(too_old.floor), too_old_notice.c_str(),
        grace.logged(("abi-minor " + needs).c_str()) ? "written" : "MISSING");
  for (const GraceUiConsumer handle : handles) {
    table->disconnect(handle);
  }
  grace.clear_notices();

  // 4. Struct sizes, each way round (D73): a newer mod's larger request and answer, read and written as far as this
  // GraceUI knows them and no further.
  struct NewerRequest {
    GraceUiConnectRequest base;
    unsigned char later[16];
  };
  struct NewerAnswer {
    GraceUiConnectAnswer base;
    unsigned char later[16];
  };
  NewerRequest newer{};
  newer.base = request_for("abi-newer");
  newer.base.size = sizeof newer;
  std::memset(newer.later, 0xAB, sizeof newer.later);
  NewerAnswer bigger{};
  bigger.base.size = sizeof bigger;
  std::memset(bigger.later, 0xCD, sizeof bigger.later);
  const GraceUiStatus newer_status = table->connect(&newer.base, &bigger.base);
  const bool later_untouched =
      std::all_of(std::begin(bigger.later), std::end(bigger.later), [](unsigned char b) { return b == 0xCD; });
  check(newer_status == GRACEUI_OK && bigger.base.status == GRACEUI_OK && bigger.base.consumer != 0 &&
            bigger.base.size == sizeof bigger && later_untouched,
        "struct sizes",
        "a request of %zu bytes (this header's 64, then 16 a later one adds) answered %s; an answer of %zu bytes was "
        "written to its 32 bytes and %s past them",
        sizeof newer, status_name(newer_status), sizeof bigger, later_untouched ? "not" : "ALSO");
  table->disconnect(bigger.base.consumer);

  // 5. Two mods connecting in either order: each is connected with its own handle, and each one's notice shows.
  std::string orders;
  bool orders_ok = true;
  for (const bool alpha_first : {true, false}) {
    const char* first_id = alpha_first ? "abi-alpha" : "abi-beta";
    const char* second_id = alpha_first ? "abi-beta" : "abi-alpha";
    const Connected first = connect(table, request_for(first_id));
    const Connected second = connect(table, request_for(second_id));
    const GraceUiStatus first_notice = post(table, first.answer.consumer, "The first mod's notice.", GRACEUI_TONE_DANGER);
    const GraceUiStatus second_notice =
        post(table, second.answer.consumer, "The second mod's notice.", GRACEUI_TONE_WARNING);
    for (int i = 0; i < 3; ++i) {
      frame = game.frame_and_read(kAbiColour, PresentWith::present);
    }
    std::string drawn;
    const bool both_drawn = notices_drawn(frame, kAbiColour, {GRACEUI_TONE_DANGER, GRACEUI_TONE_WARNING}, false, drawn);
    const GraceUiStatus first_gone = table->disconnect(first.answer.consumer);
    const GraceUiStatus second_gone = table->disconnect(second.answer.consumer);
    for (int i = 0; i < 3; ++i) {
      frame = game.frame_and_read(kAbiColour, PresentWith::present);
    }
    const bool withdrawn = notice_boxes(frame).empty();
    const bool order_ok = first.status == GRACEUI_OK && second.status == GRACEUI_OK &&
                          first.answer.consumer != second.answer.consumer && first_notice == GRACEUI_OK &&
                          second_notice == GRACEUI_OK && both_drawn && first_gone == GRACEUI_OK &&
                          second_gone == GRACEUI_OK && withdrawn;
    orders_ok = orders_ok && order_ok;
    orders += std::string(orders.empty() ? "" : "; ") + first_id + " then " + second_id + ": " +
              status_name(first.status) + ", " + status_name(second.status) + ", " + drawn +
              (withdrawn ? ", gone once both disconnected" : ", NOT GONE after the disconnects");
  }
  check(orders_ok, "two consumers", "%s", orders.c_str());

  // 6. A handle after its disconnect names nobody; the id is free again, under a new handle.
  const Connected gone = connect(table, request_for("abi-gone"));
  const GraceUiStatus disconnected = table->disconnect(gone.answer.consumer);
  const GraceUiStatus twice = table->disconnect(gone.answer.consumer);
  const GraceUiStatus stale_notice = post(table, gone.answer.consumer, "Too late.");
  const std::vector<GraceUiStatus> stale_slots = unbuilt_answers(table, gone.answer.consumer);
  const Connected back = connect(table, request_for("abi-gone"));
  const GraceUiStatus still_stale = post(table, gone.answer.consumer, "Still too late.");
  check(gone.status == GRACEUI_OK && disconnected == GRACEUI_OK && twice == GRACEUI_NOT_CONNECTED &&
            stale_notice == GRACEUI_NOT_CONNECTED && all_answer(stale_slots, GRACEUI_NOT_CONNECTED) &&
            back.status == GRACEUI_OK && back.answer.consumer != gone.answer.consumer &&
            still_stale == GRACEUI_NOT_CONNECTED,
        "disconnect",
        "disconnected (%s), then again: %s; the old handle's notice: %s, its other slots: %s; the id again: %s, "
        "under %s handle, and the old one still %s",
        status_name(disconnected), status_name(twice), status_name(stale_notice), answers_text(stale_slots).c_str(),
        status_name(back.status), back.answer.consumer != gone.answer.consumer ? "a new" : "THE SAME",
        status_name(still_stale));
  table->disconnect(back.answer.consumer);

  // 7. Every slot built since ABI 1.14, log the last (D323): the protocol's three refuse nothing to read; every slot
  // after notice answers "not connected" to a handle that names nobody.
  const Connected waiting = connect(table, request_for("abi-waiting"));
  const std::vector<GraceUiStatus> nulls = protocol_nulls(table, waiting.answer.consumer);
  const std::vector<GraceUiStatus> nobody = unbuilt_answers(table, 0);
  check(all_answer(nulls, GRACEUI_REFUSED) && all_answer(nobody, GRACEUI_NOT_CONNECTED) && nobody.size() == 16,
        "every slot built", "a connected mod: the protocol's three with nothing to read %s; a handle of 0: %s",
        answers_text(nulls).c_str(), answers_text(nobody).c_str());

  // 7b. log (ABI 1.14, D323): a mod's line in GraceUI's log under its id and level, one line a call; refused for an
  // unknown level or a text empty, too long or not UTF-8; past 32 at once FULL, and the next line taken after the
  // budget refills says how many were dropped.
  {
    const GraceUiConsumer me = waiting.answer.consumer;
    const bool cap = table->has_cap(GRACEUI_CAP_LOG, std::strlen(GRACEUI_CAP_LOG)) == 1;
    const GraceUiStatus info = table->log(me, GRACEUI_LOG_INFO, "the lamps are lit", 17);
    const GraceUiStatus two = table->log(me, GRACEUI_LOG_WARNING, "one\ntwo", 7);
    const std::string long_text(4097, 'x');
    const GraceUiStatus refused_level = table->log(me, 3, "x", 1);
    const GraceUiStatus refused_utf8 = table->log(me, GRACEUI_LOG_INFO, "bad \xC3", 5);
    const GraceUiStatus refused_long = table->log(me, GRACEUI_LOG_INFO, long_text.c_str(), long_text.size());
    const GraceUiStatus refused_null = table->log(me, GRACEUI_LOG_INFO, nullptr, 4);
    const GraceUiStatus refused_empty = table->log(me, GRACEUI_LOG_INFO, "", 0);
    frames(game, 2);  // GraceUI's thread drains the ring at its wakes
    const bool written = grace.logged("abi-waiting info: the lamps are lit") &&
                         grace.logged("abi-waiting warning: one two");
    // The same lines as rows of GraceUI › Log's stream (D328), "GraceUI: " left off, each with its seq and time.
    const auto on_page = [](const grace::protocol::Json& body, const char* line) {
      if (!body.is_object() || !body.contains("rows") || !body["rows"].is_array()) {
        return false;
      }
      for (const grace::protocol::Json& row : body["rows"]) {
        if (row.value("line", std::string()) == line && row.contains("seq") &&
            row.value("time", std::string()).size() == 19) {  // "2026-12-25 19:46:37" (D465)
          return true;
        }
      }
      return false;
    };
    const grace::protocol::Json log_rows = own_topic(game, grace, "graceui.log", [&](const grace::protocol::Json& b) {
      return on_page(b, "abi-waiting warning: one two");
    });
    const bool paged = on_page(log_rows, "abi-waiting info: the lamps are lit") &&
                       on_page(log_rows, "abi-waiting warning: one two");
    // Two lines taken: 30 more pass, then the rest of a burst of 40 is FULL.
    int passed = 0;
    int full = 0;
    for (int i = 0; i < 40; ++i) {
      const std::string text = "burst line " + std::to_string(i);
      const GraceUiStatus s = table->log(me, GRACEUI_LOG_INFO, text.c_str(), text.size());
      passed += s == GRACEUI_OK ? 1 : 0;
      full += s == GRACEUI_FULL ? 1 : 0;
    }
    Sleep(1300);  // the budget earns ten lines back
    const GraceUiStatus later = table->log(me, GRACEUI_LOG_ERROR, "after the burst", 15);
    frames(game, 2);
    Sleep(50);
    frames(game, 2);
    const bool dropped_said = grace.logged("abi-waiting: 10 of its log lines were dropped") &&
                              grace.logged("abi-waiting error: after the burst");
    // D352: a line is judged whole before it is cut, so an address that the cut would split ("someone@example.o...")
    // is left out; and a cut line keeps its mark, the line made to the room GraceUI's log keeps.
    const std::string split = std::string(110, 'x') + " someone" + "@" + "example.org";
    const std::string plain(200, 'y');
    const GraceUiStatus split_status = table->log(me, GRACEUI_LOG_INFO, split.c_str(), split.size());
    const GraceUiStatus plain_status = table->log(me, GRACEUI_LOG_INFO, plain.c_str(), plain.size());
    frames(game, 2);
    Sleep(50);
    frames(game, 2);
    const bool split_left_out = grace.logged("abi-waiting: a line that named a place on this PC, an address, a "
                                             "SteamID or a key was left out") &&
                                !grace.logged("someone@");
    const bool cut_marked = grace.logged((std::string(20, 'y') + "\xE2\x80\xA6").c_str());
    check(cap && info == GRACEUI_OK && two == GRACEUI_OK && refused_level == GRACEUI_REFUSED &&
              refused_utf8 == GRACEUI_REFUSED && refused_long == GRACEUI_REFUSED && refused_null == GRACEUI_REFUSED &&
              refused_empty == GRACEUI_REFUSED && written && paged && passed == 30 && full == 10 &&
              later == GRACEUI_OK && dropped_said && split_status == GRACEUI_OK && plain_status == GRACEUI_OK &&
              split_left_out && cut_marked,
          "log",
          "cap %s; two lines %s, %s, %s in GraceUI's log and %s on its Log page; refused: a level of 3 %s, not UTF-8 "
          "%s, 4097 bytes %s, null %s, empty %s; a burst of 40: %d passed, %d full; a second later %s, the drop %s; "
          "an address split by the cut %s (%s); a long line %s (%s)",
          cap ? "named" : "NOT NAMED", status_name(info), status_name(two), written ? "both" : "NOT",
          paged ? "both" : "NOT",
          status_name(refused_level), status_name(refused_utf8), status_name(refused_long), status_name(refused_null),
          status_name(refused_empty), passed, full, status_name(later),
          dropped_said ? "said, and the line written" : "NOT SAID", split_left_out ? "left out" : "NOT LEFT OUT",
          status_name(split_status), cut_marked ? "cut with its mark" : "NOT MARKED", status_name(plain_status));
  }

  // 8. Notices: replaced in place by key, withdrawn by an empty text, timed, bounded, and refused when they should be.
  const GraceUiConsumer mod = waiting.answer.consumer;
  std::string steps;
  bool notices_ok = true;
  const auto step = [&](const char* what, bool passed) {
    notices_ok = notices_ok && passed;
    steps += std::string(steps.empty() ? "" : "; ") + what + (passed ? "" : " FAILED");
  };
  step("shown", post(table, mod, "Kept, by key 3.", GRACEUI_TONE_NORMAL, 3) == GRACEUI_OK && grace.notices().size() == 1);
  step("replaced in place", post(table, mod, "Kept, changed.", GRACEUI_TONE_DANGER, 3) == GRACEUI_OK &&
                                grace.notices().size() == 1 &&
                                std::string_view(grace.notices()[0].text) == "Kept, changed." &&
                                grace.notices()[0].tone == GRACEUI_TONE_DANGER);
  for (int i = 0; i < 3; ++i) {
    frame = game.frame_and_read(kAbiColour, PresentWith::present);
  }
  step("drawn in rot", notices_drawn(frame, kAbiColour, {GRACEUI_TONE_DANGER}, false, why));
  GraceUiNotice withdraw{};
  withdraw.size = sizeof withdraw;
  withdraw.key = 3;
  step("withdrawn", table->notice(mod, &withdraw) == GRACEUI_OK && grace.notices().empty());
  step("timed, shown", post(table, mod, "Brief.", GRACEUI_TONE_WARNING, 0, 400) == GRACEUI_OK &&
                           grace.notices().size() == 1 && grace.notices()[0].timed == 1);
  Sleep(600);
  for (int i = 0; i < 3; ++i) {
    frame = game.frame_and_read(kAbiColour, PresentWith::present);
  }
  step("timed, gone after its time", grace.notices().empty() && notice_boxes(frame).empty());
  bool four = true;
  for (int i = 0; i < 4; ++i) {
    four = four && post(table, mod, "One of four.") == GRACEUI_OK;
  }
  step("four a mod", four);
  step("a fifth: full", post(table, mod, "The fifth.") == GRACEUI_FULL);
  const std::string too_long(GRACEUI_NOTICE_TEXT_MAX + 1, 'x');
  GraceUiNotice bad{};
  bad.size = sizeof bad;
  bad.text = too_long.c_str();
  bad.text_length = too_long.size();
  const GraceUiStatus long_status = table->notice(mod, &bad);
  bad.text = nullptr;
  bad.text_length = 5;
  const GraceUiStatus null_text = table->notice(mod, &bad);
  bad.size = 16;
  bad.text = "short";
  const GraceUiStatus small_notice = table->notice(mod, &bad);
  step("refused: not UTF-8, 513 bytes, empty without a key, an unknown tone, a null text, a notice of 16 bytes, none",
       table->notice(mod, nullptr) == GRACEUI_REFUSED && post(table, mod, "bad \xC3", 0, 9) == GRACEUI_REFUSED &&
           long_status == GRACEUI_REFUSED && post(table, mod, "", GRACEUI_TONE_NORMAL, 0) == GRACEUI_REFUSED &&
           post(table, mod, "toned", 7, 9) == GRACEUI_REFUSED && null_text == GRACEUI_REFUSED &&
           small_notice == GRACEUI_REFUSED);
  step("a handle of 0: not connected", post(table, 0, "Nobody's.") == GRACEUI_NOT_CONNECTED);
  table->disconnect(mod);
  step("its notices go with it", grace.notices().empty());
  const std::string many_lines(500, 'w');
  const Connected wordy = connect(table, request_for("abi-wordy"));
  post(table, wordy.answer.consumer, (many_lines.substr(0, 60) + " " + many_lines.substr(0, 400)).c_str());
  for (int i = 0; i < 3; ++i) {
    frame = game.frame_and_read(kAbiColour, PresentWith::present);
  }
  const std::vector<NoticeBox> wordy_boxes = notice_boxes(frame);
  // Three lines of the notices' face (Grace's 22 px lines, or Dear ImGui's own font's where GraceUI's fonts folder
  // lacks Noto Sans), its padding above and below; the accent's rounded corners take a row or two off what is measured.
  const int line = grace.state().notice_face_grace != 0 ? GRACEUI_TEST_NOTICE_LINE : GRACEUI_TEST_NOTICE_LINE_FALLBACK;
  const int three_lines = 2 * GRACEUI_TEST_NOTICE_PAD_Y + 3 * line;
  const int wordy_height = wordy_boxes.empty() ? 0 : static_cast<int>(wordy_boxes[0].bottom - wordy_boxes[0].top);
  char wordy_step[120];
  std::snprintf(wordy_step, sizeof wordy_step, "a long text: three lines at most (%zu box, %d rows high of %d)",
                wordy_boxes.size(), wordy_height, three_lines);
  step(wordy_step, wordy_boxes.size() == 1 && wordy_height <= three_lines && wordy_height >= three_lines - 5);
  table->disconnect(wordy.answer.consumer);
  check(notices_ok, "notices", "%s", steps.c_str());

  // 9. No allocation and no free on the present thread as notices come, change and go during play, after warm-up; and
  // what a frame of three notices costs GraceUI, the GPU idle before each frame.
  const Connected busy = connect(table, request_for("abi-busy"));
  for (int i = 0; i < 60; ++i) {
    game.frame(kAbiColour, PresentWith::present);  // nothing showing: nothing drawn
  }
  const std::string long_text = "A notice that runs on for three lines or more, so that the box holds as much text as "
                                "it ever shows, and the frame draws as many glyphs as a notice ever draws, which is "
                                "the most room the foreground list reserved at warm-up must hold for it.";
  const CostWindows windows = cost_windows(grace, 1000.0, [&] {
    for (int round = 0; round < 6; ++round) {
      post(table, busy.answer.consumer, long_text.c_str(), static_cast<std::uint32_t>(round % 3), 1);
      post(table, busy.answer.consumer, round % 2 == 0 ? "Short." : "A little longer, this one.", GRACEUI_TONE_NORMAL,
           2);
      post(table, busy.answer.consumer, "Brief, and gone soon.", GRACEUI_TONE_WARNING, 3, 150);
      for (int i = 0; i < 50; ++i) {
        game.frame(kAbiColour, PresentWith::present);
        game.wait_idle();
      }
    }
  });
  const bool drawn = windows.every([](const CostWindow& w) { return w.after.frames_drawn - w.before.frames_drawn >= 200; });
  const Costs& costs = windows.best().costs;
  check(windows.allocations() == 0 && drawn && costs.own.p99_us <= 1000.0, "notice allocations",
        "in %zu window(s) of 300 frames as notices came, changed and went, at least 200 drawn in each: %s; "
        "allocations and frees on the present thread: %llu; GraceUI's own work median / p99 in us: %s (budget: p99 "
        "1000 us, the least window's)",
        windows.runs.size(), drawn ? "yes" : "NO", static_cast<unsigned long long>(windows.allocations()),
        windows.text().c_str());
  table->disconnect(busy.answer.consumer);
  grace.print_log();
}

// ---- S10.4.c: panels and their checked draw lists, textures at load, faces and glyph tables, input through ABI 1 and
// the world-state providers (D76 to D80), with the second example mod, hello-panel, and two mods of the harness's own.

constexpr Colour kPanelsColour{36, 36, 44};
constexpr Colour kHelloGround{HELLO_PANEL_GROUND_R, HELLO_PANEL_GROUND_G, HELLO_PANEL_GROUND_B};
constexpr Colour kCheckerA{HELLO_CHECKER_A_R, HELLO_CHECKER_A_G, HELLO_CHECKER_A_B};
constexpr Colour kCheckerB{HELLO_CHECKER_B_R, HELLO_CHECKER_B_G, HELLO_CHECKER_B_B};
constexpr Colour kHelloGold{HELLO_GLYPHS_R, HELLO_GLYPHS_G, HELLO_GLYPHS_B};
constexpr Colour kHud{200, 90, 30};        // the harness mod's hud panel at the top left, under the test panel
constexpr Colour kModal{90, 200, 120};     // its modal over the test panel, which takes input
constexpr Colour kTopModal{120, 60, 200};  // its modal under the notices
constexpr Colour kLowHud{170, 40, 90};     // its hud panel under the example's panel
constexpr Colour kCorner{30, 200, 220};    // its hud panel anchored at the bottom right
constexpr Colour kGlyphPanel{60, 60, 150}; // its panel-layer panel with a glyph of GraceUI's atlas on it
constexpr Colour kLate{240, 120, 200};     // the late mod's texture, uploaded after warm-up

std::wstring hello_panel_path() { return folder_of_this_program() + L"hello-panel.dll"; }

// The colour at (x, y) is `want`, within a tolerance; `why` says what was there if not.
bool pixel_is(const Frame& frame, UINT x, UINT y, Colour want, const char* what, std::string& why, int tolerance = 3) {
  if (x >= frame.width || y >= frame.height) {
    why += std::string(why.empty() ? "" : "; ") + what + ": outside the frame";
    return false;
  }
  const std::uint32_t pixel = frame.at(x, y);
  const bool ok = close_to(pixel, want, tolerance);
  char text[160];
  std::snprintf(text, sizeof text, "%s%s (%u,%u) %s%s", why.empty() ? "" : "; ", what, x, y, describe(pixel).c_str(),
                ok ? "" : " WRONG");
  why += text;
  return ok;
}

// Pixels within a rectangle that are near `want`.
int count_near(const Frame& frame, UINT x0, UINT y0, UINT x1, UINT y1, Colour want, int tolerance) {
  int count = 0;
  for (UINT y = y0; y < y1 && y < frame.height; ++y) {
    for (UINT x = x0; x < x1 && x < frame.width; ++x) {
      count += close_to(frame.at(x, y), want, tolerance) ? 1 : 0;
    }
  }
  return count;
}

// A mod of the harness's own: one solid quad a panel, drawn with its white texture's middle.
struct HarnessMod {
  const GraceUiApi1* table = nullptr;
  GraceUiConsumer me = 0;
  std::uint64_t white = 0;

  GraceUiStatus panel(std::uint32_t layer, std::uint32_t anchor, float x, float y, float width, float height,
                      std::uint32_t flags, std::uint64_t& id) const {
    GraceUiPanelDesc desc{};
    desc.size = sizeof desc;
    desc.layer = layer;
    desc.anchor = anchor;
    desc.flags = flags;
    desc.x = x;
    desc.y = y;
    desc.width = width;
    desc.height = height;
    return table->create_panel(me, &desc, &id);
  }

  GraceUiStatus quad(std::uint64_t panel, float width, float height, Colour colour, std::uint64_t texture = 0) const {
    const std::uint32_t c = packed(colour);
    const GraceUiDrawVert vertices[4] = {{0.0f, 0.0f, 0.5f, 0.5f, c},
                                         {width, 0.0f, 0.5f, 0.5f, c},
                                         {width, height, 0.5f, 0.5f, c},
                                         {0.0f, height, 0.5f, 0.5f, c}};
    const std::uint16_t indices[6] = {0, 1, 2, 0, 2, 3};
    GraceUiDrawCommand command{};
    command.clip_x1 = width;
    command.clip_y1 = height;
    command.texture = texture != 0 ? texture : white;
    command.vertex_count = 4;
    command.index_count = 6;
    GraceUiDrawList list{};
    list.size = sizeof list;
    list.vertex_count = 4;
    list.index_count = 6;
    list.command_count = 1;
    list.command_size = sizeof command;
    list.vertices = vertices;
    list.indices = indices;
    list.commands = &command;
    return table->submit(me, panel, &list);
  }

  GraceUiStatus texture(std::uint32_t width, std::uint32_t height, const void* pixels, std::uint64_t& id,
                        std::uint32_t format = GRACEUI_TEXTURE_RGBA8, std::uint32_t row_bytes = 0) const {
    GraceUiTextureDesc desc{};
    desc.size = sizeof desc;
    desc.format = format;
    desc.width = width;
    desc.height = height;
    desc.row_bytes = row_bytes != 0 ? row_bytes : width * 4;
    desc.pixels = pixels;
    return table->register_texture(me, &desc, &id);
  }

  GraceUiStatus face(const std::vector<unsigned char>& data, std::uint32_t pixels, std::uint32_t& id,
                     const std::vector<std::uint32_t>& ranges = {}, std::uint32_t flags = 0) const {
    GraceUiFaceDesc desc{};
    desc.size = sizeof desc;
    desc.pixel_height = pixels;
    desc.data = data.data();
    desc.data_length = data.size();
    desc.ranges = ranges.empty() ? nullptr : ranges.data();
    desc.range_count = ranges.size() / 2;
    desc.flags = flags;
    return table->register_face(me, &desc, &id);
  }

  GraceUiInputAnswer request(std::uint64_t panel, std::uint32_t kind, GraceUiStatus& status,
                             std::uint32_t wants = GRACEUI_WANT_KEYBOARD | GRACEUI_WANT_MOUSE,
                             std::uint32_t flags = 0) const {
    GraceUiInputRequest request{};
    request.size = sizeof request;
    request.kind = kind;
    request.wants = wants;
    request.panel = panel;
    request.flags = flags;
    GraceUiInputAnswer answer{};
    answer.size = sizeof answer;
    status = table->request_input(me, &request, &answer);
    return answer;
  }

  GraceUiStatus world(std::uint32_t flags) const {
    GraceUiWorldState state{};
    state.size = sizeof state;
    state.flags = flags;
    return table->set_world_state(me, &state);
  }
};

std::vector<unsigned char> read_file(const std::wstring& path) {
  std::vector<unsigned char> data;
  // Shared with whoever still writes it: GraceUI's log is open for its process's life.
  const HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                  nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (file == INVALID_HANDLE_VALUE) {
    return data;
  }
  LARGE_INTEGER size{};
  DWORD read = 0;
  if (GetFileSizeEx(file, &size) && size.QuadPart > 0 && size.QuadPart < (64 << 20)) {
    data.resize(static_cast<std::size_t>(size.QuadPart));
    if (!ReadFile(file, data.data(), static_cast<DWORD>(data.size()), &read, nullptr) || read != data.size()) {
      data.clear();
    }
  }
  CloseHandle(file);
  return data;
}

const char* answer_name(std::uint32_t answer) {
  switch (answer) {
    case GRACEUI_INPUT_GRANTED: return "granted";
    case GRACEUI_INPUT_REFUSED: return "refused";
    case GRACEUI_INPUT_NOT_NOW: return "not now";
    default: return "UNKNOWN";
  }
}

int count_log_lines(const GraceUi& grace, const char* text) {
  char line[200];
  int count = 0;
  for (std::uint32_t i = 0; grace.log_line(i, line, sizeof line) > 0; ++i) {
    count += std::strstr(line, text) != nullptr ? 1 : 0;
  }
  return count;
}

void run_panels(const std::wstring& dll) {
  Game game(false);
  std::string why;

  // 1. Before warm-up. hello-panel, loaded before GraceUI, finds it, connects and registers its face, its own Dear
  // ImGui's atlas and its checker as textures, and its panel; the harness's mod does the same with two faces, a white
  // texture and its panels. Nothing is presented until both are done, so warm-up comes after them (D80).
  if (LoadLibraryW(hello_panel_path().c_str()) == nullptr) {
    fatal("hello-panel.dll did not load");
  }
  GraceUi grace;
  if (!grace.load(dll)) {
    fatal("graceui.dll did not load, or lacks the test exports");
  }
  const GraceUiApi1* table = grace.table();
  if (table == nullptr) {
    fatal("no table");
  }
  bool example_ready = false;
  for (int waited = 0; waited < 10000 && !example_ready; waited += 20) {
    const GraceUiTestState state = grace.state();
    example_ready = state.consumers >= 1 && state.faces >= 1 && state.textures >= 2 && state.panels_shown >= 1;
    Sleep(20);
  }
  const Connected connected =
      connect(table, request_for("harness-mod", GRACEUI_VERSION_PACK(0, 1, 0), "Harness mod",
                                 "panels textures faces input world-state"));
  HarnessMod mod{table, connected.answer.consumer, 0};
  const std::uint32_t white_pixels[16] = {0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu,
                                          0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu,
                                          0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu};
  const GraceUiStatus white_status = mod.texture(4, 4, white_pixels, mod.white);

  const std::vector<unsigned char> noto = read_file(folder_of_this_program() + L"fonts\\NotoSans-Regular.ttf");
  std::vector<unsigned char> not_a_font(noto.begin(), noto.begin() + std::min<std::size_t>(noto.size(), 4096));
  for (std::size_t i = 0; i < not_a_font.size(); i += 7) {
    not_a_font[i] ^= 0x5Au;
  }
  std::uint32_t bad_face = 0;
  const GraceUiStatus bad_font_status = mod.face(not_a_font, 18, bad_face);  // refused, and out of its budget again
  const GraceUiStatus small_face_status = mod.face(noto, 2, bad_face);
  // Every glyph the font has in the Basic Multilingual Plane at 128 px: over the shared atlas's room (the review's M3),
  // full, and out of the mod's count again.
  const GraceUiStatus huge_face_status = mod.face(noto, 128, bad_face, {0x20, 0xD7FF, 0xE000, 0xFFFF});
  std::uint32_t face_a = 0;
  std::uint32_t face_b = 0;
  std::uint32_t face_c = 0;
  const GraceUiStatus face_a_status = mod.face(noto, 18, face_a);
  const GraceUiStatus face_b_status = mod.face(noto, 24, face_b);
  const GraceUiStatus face_c_status = mod.face(noto, 30, face_c);  // a third: over a mod's two (EST)
  GraceUiGlyphTable early{};
  early.size = sizeof early;
  const GraceUiStatus early_glyphs = table->glyph_table(mod.me, 1, &early);
  check(example_ready && connected.status == GRACEUI_OK && white_status == GRACEUI_OK && face_a_status == GRACEUI_OK &&
            face_b_status == GRACEUI_OK && face_c_status == GRACEUI_FULL && bad_font_status == GRACEUI_REFUSED &&
            small_face_status == GRACEUI_REFUSED && huge_face_status == GRACEUI_FULL &&
            early_glyphs == GRACEUI_NOT_READY && face_a != face_b,
        "before warm-up",
        "hello-panel %s; the harness's mod: a texture %s, faces of 18 and 24 px %s and %s (ids %u, %u), a third %s, a "
        "file that is not a font %s, a size of 2 px %s, the font's whole BMP at 128 px (over the atlas's room) %s; "
        "glyph_table before warm-up: %s",
        example_ready ? "connected and registered its face, two textures and its panel" : "DID NOT REGISTER",
        status_name(white_status), status_name(face_a_status), status_name(face_b_status), face_a, face_b,
        status_name(face_c_status), status_name(bad_font_status), status_name(small_face_status),
        status_name(huge_face_status), status_name(early_glyphs));

  // Its panels: hud at the top left under the test panel; a modal over the test panel, which takes input; a modal under
  // the notices; hud under the example's panel; hud at the bottom right; a panel-layer panel that takes input, with a
  // glyph of GraceUI's atlas. Then more, hidden, up to a mod's bound; the next is full.
  std::uint64_t hud = 0, modal = 0, top_modal = 0, low_hud = 0, corner = 0, glyph_panel = 0, spare = 0, beyond = 0,
                bad_layer = 0;
  const bool made =
      mod.panel(GRACEUI_LAYER_HUD, GRACEUI_ANCHOR_TOP_LEFT, 8, 8, 60, 60, 0, hud) == GRACEUI_OK &&
      mod.panel(GRACEUI_LAYER_MODAL, GRACEUI_ANCHOR_TOP_LEFT, 150, 60, 80, 40, GRACEUI_PANEL_TAKES_INPUT, modal) ==
          GRACEUI_OK &&
      mod.panel(GRACEUI_LAYER_MODAL, GRACEUI_ANCHOR_TOP_RIGHT, 0, 0, 330, 50, 0, top_modal) == GRACEUI_OK &&
      mod.panel(GRACEUI_LAYER_HUD, GRACEUI_ANCHOR_TOP_LEFT, 20, 200, 40, 60, 0, low_hud) == GRACEUI_OK &&
      mod.panel(GRACEUI_LAYER_HUD, GRACEUI_ANCHOR_BOTTOM_RIGHT, 10, 10, 50, 30, 0, corner) == GRACEUI_OK &&
      mod.panel(GRACEUI_LAYER_PANEL, GRACEUI_ANCHOR_TOP_LEFT, 300, 150, 60, 40, GRACEUI_PANEL_TAKES_INPUT,
                glyph_panel) == GRACEUI_OK;
  bool spares = true;
  for (std::uint32_t i = 6; i < GRACEUI_PANELS_PER_MOD; ++i) {
    spares = mod.panel(GRACEUI_LAYER_HUD, GRACEUI_ANCHOR_CENTRE, 0, 0, 10, 10, 0, spare) == GRACEUI_OK && spares;
  }
  const GraceUiStatus beyond_status = mod.panel(GRACEUI_LAYER_HUD, GRACEUI_ANCHOR_CENTRE, 0, 0, 10, 10, 0, beyond);
  const GraceUiStatus bad_layer_status = mod.panel(3, GRACEUI_ANCHOR_CENTRE, 0, 0, 10, 10, 0, bad_layer);
  const std::uint32_t shown_before = grace.state().panels_shown;
  mod.quad(hud, 60, 60, kHud);
  mod.quad(modal, 80, 40, kModal);
  mod.quad(top_modal, 330, 50, kTopModal);
  mod.quad(low_hud, 40, 60, kLowHud);
  mod.quad(corner, 50, 30, kCorner);
  mod.quad(glyph_panel, 60, 40, kGlyphPanel);
  std::uint64_t after_submit = 0;
  const GraceUiStatus late_texture = mod.texture(4, 4, white_pixels, after_submit);
  for (const std::uint64_t id : {hud, modal, top_modal, low_hud, corner, glyph_panel}) {
    table->show_panel(mod.me, id);
  }
  const GraceUiTestState registered = grace.state();
  check(made && spares && beyond_status == GRACEUI_FULL && bad_layer_status == GRACEUI_REFUSED && shown_before == 1 &&
            registered.panels == 1 + GRACEUI_PANELS_PER_MOD && registered.panels_shown == 7 &&
            late_texture == GRACEUI_TOO_LATE,
        "panels made",
        "%u panels of the harness's mod made (%s), the next %s, GraceUI's menu layer %s; hidden at first: %u shown "
        "of %u (the example's own); then %u of %u; a texture after its first submit: %s",
        GRACEUI_PANELS_PER_MOD, made && spares ? "yes" : "NO", status_name(beyond_status), status_name(bad_layer_status),
        shown_before,
        registered.panels, registered.panels_shown, registered.panels, status_name(late_texture));

  // 2. Warm-up: the atlas baked once with GraceUI's notices' face and the three faces of the mods; the four textures in
  // the same upload; glyph tables for every face; faces refused from then on.
  table = start_host(game, grace);
  bool warm = false;
  for (int i = 0; i < 120 && !warm; ++i) {
    game.frame(kPanelsColour, PresentWith::present);
    const GraceUiTestState state = grace.state();
    warm = state.atlas_generation == 1 && state.textures_ready == 3;
  }
  const GraceUiTestState warmed = grace.state();
  GraceUiGlyphTable notices_face{};
  notices_face.size = sizeof notices_face;
  const GraceUiStatus own_glyphs = table->glyph_table(mod.me, 1, &notices_face);
  GraceUiGlyphTable mod_face{};
  mod_face.size = sizeof mod_face;
  const GraceUiStatus mod_glyphs = table->glyph_table(mod.me, face_b, &mod_face);
  GraceUiGlyphTable none{};
  none.size = sizeof none;
  const GraceUiStatus no_glyphs = table->glyph_table(mod.me, 999, &none);
  std::uint32_t too_late_face = 0;
  const GraceUiStatus late_face = mod.face(noto, 18, too_late_face);
  bool has_a = false;
  bool sorted = notices_face.glyph_count > 0;
  for (std::uint32_t i = 0; own_glyphs == GRACEUI_OK && i < notices_face.glyph_count; ++i) {
    has_a = has_a || (notices_face.glyphs[i].code_point == 'A' && notices_face.glyphs[i].advance > 0.0f &&
                      notices_face.glyphs[i].u1 > notices_face.glyphs[i].u0);
    sorted = sorted && (i == 0 || notices_face.glyphs[i - 1].code_point < notices_face.glyphs[i].code_point);
  }
  check(warm && warmed.faces == 3 && warmed.faces_baked == 4 && warmed.notice_face_grace == 1 &&
            warmed.texture_uploads == 1 && warmed.textures_uploaded == 3 && own_glyphs == GRACEUI_OK &&
            notices_face.generation == 1 && notices_face.atlas == 1 && notices_face.glyph_count >= 300 && has_a &&
            sorted && notices_face.pixel_height == 15.0f && mod_glyphs == GRACEUI_OK &&
            mod_face.pixel_height == 24.0f && no_glyphs == GRACEUI_REFUSED && late_face == GRACEUI_TOO_LATE,
        "atlas and faces",
        "atlas generation %u at %ux%u; %u faces in it (the mods' %u, and GraceUI's notices' face from its fonts folder: "
        "%s); one upload with the atlas (%u), %u textures uploaded; face 1: %s, %u glyphs, %.0f px, sorted %s, 'A' %s; "
        "the harness's 24 px face: %s, %.0f px, %u glyphs; face 999: %s; a face after warm-up: %s",
        warmed.atlas_generation, warmed.atlas_width, warmed.atlas_height, warmed.faces_baked, warmed.faces,
        warmed.notice_face_grace ? "yes" : "NO", warmed.texture_uploads, warmed.textures_uploaded,
        status_name(own_glyphs), notices_face.glyph_count, static_cast<double>(notices_face.pixel_height),
        sorted ? "yes" : "NO", has_a ? "there" : "MISSING", status_name(mod_glyphs),
        static_cast<double>(mod_face.pixel_height), mod_face.glyph_count, status_name(no_glyphs),
        status_name(late_face));

  // 3. A list with a glyph of GraceUI's atlas on the panel-layer panel: 'W' of face 1, white, on its ground.
  const GraceUiGlyph* w = nullptr;
  for (std::uint32_t i = 0; i < notices_face.glyph_count; ++i) {
    w = notices_face.glyphs[i].code_point == 'W' ? &notices_face.glyphs[i] : w;
  }
  GraceUiStatus glyph_list = GRACEUI_FAULT;
  GraceUiStatus stale_generation = GRACEUI_FAULT;
  if (w != nullptr) {
    const std::uint32_t ground = packed(kGlyphPanel);
    const std::uint32_t ink = 0xFFFFFFFFu;
    const float x = 20.0f, y = 8.0f;
    const GraceUiDrawVert vertices[8] = {
        {0, 0, 0.5f, 0.5f, ground}, {60, 0, 0.5f, 0.5f, ground}, {60, 40, 0.5f, 0.5f, ground}, {0, 40, 0.5f, 0.5f, ground},
        {x + w->x0, y + w->y0, w->u0, w->v0, ink}, {x + w->x1, y + w->y0, w->u1, w->v0, ink},
        {x + w->x1, y + w->y1, w->u1, w->v1, ink}, {x + w->x0, y + w->y1, w->u0, w->v1, ink}};
    const std::uint16_t indices[12] = {0, 1, 2, 0, 2, 3, 0, 1, 2, 0, 2, 3};
    GraceUiDrawCommand commands[2] = {};
    for (GraceUiDrawCommand& c : commands) {
      c.clip_x1 = 60;
      c.clip_y1 = 40;
      c.vertex_count = 4;
      c.index_count = 6;
    }
    commands[0].texture = mod.white;
    commands[1].texture = notices_face.atlas;
    commands[1].vertex_offset = 4;  // the second command's indices are relative to its own vertices (D76)
    commands[1].index_offset = 6;
    GraceUiDrawList list{};
    list.size = sizeof list;
    list.atlas_generation = 2;  // an atlas GraceUI never baked
    list.vertex_count = 8;
    list.index_count = 12;
    list.command_count = 2;
    list.command_size = sizeof(GraceUiDrawCommand);
    list.vertices = vertices;
    list.indices = indices;
    list.commands = commands;
    stale_generation = table->submit(mod.me, glyph_panel, &list);
    list.atlas_generation = notices_face.generation;
    glyph_list = table->submit(mod.me, glyph_panel, &list);
  }

  // 4. The layers (D76), with GraceUI's own test panel on the menu's layer and a notice above everything.
  grace.set_panel(1);
  post(table, mod.me, "A notice above every layer.");
  Frame frame;
  bool drawn = false;
  for (int i = 0; i < 60 && !drawn; ++i) {
    frame = game.frame_and_read(kPanelsColour, PresentWith::present);
    drawn = close_to(frame.at(HELLO_PANEL_X + 200, HELLO_PANEL_Y + 100), kHelloGround, 3) &&
            close_to(frame.at(320, 160), kGlyphPanel, 3) &&
            count_near(frame, 300, 150, 360, 190, Colour{255, 255, 255}, 40) > 0;
  }
  const UINT hx = HELLO_PANEL_X;
  const UINT hy = HELLO_PANEL_Y;
  std::string example_why;
  bool example_ok = pixel_is(frame, hx + 200, hy + 100, kHelloGround, "its ground", example_why);
  example_ok = pixel_is(frame, hx + HELLO_CHECKER_X + 4, hy + HELLO_CHECKER_Y + 4, kCheckerA, "its checker's first square",
                        example_why) && example_ok;
  example_ok = pixel_is(frame, hx + HELLO_CHECKER_X + 12, hy + HELLO_CHECKER_Y + 4, kCheckerB, "the second",
                        example_why) && example_ok;
  example_ok = pixel_is(frame, hx + HELLO_CHECKER_X + 12, hy + HELLO_CHECKER_Y + 12, kCheckerA, "the one below it",
                        example_why) && example_ok;
  const int own_ink = count_near(frame, hx + HELLO_TEXT_X, hy + HELLO_TEXT_Y, hx + 140, hy + HELLO_TEXT_Y + 16,
                                 Colour{255, 255, 255}, 30);
  const int shared_ink = count_near(frame, hx + HELLO_GLYPHS_X, hy + HELLO_GLYPHS_Y, hx + 235,
                                    hy + HELLO_GLYPHS_Y + 22, kHelloGold, 40);
  example_ok = example_ok && own_ink >= 20 && shared_ink >= 20;
  check(drawn && example_ok, "example's panel",
        "hello-panel's list, built by its own headless Dear ImGui and placed by its anchor: %s; its own font's ink "
        "(its own atlas, its texture): %d pixels; its line from GraceUI's shared atlas: %d gold pixels",
        example_why.c_str(), own_ink, shared_ink);

  std::string layers_why;
  bool layers = pixel_is(frame, 12, 12, kHud, "hud alone", layers_why);
  layers = pixel_is(frame, 60, 30, kPanel, "the menu's layer over hud", layers_why) && layers;
  layers = pixel_is(frame, 170, 70, kModal, "modal over the menu's layer", layers_why) && layers;
  layers = pixel_is(frame, 200, 95, kModal, "modal alone", layers_why) && layers;
  layers = pixel_is(frame, 25, 220, kLowHud, "hud alone", layers_why) && layers;
  layers = pixel_is(frame, 50, 220, kHelloGround, "the panel layer over hud", layers_why) && layers;
  layers = pixel_is(frame, 315, 5, kTopModal, "modal alone", layers_why) && layers;
  const int left = notice_left(frame);
  layers = pixel_is(frame, static_cast<UINT>(left) + 1, GRACEUI_TEST_NOTICE_MARGIN + 10,
                    colour_of(GRACEUI_TEST_NOTICE_GOLD), "a notice's accent over modal", layers_why) && layers;
  layers = pixel_is(frame, static_cast<UINT>(left) + 20, GRACEUI_TEST_NOTICE_MARGIN + 3, kNoticeGround,
                    "its ground over modal", layers_why) && layers;
  layers = pixel_is(frame, 605, 335, kCorner, "hud anchored bottom right", layers_why) && layers;
  layers = pixel_is(frame, 310, 160, kGlyphPanel, "the glyph panel's ground", layers_why) && layers;
  const int glyph_ink = count_near(frame, 300, 150, 360, 190, Colour{255, 255, 255}, 60);
  check(drawn && layers && glyph_ink >= 10 && glyph_list == GRACEUI_OK && stale_generation == GRACEUI_REFUSED,
        "layers",
        "hud < panel < GraceUI's menu layer < modal < notices: %s; a 'W' of GraceUI's atlas on a panel: %d pixels of "
        "white ink (the list %s; built against generation 2: %s)",
        layers_why.c_str(), glyph_ink, status_name(glyph_list), status_name(stale_generation));

  // 5. The display changes size: each panel follows its anchor.
  game.resize(800, 450);
  frame = game.frame_and_read(kPanelsColour, PresentWith::present);
  for (int i = 0; i < 5 && !close_to(frame.at(765, 425), kCorner, 3); ++i) {
    frame = game.frame_and_read(kPanelsColour, PresentWith::present);
  }
  std::string resize_why;
  bool followed = pixel_is(frame, 765, 425, kCorner, "bottom-right at 800x450", resize_why);
  followed = !close_to(frame.at(605, 335), kCorner, 3) && followed;
  followed = pixel_is(frame, hx + 200, hy + 100, kHelloGround, "the example, top-left", resize_why) && followed;
  game.resize(640, 360);
  check(followed, "anchors", "after ResizeBuffers to 800x450: %s; nothing left where it was", resize_why.c_str());

  // 5a. The example follows the display (D351). At 2160 lines its content scale is 2 (at 360 and 450 its scale is held
  // at 1, its design size): it moves and resizes its one panel with set_panel_bounds, to (80, 240), 480 by 240, and
  // lays out at its design size with io.DisplayFramebufferScale at 2, which graceui_imgui.hpp applies to every vertex
  // and clip. Its ground reaches where only the doubled panel reaches, its checker's squares are 16 pixels, and both
  // lines of text are drawn; back at 360 lines it returns to its design bounds. It makes no panel on the way.
  const GraceUiTestState before_scale = grace.state();
  const UINT dx = HELLO_PANEL_X * 2;
  const UINT dy = HELLO_PANEL_Y * 2;
  game.resize(640, 2160);
  frame = game.frame_and_read(kPanelsColour, PresentWith::present);
  for (int i = 0; i < 100 && !close_to(frame.at(dx + 470, dy + 230), kHelloGround, 3); ++i) {
    Sleep(10);  // the example's own thread polls the display's event every 10 ms
    frame = game.frame_and_read(kPanelsColour, PresentWith::present);
  }
  std::string scale_why;
  bool doubled = pixel_is(frame, dx + 470, dy + 230, kHelloGround, "the ground at twice its size", scale_why);
  doubled = pixel_is(frame, dx + 400, dy + 200, kHelloGround, "its ground", scale_why) && doubled;
  doubled = !close_to(frame.at(dx + 484, dy + 120), kHelloGround, 3) &&
            !close_to(frame.at(dx + 240, dy + 244), kHelloGround, 3) && doubled;  // nothing past its new bounds
  doubled = pixel_is(frame, dx + 2 * (HELLO_CHECKER_X + 4), dy + 2 * (HELLO_CHECKER_Y + 4), kCheckerA,
                     "its checker's first square", scale_why) && doubled;
  doubled = pixel_is(frame, dx + 2 * (HELLO_CHECKER_X + 12), dy + 2 * (HELLO_CHECKER_Y + 4), kCheckerB, "the second",
                     scale_why) && doubled;
  doubled = pixel_is(frame, dx + 2 * (HELLO_CHECKER_X + 12), dy + 2 * (HELLO_CHECKER_Y + 12), kCheckerA,
                     "the one below it", scale_why) && doubled;
  // Its bitmap font's 1-texel strokes, doubled through the sampler's blend: a stroke's middle within 80 of white (its
  // ground is 215 from it).
  const int doubled_own_ink = count_near(frame, dx + 2 * HELLO_TEXT_X, dy + 2 * HELLO_TEXT_Y, dx + 280,
                                         dy + 2 * HELLO_TEXT_Y + 32, Colour{255, 255, 255}, 80);
  const int doubled_shared_ink = count_near(frame, dx + 2 * HELLO_GLYPHS_X, dy + 2 * HELLO_GLYPHS_Y, dx + 470,
                                            dy + 2 * HELLO_GLYPHS_Y + 44, kHelloGold, 40);
  game.resize(640, 360);
  frame = game.frame_and_read(kPanelsColour, PresentWith::present);
  for (int i = 0; i < 100 && close_to(frame.at(300, 300), kHelloGround, 3); ++i) {
    Sleep(10);
    frame = game.frame_and_read(kPanelsColour, PresentWith::present);
  }
  bool returned = pixel_is(frame, hx + 200, hy + 100, kHelloGround, "back at its design size", scale_why);
  returned = !close_to(frame.at(300, 300), kHelloGround, 3) && returned;  // the doubled panel's, not the design one's
  const GraceUiTestState after_scale = grace.state();
  check(doubled && doubled_own_ink >= 40 && doubled_shared_ink >= 20 && returned &&
            after_scale.panels == before_scale.panels && after_scale.panels_shown == before_scale.panels_shown,
        "example follows the display",
        "at 640x2160 hello-panel's panel at twice its design size, then back at 640x360 at it: %s; nothing past its "
        "bounds %s, nothing left at twice its size %s; its own font's ink %d pixels, its shared-atlas line's %d gold; "
        "panels made %u then %u",
        scale_why.c_str(), doubled ? "yes" : "NO", returned ? "yes" : "NO", doubled_own_ink, doubled_shared_ink,
        before_scale.panels, after_scale.panels);

  // 5b. A panel moved and resized in place (ABI 1.15, D350): the corner's hud panel goes to the top left at (500, 250),
  // 40 by 20, smaller than its 50-by-30 list, which is drawn there clipped to it until a new one comes; its id, its
  // shown state and the mod's sixteen panels stay. Another layer, a size of 0 and a panel not the mod's are refused.
  const GraceUiTestState before_move = grace.state();
  GraceUiPanelDesc moved{};
  moved.size = sizeof moved;
  moved.layer = GRACEUI_LAYER_HUD;
  moved.anchor = GRACEUI_ANCHOR_TOP_LEFT;
  moved.x = 500;
  moved.y = 250;
  moved.width = 40;
  moved.height = 20;
  const bool covers_bounds = GRACEUI_API1_COVERS(table, set_panel_bounds) &&
                             table->has_cap(GRACEUI_CAP_PANEL_BOUNDS, std::strlen(GRACEUI_CAP_PANEL_BOUNDS)) == 1;
  const GraceUiStatus move_status = covers_bounds ? table->set_panel_bounds(mod.me, corner, &moved) : GRACEUI_NOT_YET;
  GraceUiPanelDesc other_layer = moved;
  other_layer.layer = GRACEUI_LAYER_MODAL;
  GraceUiPanelDesc no_size = moved;
  no_size.width = 0;
  const GraceUiStatus layer_status = covers_bounds ? table->set_panel_bounds(mod.me, corner, &other_layer) : 0;
  const GraceUiStatus size_status = covers_bounds ? table->set_panel_bounds(mod.me, corner, &no_size) : 0;
  const GraceUiStatus stranger_status = covers_bounds ? table->set_panel_bounds(mod.me, corner + 256, &moved) : 0;
  frame = game.frame_and_read(kPanelsColour, PresentWith::present);
  for (int i = 0; i < 5 && !close_to(frame.at(510, 255), kCorner, 3); ++i) {
    frame = game.frame_and_read(kPanelsColour, PresentWith::present);
  }
  std::string move_why;
  bool moved_ok = pixel_is(frame, 510, 255, kCorner, "at its new place", move_why);
  moved_ok = pixel_is(frame, 538, 268, kCorner, "to its new corner", move_why) && moved_ok;
  moved_ok = !close_to(frame.at(545, 255), kCorner, 3) && !close_to(frame.at(510, 275), kCorner, 3) &&
             !close_to(frame.at(605, 335), kCorner, 3) && moved_ok;
  const GraceUiTestState after_move = grace.state();
  check(covers_bounds && move_status == GRACEUI_OK && layer_status == GRACEUI_REFUSED &&
            size_status == GRACEUI_REFUSED && stranger_status == GRACEUI_REFUSED && moved_ok &&
            after_move.panels == before_move.panels && after_move.panels_shown == before_move.panels_shown,
        "panel moved",
        "set_panel_bounds %s (cap %s): %s; its list clipped to 40x20, nothing past it or where it was; another "
        "layer %s, a size of 0 %s, a panel not the mod's %s; panels %u then %u, shown %u then %u",
        status_name(move_status), covers_bounds ? "named" : "MISSING", move_why.c_str(), status_name(layer_status),
        status_name(size_status), status_name(stranger_status), before_move.panels, after_move.panels,
        before_move.panels_shown, after_move.panels_shown);

  // 6. The checker's refusals through submit (each a unit test too): the panel keeps its last list, and the mod's
  // refusals are logged once.
  // What the refusals may not move: the hud panel's own count of lists published. (The session's count does not serve:
  // the example's thread publishes every 10 ms, and so, now and then, while the refusals are made.)
  const GraceUiTestState before_refusals = grace.state();
  const std::uint64_t hud_published_before = grace.panel_published(hud);
  const auto submit_with = [&](auto&& edit) {
    GraceUiDrawVert vertices[4] = {{0, 0, 0.5f, 0.5f, packed(kHud)}, {60, 0, 0.5f, 0.5f, packed(kHud)},
                                   {60, 60, 0.5f, 0.5f, packed(kHud)}, {0, 60, 0.5f, 0.5f, packed(kHud)}};
    std::uint16_t indices[6] = {0, 1, 2, 0, 2, 3};
    GraceUiDrawCommand commands[65] = {};
    for (GraceUiDrawCommand& c : commands) {
      c.clip_x1 = 60;
      c.clip_y1 = 60;
      c.texture = mod.white;
      c.vertex_count = 4;
      c.index_count = 6;
    }
    GraceUiDrawList list{};
    list.size = sizeof list;
    list.vertex_count = 4;
    list.index_count = 6;
    list.command_count = 1;
    list.command_size = sizeof(GraceUiDrawCommand);
    list.vertices = vertices;
    list.indices = indices;
    list.commands = commands;
    std::uint64_t panel = hud;
    edit(list, vertices, indices, commands, panel);
    return table->submit(mod.me, panel, &list);
  };
  using V = GraceUiDrawVert*;
  using I = std::uint16_t*;
  using C = GraceUiDrawCommand*;
  const GraceUiStatus refusals[] = {
      submit_with([](GraceUiDrawList&, V, I i, C, std::uint64_t&) { i[2] = 4; }),               // an index past 3
      submit_with([](GraceUiDrawList&, V, I, C c, std::uint64_t&) { c[0].clip_x1 = 61; }),      // clip past the panel
      submit_with([](GraceUiDrawList&, V, I, C c, std::uint64_t&) { c[0].texture = 0x12302; }), // nobody's texture
      submit_with([](GraceUiDrawList&, V, I, C c, std::uint64_t&) { c[0].vertex_count = 5; }),  // past the vertices
      submit_with([](GraceUiDrawList& l, V, I, C, std::uint64_t&) { l.command_count = 65; }),   // 65 commands
      submit_with([](GraceUiDrawList& l, V, I, C, std::uint64_t&) { l.command_size = 16; }),    // a stride below 1.0's
      submit_with([](GraceUiDrawList& l, V, I, C, std::uint64_t&) { l.command_size = 0x7FFFFFFF; }),  // no stride (L6)
      submit_with([](GraceUiDrawList& l, V, I, C, std::uint64_t&) { l.vertices = nullptr; }),   // no vertices
      submit_with([](GraceUiDrawList& l, V, I, C, std::uint64_t&) { l.vertex_count = 13108; }), // over 256 KiB
      submit_with([](GraceUiDrawList&, V, I, C, std::uint64_t& p) { p = p + 256; }),            // another generation
  };
  const GraceUiTestState after_refusals = grace.state();
  const std::uint64_t hud_published_after = grace.panel_published(hud);
  frame = game.frame_and_read(kPanelsColour, PresentWith::present);
  std::string kept_why;
  const bool kept = pixel_is(frame, 12, 12, kHud, "the hud panel's last list", kept_why);
  bool all_refused = true;
  std::string refused_text;
  for (const GraceUiStatus status : refusals) {
    all_refused = all_refused && status == GRACEUI_REFUSED;
    refused_text += (refused_text.empty() ? "" : ",") + std::string(status_name(status));
  }
  const int logged = count_log_lines(grace, "a draw list of harness-mod was refused");
  check(all_refused && kept && logged == 1 &&
            after_refusals.lists_refused - before_refusals.lists_refused == 9 && hud_published_before != 0 &&
            hud_published_after == hud_published_before,
        "draw list refusals",
        "an index past its command's vertices, a clip past the panel, nobody's texture, a command's vertices past the "
        "list's, 65 commands, a stride of 16, a stride of 2 GiB, no vertices, 13,108 vertices, a stale panel id: %s; "
        "%llu counted by the "
        "checker, %d log line for the mod; the hud panel's lists published: %llu before, %llu after (the session's: "
        "%llu more meanwhile, the example's); %s",
        refused_text.c_str(),
        static_cast<unsigned long long>(after_refusals.lists_refused - before_refusals.lists_refused), logged,
        static_cast<unsigned long long>(hud_published_before), static_cast<unsigned long long>(hud_published_after),
        static_cast<unsigned long long>(after_refusals.lists_submitted - before_refusals.lists_submitted),
        kept_why.c_str());

  // 7. A late mod: its texture, registered after warm-up within its budget, is uploaded at the next frame, once, and
  // drawn; its budget and its registration window hold.
  const Connected late = connect(table, request_for("harness-late", GRACEUI_VERSION_PACK(0, 1, 0), "Harness late"));
  HarnessMod late_mod{table, late.answer.consumer, 0};
  const std::uint32_t late_pixels[4] = {packed(kLate), packed(kLate), packed(kLate), packed(kLate)};
  std::uint64_t late_texture_id = 0;
  std::uint64_t ignored = 0;
  const GraceUiStatus late_first = late_mod.texture(2, 2, late_pixels, late_texture_id);
  const GraceUiStatus late_bytes = late_mod.texture(2048, 1024, late_pixels, ignored);  // 8 MiB more: over its budget
  const GraceUiStatus late_format = late_mod.texture(2, 2, late_pixels, ignored, 7);
  const GraceUiStatus late_rows = late_mod.texture(2, 2, late_pixels, ignored, GRACEUI_TEXTURE_RGBA8, 4);
  bool seven_more = true;
  for (int i = 0; i < 7; ++i) {
    seven_more = late_mod.texture(1, 1, late_pixels, ignored) == GRACEUI_OK && seven_more;
  }
  const GraceUiStatus late_ninth = late_mod.texture(1, 1, late_pixels, ignored);
  std::uint64_t late_panel = 0;
  late_mod.panel(GRACEUI_LAYER_HUD, GRACEUI_ANCHOR_TOP_LEFT, 400, 280, 40, 30, 0, late_panel);
  const GraceUiTestState before_late = grace.state();
  // White vertices, so that the texture's own colour is what is drawn.
  const GraceUiStatus late_submit = late_mod.quad(late_panel, 40, 30, Colour{255, 255, 255}, late_texture_id);
  table->show_panel(late_mod.me, late_panel);
  const GraceUiStatus late_after = late_mod.texture(1, 1, late_pixels, ignored);
  bool late_drawn = false;
  for (int i = 0; i < 30 && !late_drawn; ++i) {
    frame = game.frame_and_read(kPanelsColour, PresentWith::present);
    late_drawn = close_to(frame.at(420, 295), kLate, 3);
  }
  for (int i = 0; i < 5; ++i) {
    game.frame(kPanelsColour, PresentWith::present);
  }
  const GraceUiTestState after_late = grace.state();
  check(late_first == GRACEUI_OK && late_bytes == GRACEUI_FULL && late_format == GRACEUI_REFUSED &&
            late_rows == GRACEUI_REFUSED && seven_more && late_ninth == GRACEUI_FULL && late_submit == GRACEUI_OK &&
            late_after == GRACEUI_TOO_LATE && late_drawn &&
            after_late.texture_uploads == before_late.texture_uploads + 1 &&
            after_late.textures_uploaded == before_late.textures_uploaded + 8,
        "late textures",
        "a mod connected after warm-up: a 2x2 texture %s, 8 MiB more %s, an unknown format %s, rows shorter than its "
        "width %s, seven more %s, a ninth %s; its first submit %s, a texture after it %s; uploaded in %u upload (the "
        "upload counter), %u textures, and drawn: %s",
        status_name(late_first), status_name(late_bytes), status_name(late_format), status_name(late_rows),
        seven_more ? "ok" : "NOT ALL OK", status_name(late_ninth), status_name(late_submit), status_name(late_after),
        after_late.texture_uploads - before_late.texture_uploads,
        after_late.textures_uploaded - before_late.textures_uploaded, late_drawn ? "yes" : "NO");

  // 8. Input through ABI 1 (D77): granted, refused naming the holder, not now with the reason; the close routine from
  // hiding the panel, the player's exit by the menu key and by Escape held, and a release.
  const HWND window = game.window();
  GraceUiStatus status = GRACEUI_FAULT;
  const GraceUiInputAnswer granted = mod.request(modal, GRACEUI_HOLDER_MODAL, status);
  const GraceUiStatus granted_status = status;
  const GraceUiTestInput holding = grace.input();
  std::uint64_t late_input_panel = 0;
  late_mod.panel(GRACEUI_LAYER_MODAL, GRACEUI_ANCHOR_TOP_LEFT, 500, 100, 20, 20, GRACEUI_PANEL_TAKES_INPUT,
                 late_input_panel);
  late_mod.quad(late_input_panel, 20, 20, Colour{255, 255, 255}, late_texture_id);
  table->show_panel(late_mod.me, late_input_panel);
  const GraceUiInputAnswer refused = late_mod.request(late_input_panel, GRACEUI_HOLDER_MODAL, status);
  const GraceUiInputAnswer again = mod.request(modal, GRACEUI_HOLDER_MODAL, status);  // the holder asking again
  GraceUiStatus wrong_kind = GRACEUI_FAULT;
  mod.request(modal, GRACEUI_HOLDER_PANEL, wrong_kind);  // a modal's panel asked for as a panel
  GraceUiStatus no_input_panel = GRACEUI_FAULT;
  mod.request(hud, GRACEUI_HOLDER_PANEL, no_input_panel);  // a panel made without GRACEUI_PANEL_TAKES_INPUT
  GraceUiStatus not_its_own = GRACEUI_FAULT;
  late_mod.request(modal, GRACEUI_HOLDER_MODAL, not_its_own);
  table->hide_panel(mod.me, modal);
  const GraceUiTestInput hidden = grace.input();
  const GraceUiInputAnswer hidden_answer = mod.request(modal, GRACEUI_HOLDER_MODAL, status);
  table->show_panel(mod.me, modal);
  frames(game, 2);
  check(granted_status == GRACEUI_OK && granted.answer == GRACEUI_INPUT_GRANTED &&
            holding.holder_kind == GRACEUI_TEST_KIND_MODAL && refused.answer == GRACEUI_INPUT_REFUSED &&
            std::string_view(refused.holder) == "harness-mod" && refused.holder_kind == GRACEUI_HOLDER_MODAL &&
            again.answer == GRACEUI_INPUT_GRANTED && wrong_kind == GRACEUI_REFUSED &&
            no_input_panel == GRACEUI_REFUSED && not_its_own == GRACEUI_REFUSED && hidden.holder_owner == 0 &&
            hidden.last_close_reason == GRACEUI_TEST_CLOSED_RELEASED && hidden_answer.answer == GRACEUI_INPUT_NOT_NOW &&
            hidden_answer.why == GRACEUI_NOT_NOW_NOT_READY,
        "request_input",
        "the modal: %s (the holder a %s); another mod: %s, naming \"%s\" (kind %u); the holder again: %s; the wrong "
        "kind %s; a panel that takes no input %s; another mod's panel %s; hiding the panel ended the holder (%s); a "
        "hidden panel's request: %s (why %u)",
        answer_name(granted.answer), holding.holder_kind == GRACEUI_TEST_KIND_MODAL ? "modal" : "NOT A MODAL",
        answer_name(refused.answer), refused.holder, refused.holder_kind, answer_name(again.answer),
        status_name(wrong_kind), status_name(no_input_panel), status_name(not_its_own),
        reason_name(hidden.last_close_reason), answer_name(hidden_answer.answer), hidden_answer.why);

  // The player's exit: the menu key's first press names the holder in GraceUI's own notice, the second within 2 s ends
  // it; Escape held 1 s ends it too. Neither reaches the game.
  g_seen = Seen{};
  mod.request(glyph_panel, GRACEUI_HOLDER_PANEL, status);
  post_key(window, VK_F5, kScanF5, true, false);
  post_key(window, VK_F5, kScanF5, false, false);
  frames(game, 2);
  std::string controls;
  for (const GraceUiTestNotice& notice : grace.notices()) {
    if (notice.owner == 0 && std::strstr(notice.text, "has the controls") != nullptr) {
      controls = notice.text;
    }
  }
  const GraceUiTestInput warned = grace.input();
  post_key(window, VK_F5, kScanF5, true, false);
  post_key(window, VK_F5, kScanF5, false, false);
  frames(game, 2);
  const GraceUiTestInput exited = grace.input();
  mod.request(glyph_panel, GRACEUI_HOLDER_PANEL, status);
  post_key(window, VK_ESCAPE, kScanEscape, true, false);
  const DWORD escape_start = GetTickCount();
  while (GetTickCount() - escape_start < 1500 && grace.input().holder_owner != 0) {
    post_key(window, VK_ESCAPE, kScanEscape, true, true);
    game.frame(kPanelsColour, PresentWith::present);
    Sleep(30);
  }
  const DWORD held_for = GetTickCount() - escape_start;
  const GraceUiTestInput escaped = grace.input();
  post_key(window, VK_ESCAPE, kScanEscape, false, false);
  frames(game, 2);
  const GraceUiInputAnswer released_answer = mod.request(glyph_panel, GRACEUI_HOLDER_PANEL, status);
  const GraceUiStatus release_status = table->release_input(mod.me);
  const GraceUiTestInput released = grace.input();
  check(warned.holder_owner != 0 && controls == "Harness mod has the controls. Press F5 again to take them back." &&
            exited.holder_owner == 0 && exited.last_close_reason == GRACEUI_TEST_CLOSED_PLAYER &&
            escaped.holder_owner == 0 && escaped.last_close_reason == GRACEUI_TEST_CLOSED_PLAYER && held_for >= 950 &&
            g_seen.key_down[VK_F5] == 0 && g_seen.key_down[VK_ESCAPE] == 0 &&
            released_answer.answer == GRACEUI_INPUT_GRANTED && release_status == GRACEUI_OK &&
            released.holder_owner == 0 && released.last_close_reason == GRACEUI_TEST_CLOSED_RELEASED,
        "player's exit",
        "a panel's holder: the first F5 shows \"%s\"; the second ends it (%s); again, Escape held %lu ms ends it (%s); "
        "F5 and Escape reaching the game: %d, %d; a release ends the next (%s)",
        controls.c_str(), reason_name(exited.last_close_reason), static_cast<unsigned long>(held_for),
        reason_name(escaped.last_close_reason), g_seen.key_down[VK_F5], g_seen.key_down[VK_ESCAPE],
        reason_name(released.last_close_reason));

  // 9a. Providers and a request on threads of their own (the review's M1): one provider claims danger and clears it
  // over and over, ending on danger, while another clears its own claims as often and a third thread asks for input
  // all the while. However their calls interleave, the danger that stands at the end ends every holder: none is left,
  // the combined claims say danger, and a request is not now (danger).
  {
    game.frame(kPanelsColour, PresentWith::present);  // the overlay drew just now: requests may be granted
    const std::uint32_t generation_before = grace.input().generation;
    std::atomic<bool> stop{false};
    std::atomic<int> asked_count{0};
    std::thread asker([&] {
      GraceUiStatus asked = GRACEUI_OK;
      while (!stop.load()) {
        mod.request(modal, GRACEUI_HOLDER_MODAL, asked);
        asked_count.fetch_add(1);
      }
    });
    const DWORD asking_since = GetTickCount();
    while (asked_count.load() < 50 && GetTickCount() - asking_since < 2000) {
      Sleep(1);
    }
    std::thread clearer([&] {
      for (int i = 0; i < 3000; ++i) {
        late_mod.world(0);
      }
    });
    for (int i = 0; i < 3000; ++i) {
      mod.world((i & 1) != 0 ? GRACEUI_WORLD_DANGER : 0u);
    }
    mod.world(GRACEUI_WORLD_DANGER);
    clearer.join();
    Sleep(20);
    stop.store(true);
    asker.join();
    const GraceUiTestInput raced = grace.input();
    const GraceUiTestState raced_state = grace.state();
    const GraceUiInputAnswer after_race = mod.request(modal, GRACEUI_HOLDER_MODAL, status);
    check(raced.holder_owner == 0 && raced_state.world_flags == GRACEUI_WORLD_DANGER &&
              after_race.answer == GRACEUI_INPUT_NOT_NOW && after_race.why == GRACEUI_NOT_NOW_DANGER,
          "providers on threads",
          "after 3,000 claims of danger and clears on one thread, 3,000 clears on another and requests on a third "
          "(%u grants meanwhile), ending on danger: holder %u, combined flags %u, a request %s (why %u)",
          raced.generation - generation_before, raced.holder_owner, raced_state.world_flags,
          answer_name(after_race.answer), after_race.why);
    mod.world(0);
  }
  // 9b. The holder's panel hidden on one thread while another asks for input with it (the review's L14): once it ends
  // hidden, no holder is left, however the calls interleave.
  {
    game.frame(kPanelsColour, PresentWith::present);
    const std::uint32_t generation_before = grace.input().generation;
    std::atomic<bool> stop{false};
    std::atomic<int> asked_count{0};
    std::thread asker([&] {
      GraceUiStatus asked = GRACEUI_OK;
      while (!stop.load()) {
        mod.request(modal, GRACEUI_HOLDER_MODAL, asked);
        asked_count.fetch_add(1);
      }
    });
    const DWORD asking_since = GetTickCount();
    while (asked_count.load() < 50 && GetTickCount() - asking_since < 2000) {
      Sleep(1);
    }
    for (int i = 0; i < 3000; ++i) {
      if ((i & 1) != 0) {
        table->show_panel(mod.me, modal);
      } else {
        table->hide_panel(mod.me, modal);
      }
    }
    table->hide_panel(mod.me, modal);
    Sleep(20);
    stop.store(true);
    asker.join();
    const GraceUiTestInput hidden = grace.input();
    check(hidden.holder_owner == 0, "hidden on a thread",
          "after 3,000 shows and hides on one thread while another asked for input with the panel (%u grants "
          "meanwhile), ending hidden: holder %u",
          hidden.generation - generation_before, hidden.holder_owner);
    table->show_panel(mod.me, modal);
  }

  // 9. World-state providers (D78): every claim combined; danger ends the holder and answers not now; a provider's
  // claims go with it; an unknown flag is refused.
  mod.request(modal, GRACEUI_HOLDER_MODAL, status);
  const GraceUiStatus danger_status = mod.world(GRACEUI_WORLD_DANGER);
  const GraceUiTestInput in_danger = grace.input();
  const GraceUiInputAnswer danger_answer = mod.request(modal, GRACEUI_HOLDER_MODAL, status);
  late_mod.world(GRACEUI_WORLD_GAME_MENU);
  mod.world(0);
  const GraceUiTestState two_providers = grace.state();
  const GraceUiInputAnswer menu_answer = mod.request(modal, GRACEUI_HOLDER_MODAL, status);
  const GraceUiStatus unknown_flag = mod.world(64);
  table->disconnect(late_mod.me);  // its claims, panels and textures go with it
  const GraceUiTestState one_provider = grace.state();
  const GraceUiInputAnswer clear_answer = mod.request(modal, GRACEUI_HOLDER_MODAL, status);
  table->release_input(mod.me);
  check(danger_status == GRACEUI_OK && in_danger.holder_owner == 0 &&
            in_danger.last_close_reason == GRACEUI_TEST_CLOSED_DANGER && danger_answer.answer == GRACEUI_INPUT_NOT_NOW &&
            danger_answer.why == GRACEUI_NOT_NOW_DANGER && two_providers.providers == 2 &&
            two_providers.world_flags == GRACEUI_WORLD_GAME_MENU && menu_answer.answer == GRACEUI_INPUT_NOT_NOW &&
            menu_answer.why == GRACEUI_NOT_NOW_GAME_MENU && unknown_flag == GRACEUI_REFUSED &&
            one_provider.providers == 1 && one_provider.world_flags == 0 && clear_answer.answer == GRACEUI_INPUT_GRANTED,
        "providers",
        "danger from one provider ended the holder (%s) and a request is not now (why %u); a game menu from another, "
        "the first clear: %u providers, flags %u, a request not now (why %u); an unknown flag %s; the second gone: "
        "%u provider, flags %u, a request %s",
        reason_name(in_danger.last_close_reason), danger_answer.why, two_providers.providers,
        two_providers.world_flags, menu_answer.why, status_name(unknown_flag), one_provider.providers,
        one_provider.world_flags, answer_name(clear_answer.answer));

  // 10. The triple buffers under the example's thread, which submits every 10 ms: over 300 frames drawn after warm-up,
  // no allocation and no free on the present thread, and GraceUI's own work within 1 ms at p99, the GPU idle before
  // each frame (frames as a game runs them are printed too).
  grace.set_panel(0);
  for (int i = 0; i < 60; ++i) {
    game.frame(kPanelsColour, PresentWith::present);
  }
  grace.reset_counters();
  GraceUiTestState before = grace.state();
  for (int i = 0; i < 300; ++i) {
    game.frame(kPanelsColour, PresentWith::present);
  }
  GraceUiTestState after = grace.state();
  const Costs pipelined = frame_costs(grace);
  const std::uint32_t panels_ring = panel_cost_frames(grace);
  const std::uint32_t panels_menu_ring = menu_frames(grace);
  check(panels_ring > 0 && panels_ring == after.panel_frames - before.panel_frames && panels_menu_ring == 0,
        "panels' frames apart",
        "the menu closed: %u frames drew panels and %u frames' costs went to the panels' ring (D340), %u to the menu's",
        static_cast<unsigned>(after.panel_frames - before.panel_frames), panels_ring, panels_menu_ring);
  note("as a game runs, over %u frames: GraceUI's own work median %.1f us, p99 %.1f us; %llu lists published meanwhile",
       pipelined.count, pipelined.own.median_us, pipelined.own.p99_us,
       static_cast<unsigned long long>(after.lists_submitted - before.lists_submitted));
  const std::uint64_t pipelined_allocations = after.allocations + after.frees;
  const CostWindows windows = cost_windows(grace, 1000.0, [&] {
    for (int i = 0; i < 300; ++i) {
      game.frame(kPanelsColour, PresentWith::present);
      game.wait_idle();
    }
  });
  const CostWindow& last = windows.runs.back();
  const std::uint64_t panel_frames = last.after.panel_frames - last.before.panel_frames;
  const std::uint64_t published = last.after.lists_submitted - last.before.lists_submitted;
  const bool every_window = windows.every([](const CostWindow& w) {
    return w.after.panel_frames - w.before.panel_frames >= 290 && w.after.lists_submitted - w.before.lists_submitted >= 30;
  });
  check(pipelined_allocations == 0 && windows.allocations() == 0 && every_window &&
            windows.best().costs.own.p99_us <= 1000.0,
        "panel frames",
        "in %zu window(s) of 300 frames with seven panels shown while the example published lists from its thread (%llu "
        "in the last window, %llu frames drawing panels; at least 30 and 290 in each: %s); allocations and frees on the "
        "present thread: %llu (and %llu over the 300 before); GraceUI's own work median / p99 in us: %s (budget: p99 "
        "1000 us, all panels together, the least window's)",
        windows.runs.size(), static_cast<unsigned long long>(published), static_cast<unsigned long long>(panel_frames),
        every_window ? "yes" : "NO", static_cast<unsigned long long>(windows.allocations()),
        static_cast<unsigned long long>(pipelined_allocations), windows.text().c_str());

  // 11. The harness's mod disconnects: its panels go from the frame, its textures are released after their last frame,
  // and its id connects again with a fresh budget.
  const GraceUiTestState before_gone = grace.state();
  table->disconnect(mod.me);
  bool released_all = false;
  for (int i = 0; i < 30 && !released_all; ++i) {
    frame = game.frame_and_read(kPanelsColour, PresentWith::present);
    released_all = grace.state().textures_ready == 2;  // the example's two
  }
  const GraceUiTestState gone = grace.state();
  std::string gone_why;
  bool gone_ok = pixel_is(frame, 12, 12, kPanelsColour, "where its hud was", gone_why);
  gone_ok = pixel_is(frame, 200, 95, kPanelsColour, "where its modal was", gone_why) && gone_ok;
  gone_ok = pixel_is(frame, hx + 200, hy + 100, kHelloGround, "the example's, still", gone_why) && gone_ok;
  const Connected again_mod = connect(table, request_for("harness-mod", GRACEUI_VERSION_PACK(0, 1, 0), "Harness mod"));
  std::uint64_t fresh = 0;
  const GraceUiStatus fresh_texture = HarnessMod{table, again_mod.answer.consumer, 0}.texture(4, 4, white_pixels, fresh);
  check(gone_ok && released_all && gone.panels == 1 && before_gone.panels == 1 + GRACEUI_PANELS_PER_MOD &&
            gone.textures == 2 &&
            again_mod.status == GRACEUI_OK && fresh_texture == GRACEUI_OK,
        "disconnect",
        "panels %u, then %u; textures ready %u, then %u (released once no frame could draw them); %s; connected again "
        "with a new budget and window: a texture %s",
        before_gone.panels, gone.panels, before_gone.textures_ready, gone.textures_ready, gone_why.c_str(),
        status_name(fresh_texture));
  grace.print_log();
}

// ---- The host review's fixes (2026-11-16): the window filter following the swap chain's window (M2), the faces'
// fallback when a bake runs out of room (M3), the first request's bounded wait (L9) and a long copy's name (L12).

int g_decoy_f5 = 0;  // F5's key-downs that reached the decoy's own procedure

LRESULT CALLBACK decoy_procedure(HWND window, UINT message, WPARAM wparam, LPARAM lparam) {
  if (message == WM_KEYDOWN && wparam == VK_F5) {
    ++g_decoy_f5;
  }
  return DefWindowProcW(window, message, wparam, lparam);
}

// A loader's window (invented), larger than the game's and made before it, is the one GraceUI's init thread finds first
// (the largest visible window of the process, D120); once the game's swap chain is bound on its own window, the filter
// moves there, and the decoy's filter passes everything on.
void run_decoy_window(const std::wstring& dll) {
  WNDCLASSEXW decoy_class{};
  decoy_class.cbSize = sizeof decoy_class;
  decoy_class.lpfnWndProc = &decoy_procedure;
  decoy_class.hInstance = GetModuleHandleW(nullptr);
  decoy_class.lpszClassName = L"GraceHarnessDecoy";
  RegisterClassExW(&decoy_class);
  const HWND decoy = CreateWindowExW(0, L"GraceHarnessDecoy", L"A loader's window", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 0,
                                     0, 1000, 640, nullptr, nullptr, decoy_class.hInstance, nullptr);
  if (decoy == nullptr) {
    fatal("no decoy window");
  }
  pump_messages();
  Game game(false);
  GraceUi grace;
  if (!grace.load(dll)) {
    fatal("graceui.dll did not load, or lacks the test exports");
  }
  start_host(game, grace);
  grace.set_panel(1);
  for (int i = 0; i < 100 && grace.input().window != reinterpret_cast<std::uintptr_t>(game.window()); ++i) {
    game.frame(kInputColour, PresentWith::present);
    Sleep(20);
  }
  for (int i = 0; i < 150 && grace.state().atlas_ready == 0; ++i) {  // the menu opens once its faces are baked
    game.frame(kInputColour, PresentWith::present);
    Sleep(20);
  }
  frames(game, 10);
  const GraceUiTestInput input = grace.input();
  const bool moved = input.window == reinterpret_cast<std::uintptr_t>(game.window()) && input.windows_filtered == 2 &&
                     grace.logged("filter moved to the bound swap chain's window");
  g_seen = Seen{};
  g_decoy_f5 = 0;
  post_key(decoy, VK_F5, kScanF5, true, false);
  post_key(decoy, VK_F5, kScanF5, false, false);
  post_key(game.window(), VK_F5, kScanF5, true, false);
  post_key(game.window(), VK_F5, kScanF5, false, false);
  frames(game, 3);
  const bool menu_opened = grace.menu().open == 1;  // the game's window's F5 opens GraceUI's menu (D167)
  post_key(game.window(), VK_F5, kScanF5, true, false);
  post_key(game.window(), VK_F5, kScanF5, false, false);
  frames(game, 3);
  const GraceUiTestAnswer granted = grace.request(1, GRACEUI_TEST_KIND_PANEL, GRACEUI_TEST_WANT_KEYBOARD);
  grace.release_input(1);
  check(moved && g_decoy_f5 == 1 && g_seen.key_down[VK_F5] == 0 && menu_opened &&
            granted.answer == GRACEUI_TEST_GRANTED,
        "window followed",
        "the decoy found first, then the filter moved to the bound swap chain's window: %s (%u windows filtered); F5 "
        "reaching the decoy's procedure: %d, the game's: %d, where it %s GraceUI's menu; a request %s",
        moved ? "yes" : "NO", input.windows_filtered, g_decoy_f5, g_seen.key_down[VK_F5],
        menu_opened ? "opened" : "DID NOT OPEN", granted.answer == GRACEUI_TEST_GRANTED ? "granted" : "not granted");
  grace.print_log();
}

// The shared atlas held to 1024 pixels square (a test build's limit): a mod's 96 px face, though within the atlas's
// room as it is counted, no longer fits, so the bake on GraceUI's own thread fails, and is made again with the faces
// before it: the render path stays on for every mod, and the face left out is refused its glyph table.
void run_atlas_full(const std::wstring& dll) {
  Game game(false);
  GraceUi grace;
  if (!grace.load(dll)) {
    fatal("graceui.dll did not load, or lacks the test exports");
  }
  grace.set_atlas_limit(1024);
  const GraceUiApi1* table = grace.table();
  if (table == nullptr) {
    fatal("no table");
  }
  // The faces before anything is presented, so before warm-up.
  const Connected connected = connect(table, request_for("harness-mod", GRACEUI_VERSION_PACK(0, 1, 0), "Harness mod"));
  const HarnessMod mod{table, connected.answer.consumer, 0};
  const std::vector<unsigned char> noto = read_file(folder_of_this_program() + L"fonts\\NotoSans-Regular.ttf");
  std::uint32_t small_face = 0;
  std::uint32_t large_face = 0;
  // The small face with Greek and Cyrillic too, and with soft edges (D491), which alone would fill this atlas.
  const GraceUiStatus small_status = mod.face(noto, 18, small_face, {0x20, 0x4FF}, GRACEUI_FACE_EDGE);
  const GraceUiStatus large_status = mod.face(noto, 96, large_face);
  GraceUiTestState state{};
  for (int i = 0; i < 1000; ++i) {  // 20 s
    game.frame(kPanelsColour, PresentWith::present);
    state = grace.state();
    if ((state.renderer_ready != 0 && state.atlas_ready != 0) || state.render_off != 0 ||
        state.host == GRACEUI_TEST_HOST_FAILED) {
      break;
    }
    Sleep(20);
  }
  GraceUiGlyphTable small_table{};
  small_table.size = sizeof small_table;
  GraceUiGlyphTable large_table{};
  large_table.size = sizeof large_table;
  const GraceUiStatus small_glyphs = table->glyph_table(mod.me, small_face, &small_table);
  const GraceUiStatus large_glyphs = table->glyph_table(mod.me, large_face, &large_table);
  const bool logged = grace.logged("could not be baked with 2 of the mods' faces") &&
                      grace.logged("leaves out the mods' faces from face");
  // The 18 px face keeps its glyphs, and has no soft edges: there is no room for them (D491).
  GraceUiGlyphTable edge_table{};
  edge_table.size = sizeof edge_table;
  const GraceUiStatus edge_glyphs = table->glyph_table(mod.me, GRACEUI_FACE_EDGES_OF(small_face), &edge_table);
  const bool edges_logged = grace.logged("has no room for the soft edges of face");
  check(edge_glyphs == GRACEUI_REFUSED && edges_logged && small_glyphs == GRACEUI_OK, "atlas fallback: soft edges",
        "with no room for them the 18 px face's edges are %s (%s), its own glyphs %s", status_name(edge_glyphs),
        edges_logged ? "logged" : "NOT LOGGED", status_name(small_glyphs));
  check(small_status == GRACEUI_OK && large_status == GRACEUI_OK && state.render_off == 0 &&
            state.atlas_ready == 1 && state.atlas_generation == 1 && state.faces_baked == 2 &&
            state.atlas_width <= 1024 && state.atlas_height <= 1024 && small_glyphs == GRACEUI_OK &&
            large_glyphs == GRACEUI_REFUSED && logged,
        "atlas fallback",
        "faces of 18 and 96 px registered (%s, %s); with the atlas held to 1024 px the first bake failed and the second "
        "left the 96 px face out (%s): render path on %s, atlas ready %u at %ux%u, generation %u, %u faces baked; glyph "
        "tables: the 18 px face %s, the 96 px face %s",
        status_name(small_status), status_name(large_status), logged ? "logged" : "NOT LOGGED",
        state.render_off == 0 ? "yes" : "NO", state.atlas_ready, state.atlas_width, state.atlas_height,
        state.atlas_generation, state.faces_baked, status_name(small_glyphs), status_name(large_glyphs));
  grace.print_log();
}

// The first request slowed by 3 s (a test build's delay): a request made meanwhile on another thread waits 2 s at most,
// then answers null; the first answers its table, and so does the next request.
void run_slow_first(const std::wstring& dll) {
  GraceUi grace;
  if (!grace.load(dll)) {
    fatal("graceui.dll did not load, or lacks the test exports");
  }
  grace.set_first_request_delay(3000);
  std::atomic<const void*> first_answer{nullptr};
  std::thread first([&] { first_answer.store(grace.request_api(1)); });
  Sleep(300);
  const ULONGLONG start = GetTickCount64();
  const void* meanwhile = grace.request_api(1);
  const ULONGLONG waited = GetTickCount64() - start;
  first.join();
  const void* after = grace.request_api(1);
  const bool logged = grace.logged("answered null after 2 s");
  check(meanwhile == nullptr && waited >= 1900 && waited < 2900 && first_answer.load() != nullptr &&
            after == first_answer.load() && logged,
        "first request's wait",
        "a request made while the first was running answered %s after %llu ms (%s); the first answered %s; the next %s",
        meanwhile == nullptr ? "null" : "a table", static_cast<unsigned long long>(waited),
        logged ? "logged" : "NOT LOGGED", first_answer.load() != nullptr ? "its table" : "null",
        after == first_answer.load() && after != nullptr ? "the same table" : "otherwise");
}

// The game moves to a new device (a device removed and made again, or another adapter): GraceUI lets go of the old
// one and of everything it made on it (the review's L3), so that nothing of GraceUI's keeps it alive, and its render
// path stays off for the session. The old device's references are counted by the game, which keeps one.
void run_device_change(const std::wstring& dll) {
  Game first(false);
  ID3D12Device* const old_device = first.device();
  old_device->AddRef();  // the game's own, so that the count can be read after the rest is gone
  first.destroy_swap_chain();
  const ULONG without_chain = references(old_device);
  first.create_swap_chain();
  GraceUi grace;
  if (!grace.load(dll)) {
    fatal("graceui.dll did not load, or lacks the test exports");
  }
  start_host(first, grace);
  grace.set_panel(1);
  for (int i = 0; i < 200 && grace.state().atlas_ready == 0; ++i) {
    first.frame(kRecreated, PresentWith::present);
    Sleep(10);
  }
  for (int i = 0; i < 5; ++i) {
    first.frame(kRecreated, PresentWith::present);
  }
  const GraceUiTestState drawing = grace.state();
  const ULONG while_drawing = references(old_device);
  first.destroy_swap_chain();  // the game's first swap chain ends ...
  Game second(false);          // ... and it goes on with a device of its own on another window
  for (int i = 0; i < 20; ++i) {
    second.frame(kSecondCopy, PresentWith::present);
    Sleep(10);
  }
  const ULONG after = references(old_device);
  const GraceUiTestState state = grace.state();
  const bool logged = grace.logged("device changed") && grace.logged("let go of the game's Direct3D 12 device");
  check(drawing.frames_drawn > 0 && while_drawing > without_chain && after == without_chain && state.render_off == 1 &&
            logged,
        "device change",
        "the old device's references besides the swap chain's: %lu before GraceUI, %lu while it drew (%llu frames), "
        "%lu once the game moved to another device; the render path off: %s; %s",
        static_cast<unsigned long>(without_chain), static_cast<unsigned long>(while_drawing),
        static_cast<unsigned long long>(drawing.frames_drawn), static_cast<unsigned long>(after),
        state.render_off == 1 ? "yes" : "NO", logged ? "logged" : "NOT LOGGED");
  grace.print_log();
  old_device->Release();
}

// A second copy whose name relative to the game's folder is longer than a notice gives it (two folders of 60
// characters of three bytes each in UTF-8, as a Linux file system under Wine takes a name of 255 bytes at most): it is
// named all the same, by the end of its name, from a character's start.
void run_long_name(const std::wstring& dll) {
  const std::wstring outer = folder_of_this_program() + std::wstring(60, L'\u3042');
  const std::wstring folder = outer + L"\\" + std::wstring(60, L'\u3042');
  CreateDirectoryW(outer.c_str(), nullptr);
  CreateDirectoryW(folder.c_str(), nullptr);
  const std::wstring copy = folder + L"\\graceui.dll";
  if (!CopyFileW(dll.c_str(), copy.c_str(), FALSE)) {
    check(false, "long name",
          "the copy's folder could not be made (error %lu): under Wine, run the harness in a UTF-8 locale "
          "(LC_ALL=C.UTF-8), or Wine cannot name a folder in Unicode",
          static_cast<unsigned long>(GetLastError()));
    return;
  }
  GraceUi active;
  GraceUi idle;
  if (!active.load(dll) || !idle.load(copy) || active.module == idle.module) {
    fatal("the two copies of graceui.dll did not load as two modules");
  }
  const void* table = active.request_api(1);
  const void* idle_table = idle.request_api(1);
  (void)active.request_api(1);
  const std::vector<GraceUiTestNotice> notices = active.notices();
  std::string text = notices.empty() ? std::string() : std::string(notices[0].text, notices[0].text_length);
  const std::size_t name = text.find(": ...");
  const std::string ending = "\u3042\\graceui.dll";
  const bool named = notices.size() == 1 && name != std::string::npos &&
                     text.size() >= ending.size() && text.compare(text.size() - ending.size(), ending.size(), ending) == 0;
  check(table != nullptr && idle_table == nullptr && named, "long name",
        "a copy %zu bytes deep in UTF-8 named in one notice, by its end after \"...\": %s (%zu bytes of text)",
        std::string("\\graceui.dll").size() + 361, named ? "yes" : "NO", text.size());
}

// Two copies of GraceUI from two folders, each asked for ABI 1's table at the same moment from a thread of its own:
// exactly one answers (D72), and it names the other, once.
void run_copies(const std::wstring& dll) {
  const std::wstring folder = folder_of_this_program() + L"copies";
  CreateDirectoryW(folder.c_str(), nullptr);
  const std::wstring copy = folder + L"\\graceui.dll";
  CopyFileW(dll.c_str(), copy.c_str(), FALSE);
  GraceUi first;
  GraceUi second;
  if (!first.load(dll) || !second.load(copy) || first.module == second.module) {
    fatal("the two copies of graceui.dll did not load as two modules");
  }
  std::atomic<int> ready{0};
  std::atomic<bool> go{false};
  const void* tables[2] = {};
  const auto ask = [&](const GraceUi& grace, const void*& out) {
    ready.fetch_add(1);
    while (!go.load()) {
      std::this_thread::yield();
    }
    out = grace.request_api(1);
  };
  std::thread a([&] { ask(first, tables[0]); });
  std::thread b([&] { ask(second, tables[1]); });
  while (ready.load() < 2) {
    std::this_thread::yield();
  }
  go.store(true);
  a.join();
  b.join();
  const bool one = (tables[0] != nullptr) != (tables[1] != nullptr);
  const GraceUi& active = tables[0] != nullptr ? first : second;
  const GraceUi& idle = tables[0] != nullptr ? second : first;
  const char* idle_name = tables[0] != nullptr ? "copies\\graceui.dll" : "graceui.dll";
  // Asked again, each answers as before, and nobody is named twice.
  const void* active_again = active.request_api(1);
  const void* idle_again = idle.request_api(1);
  const GraceUiTestState active_state = active.state();
  const GraceUiTestState idle_state = idle.state();
  const std::vector<GraceUiTestNotice> notices = active.notices();
  const bool named = notices.size() == 1 && notices[0].owner == 0 &&
                     std::string_view(notices[0].text).find(std::string(": ") + idle_name) != std::string_view::npos;
  check(one && active_again == tables[tables[0] != nullptr ? 0 : 1] && idle_again == nullptr &&
            idle_state.host == GRACEUI_TEST_HOST_IDLE_COPY && idle_state.init_threads_started == 0 &&
            active_state.init_threads_started == 1 && active_state.copies_named == 1 && named,
        "two copies at once",
        "asked at once from two threads, %s answered a table (%s), the other idles (state %u, %u init threads); the "
        "active one named %u copy in %zu notice, once: \"%s\"",
        one ? "exactly one" : "NOT EXACTLY ONE", tables[0] != nullptr ? "the first folder's" : "the second folder's",
        idle_state.host, idle_state.init_threads_started, active_state.copies_named, notices.size(),
        notices.empty() ? "" : notices[0].text);
  active.print_log();
}

// The example finds a copy of GraceUI under another file name by its scan of the loaded modules (D70).
// ---- graceui-sys with GraceUI not installed (D164): nothing answers, no module is named graceui.dll and the folder
// holds no GraceUI\graceui.dll, so a look says so and GRACEUI_SYS_STOP_IF_ABSENT stops at once, not after 30 s.
// ---- The in-game menu (D167): GraceUI › Menu drawn by the host on F5, as the input holder of kind menu, at 1920 by
// 1080; its keys go to GraceUI's own thread, which answers its settings at its one entry point and lays the page out
// again; the present thread draws the newest list, allocating nothing; the one close routine ends it on every path.
// Set GRACE_SHOTS to a folder to keep two screenshots there for the owner's look review (BMP, the frame as presented).

void save_shot(const Frame& frame, const char* name) {
  char folder[1024];
  const DWORD length = GetEnvironmentVariableA("GRACE_SHOTS", folder, sizeof folder);
  if (length == 0 || length >= sizeof folder) {
    return;
  }
  const std::string path = std::string(folder) + "\\" + name;
  const std::uint32_t row = (frame.width * 3 + 3) & ~3u;
  const std::uint32_t bytes = row * frame.height;
  std::vector<unsigned char> out(54 + static_cast<std::size_t>(bytes), 0);
  const auto put32 = [&](std::size_t at, std::uint32_t value) {
    for (std::size_t i = 0; i < 4; ++i) {
      out[at + i] = static_cast<unsigned char>(value >> (8 * i));
    }
  };
  out[0] = 'B';
  out[1] = 'M';
  put32(2, 54 + bytes);
  put32(10, 54);
  put32(14, 40);
  put32(18, frame.width);
  put32(22, frame.height);
  out[26] = 1;
  out[28] = 24;
  put32(34, bytes);
  std::size_t at = 54;
  for (UINT y = frame.height; y-- > 0;) {  // bottom-up, BGR
    for (UINT x = 0; x < frame.width; ++x) {
      const std::uint32_t pixel = frame.at(x, y);
      out[at + x * 3 + 0] = static_cast<unsigned char>(channel(pixel, 16));
      out[at + x * 3 + 1] = static_cast<unsigned char>(channel(pixel, 8));
      out[at + x * 3 + 2] = static_cast<unsigned char>(channel(pixel, 0));
    }
    at += row;
  }
  const HANDLE file = CreateFileA(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  DWORD written = 0;
  const bool ok = file != INVALID_HANDLE_VALUE &&
                  WriteFile(file, out.data(), static_cast<DWORD>(out.size()), &written, nullptr) && written == out.size();
  if (file != INVALID_HANDLE_VALUE) {
    CloseHandle(file);
  }
  if (!ok) {
    std::printf("   (could not write %s)\n", name);
    return;
  }
  std::printf("   (saved %s)\n", name);
}

// Frames until the menu has published more than `lists` lists and drawn one of them, at most 3 s.
GraceUiTestMenu menu_after(Game& game, const GraceUi& grace, std::uint64_t lists) {
  GraceUiTestMenu menu = grace.menu();
  for (int i = 0; i < 150 && (menu.lists <= lists || menu.frames == 0); ++i) {
    game.frame(kInputColour, PresentWith::present);
    Sleep(20);
    menu = grace.menu();
  }
  frames(game, 2);
  // An open's fade in (D271, 120 ms): drawn whole before a check reads its pixels.
  menu = grace.menu();
  for (int i = 0; i < 50 && menu.open != 0 && menu.alpha_milli < 1000; ++i) {
    game.frame(kInputColour, PresentWith::present);
    Sleep(10);
    menu = grace.menu();
  }
  return menu;
}

// After a close: frames until the menu is drawn no longer, its fade out over (D271), before a check reads pixels.
void faded_out(Game& game, const GraceUi& grace) {
  for (int i = 0; i < 80; ++i) {
    const GraceUiTestMenu menu = grace.menu();
    if (menu.open == 0 && menu.alpha_milli == 0) {
      break;
    }
    game.frame(kInputColour, PresentWith::present);
    Sleep(10);
  }
}

void press(HWND window, UINT vk, UINT scan) {
  post_key(window, vk, scan, true, false);
  post_key(window, vk, scan, false, false);
}

void run_menu(const std::wstring& dll) {
  Game game(false, 1920, 1080);
  const HWND window = game.window();
  cursor_into(window);
  GraceUi grace;
  if (!grace.load(dll)) {
    fatal("graceui.dll did not load, or lacks the test exports");
  }
  start_host(game, grace);
  for (int i = 0; i < 150 && grace.state().atlas_ready == 0; ++i) {
    game.frame(kInputColour, PresentWith::present);
    Sleep(20);
  }
  const GraceUiTestState warm = grace.state();
  const GraceUiTestMenu faces = grace.menu();
  check(warm.atlas_ready == 1 && warm.faces_baked == 1 &&
            faces.faces == static_cast<std::uint32_t>(grace::tokens::kTypeCount) &&  // a face a role (12 from D372)
            std::fabs(faces.baked_scale - 1.25f) < 0.001f,
        "menu's faces",
        "the atlas, %ux%u, holds the notices' face and the menu's %u, one a type role, baked at %.2f, the effective "
        "scale (1080 / 1080 x ui.scale's default 1.25)",
        warm.atlas_width, warm.atlas_height, faces.faces, faces.baked_scale);

  // 0. The menu closed: frames add to the frame costs alone, none to the menu's (D338); the state names the back
  // buffer's size and that this is no Steam Deck (no Steam here, and no SteamDeck variable).
  grace.reset_counters();
  for (int i = 0; i < 30; ++i) {
    game.frame(kInputColour, PresentWith::present);
    Sleep(5);
  }
  const std::uint32_t closed_menu_frames = menu_frames(grace);
  const std::uint32_t closed_frames = frame_costs(grace).count;
  const GraceUiTestState sized = grace.state();
  check(closed_menu_frames == 0 && closed_frames > 0 && sized.buffer_width == 1920 && sized.buffer_height == 1080 &&
            sized.steam_deck == GRACEUI_TEST_DECK_NO && panel_cost_frames(grace) == 0,
        "menu's frames apart",
        "the menu closed: %u frames' costs, %u of them the menu's, %u a panel's (GraceUI's own drawing is none, D340); "
        "the back buffer %ux%u, Steam Deck %u (1 is no)",
        closed_frames, closed_menu_frames, panel_cost_frames(grace), sized.buffer_width, sized.buffer_height,
        sized.steam_deck);

  // 1. F5 opens the menu: the menu holds input (GraceUI's, owner 0), its first list is laid out on GraceUI's thread and
  // drawn; the Menu page, focus on its first control; the press never reaches the game.
  g_seen = Seen{};
  press(window, VK_F5, kScanF5);
  GraceUiTestMenu menu = menu_after(game, grace, 0);
  GraceUiTestInput input = grace.input();
  const Frame grace_shot = game.frame_and_read(kInputColour, PresentWith::present);
  check(menu.open == 1 && input.holder_kind == GRACEUI_TEST_KIND_MENU && input.holder_owner == 0 && menu.frames > 0 &&
            std::strcmp(menu.page, "graceui.menu") == 0 && std::strcmp(menu.focused, "setting:ui.scale") == 0 &&
            std::fabs(menu.scale - 1.25f) < 0.001f && g_seen.key_down[VK_F5] + g_seen.key_up[VK_F5] == 0,
        "menu opens",
        "F5: the menu %s input (holder kind %u, owner %u); %llu lists laid out at %.2f, %llu frames drawn; page %s, "
        "focus %s; "
        "the last layout took %u us on GraceUI's thread, %u vertices, %u indices, %u commands; F5's messages reaching "
        "the game: %d",
        menu.open != 0 ? "holds" : "DOES NOT HOLD", input.holder_kind, input.holder_owner,
        static_cast<unsigned long long>(menu.lists), menu.scale, static_cast<unsigned long long>(menu.frames), menu.page,
        menu.focused, menu.layout_us, menu.vertices, menu.indices, menu.commands,
        g_seen.key_down[VK_F5] + g_seen.key_up[VK_F5]);
  // The page drew: the rail's ground at the left, the page's at the right, neither the game's clear colour.
  const int game_left = count_near(grace_shot, 20, 400, 200, 600, Colour{kInputColour.r, kInputColour.g, kInputColour.b}, 4);
  const int game_right = count_near(grace_shot, 900, 600, 1500, 900, Colour{kInputColour.r, kInputColour.g, kInputColour.b}, 4);
  check(game_left < 20 && game_right < 60, "menu drawn",
        "the rail and the page cover the game (pixels near the game's own colour, text's edges among them: %d of "
        "36000 in the rail, %d of 180000 in the page)",
        game_left, game_right);
  save_shot(grace_shot, "menu-grace-1920x1080.bmp");
  // The Grace pointer (G31, D178) at the mouse: its gold edge in the box it covers at 1.25, and none of Dear ImGui's
  // white arrow.
  {
    const GraceUiTestInput at = grace.input();
    const UINT x = static_cast<UINT>(std::max(at.imgui_mouse_x, 2));
    const UINT y = static_cast<UINT>(std::max(at.imgui_mouse_y, 2));
    const int gold = count_near(grace_shot, x, y, x + 20, y + 26, Colour{0xE3, 0xC5, 0x79}, 24);
    const int white = count_near(grace_shot, x - 2, y - 2, x + 22, y + 28, Colour{255, 255, 255}, 8);
    check(at.imgui_draws_cursor == 1 && gold >= 30 && white == 0, "menu: the Grace pointer",
          "at %u,%u: %d pixels of its gold edge, %d white", x, y, gold, white);
  }

  // 2. → raises ui.scale by its step: GraceUI's store takes it, and the page is laid out again at the new scale.
  press(window, VK_RIGHT, 0x4D);
  menu = menu_after(game, grace, menu.lists);
  const std::string scale = grace.setting("ui.scale");
  check(scale == "1.3" && std::fabs(menu.scale - 1.3f) < 0.001f && menu.refusals == 0, "menu: a slider",
        "→ on Menu size: ui.scale %s, laid out again at %.2f", scale.c_str(), menu.scale);

  // 3. ↓ and → choose Grace Clear: its colours replace Grace's in the next frame; R resets it, and the scale too.
  press(window, VK_DOWN, 0x50);
  press(window, VK_RIGHT, 0x4D);
  menu = menu_after(game, grace, menu.lists);
  const std::string clear = grace.setting("ui.menu.theme");
  const Frame clear_shot = game.frame_and_read(kInputColour, PresentWith::present);
  int changed_pixels = 0;
  for (std::size_t i = 0; i < clear_shot.pixels.size() && i < grace_shot.pixels.size(); ++i) {
    changed_pixels += clear_shot.pixels[i] != grace_shot.pixels[i] ? 1 : 0;
  }
  const bool colours_changed = changed_pixels > 10000;
  save_shot(clear_shot, "menu-clear-1920x1080.bmp");
  press(window, 'R', 0x13);
  press(window, VK_UP, 0x48);
  press(window, 'R', 0x13);
  menu = menu_after(game, grace, menu.lists);
  check(clear == "\"clear\"" && colours_changed && grace.setting("ui.menu.theme") == "\"grace\"" &&
            grace.setting("ui.scale") == "1.25" && std::strcmp(menu.focused, "setting:ui.scale") == 0,
        "menu: a choice and reset",
        "→ on Theme: %s, %d pixels redrawn in Grace Clear; R reset it to %s and, on Menu size, ui.scale to %s",
        clear.c_str(), changed_pixels, grace.setting("ui.menu.theme").c_str(), grace.setting("ui.scale").c_str());

  // 3b. A slider's typed entry (D266): Enter on Menu size opens GraceUI's field with its value, all of it chosen, so
  // "1.4" and Enter set it (keys and characters reach the menu in order, on one ring); "9" and Enter are refused in the
  // view, with the bounds on the row, and never reach the store; R puts it back for what follows.
  const std::uint32_t refusals_before = menu.refusals;
  press(window, VK_RETURN, 0x1C);
  menu = menu_after(game, grace, menu.lists);
  const std::string field_hints = menu.footer;
  for (const char c : std::string("1.4")) {
    PostMessageW(window, WM_CHAR, static_cast<WPARAM>(c), 1);
  }
  press(window, VK_RETURN, 0x1C);
  for (int i = 0; i < 150 && grace.setting("ui.scale") != "1.4"; ++i) {
    game.frame(kInputColour, PresentWith::present);
    Sleep(20);
  }
  menu = menu_after(game, grace, grace.menu().lists);
  const std::string typed_scale = grace.setting("ui.scale");
  const float typed_layout = menu.scale;
  press(window, VK_RETURN, 0x1C);
  PostMessageW(window, WM_CHAR, '9', 1);
  press(window, VK_RETURN, 0x1C);
  bool bounds_shown = false;
  for (int i = 0; i < 150 && !bounds_shown; ++i) {
    game.frame(kInputColour, PresentWith::present);
    Sleep(20);
    bounds_shown = grace.menu_shows("Type a number from 0.75× to 1.50×.") != 0;
  }
  menu = menu_after(game, grace, grace.menu().lists);
  const std::string kept_scale = grace.setting("ui.scale");
  const std::uint32_t refusals_after = menu.refusals;
  press(window, 'R', 0x13);
  for (int i = 0; i < 150 && grace.setting("ui.scale") != "1.25"; ++i) {
    game.frame(kInputColour, PresentWith::present);
    Sleep(20);
  }
  menu = menu_after(game, grace, grace.menu().lists);
  check(field_hints == "Enter  Set    Esc  Cancel" && typed_scale == "1.4" && std::fabs(typed_layout - 1.4f) < 0.001f &&
            bounds_shown && kept_scale == "1.4" && refusals_after == refusals_before &&
            grace.setting("ui.scale") == "1.25" && std::strcmp(menu.focused, "setting:ui.scale") == 0,
        "menu: a slider's typed entry",
        "Enter on Menu size: \"%s\"; \"1.4\" set ui.scale %s, laid out at %.2f; \"9\" %s, ui.scale kept %s, the store's "
        "refusals %u then %u; R reset it to %s",
        field_hints.c_str(), typed_scale.c_str(), typed_layout, bounds_shown ? "refused with the bounds on its row"
                                                                              : "NOT REFUSED IN WORDS",
        kept_scale.c_str(), refusals_before, refusals_after, grace.setting("ui.scale").c_str());

  // 3c. A held key's characters (D270). `/` held: its press opens search (its character), and its repeats (bit 30,
  // the key already down, on the key and on its character as TranslateMessage would post them) type nothing into the
  // field it opened. A letter pressed in the field and held types its repeats, as in any field. Esc leaves search, ↓
  // goes back to the page (only if search opened, so that what follows starts where it expects).
  const auto key_and_character = [&](UINT vk, UINT scan, wchar_t character, bool repeat) {
    post_key(window, vk, scan, true, repeat);
    PostMessageW(window, WM_CHAR, static_cast<WPARAM>(character), key_lparam(scan, repeat, false));
  };
  key_and_character(VK_OEM_2, 0x35, L'/', false);
  key_and_character(VK_OEM_2, 0x35, L'/', true);
  key_and_character(VK_OEM_2, 0x35, L'/', true);
  post_key(window, VK_OEM_2, 0x35, false, false);
  for (int i = 0; i < 100 && std::string_view(grace.menu().focused) != "search"; ++i) {
    frames(game, 1);
    Sleep(20);
  }
  frames(game, 6);
  menu = menu_after(game, grace, 0);
  const std::string slash_focus(menu.focused);
  const bool slashes_typed = grace.menu_shows("//") != 0;
  bool letters_typed = false;
  if (slash_focus == "search") {
    key_and_character('K', 0x25, L'k', false);
    key_and_character('K', 0x25, L'k', true);
    key_and_character('K', 0x25, L'k', true);
    post_key(window, 'K', 0x25, false, false);
    for (int i = 0; i < 100 && !letters_typed; ++i) {
      frames(game, 1);
      Sleep(20);
      letters_typed = grace.menu_shows("kkk") != 0;
    }
    const std::uint64_t typed_lists = grace.menu().lists;
    press(window, VK_ESCAPE, kScanEscape);
    menu = menu_after(game, grace, typed_lists);  // the field closed on GraceUI's thread, so that ↓ is no field's
    press(window, VK_DOWN, 0x50);
    for (int i = 0; i < 100 && std::string_view(grace.menu().focused) != "setting:ui.scale"; ++i) {
      frames(game, 1);
      Sleep(20);
    }
  }
  menu = menu_after(game, grace, 0);
  check(slash_focus == "search" && !slashes_typed && letters_typed && std::strcmp(menu.focused, "setting:ui.scale") == 0,
        "menu: a held key's characters",
        "/ held: focus on %s, %s; k held in the field: %s; Esc and ↓: focus on %s", slash_focus.c_str(),
        slashes_typed ? "ITS REPEATS TYPED INTO SEARCH" : "nothing typed", letters_typed ? "\"kkk\"" : "NOT TYPED",
        menu.focused);

  // 4. Its frames cost the present thread little and allocate nothing (invariant 10): the list is lent, never copied.
  // At 1920 by 1080 Mesa's software renderer fills the screen on the machine's own cores, which the present thread
  // shares, so the budget is held at the other scenarios' 640 by 360; the full size is measured and printed.
  const CostWindows full = cost_windows(grace, 1000.0, [&] { frames(game, 120); });
  const GraceUiTestMenu counted = grace.menu();
  game.resize(640, 360);
  menu = menu_after(game, grace, grace.menu().lists);
  const CostWindows compact = cost_windows(grace, 1000.0, [&] { frames(game, 120); });
  const std::uint32_t open_menu_frames = menu_frames(grace);
  const std::uint32_t open_frames = frame_costs(grace).count;
  check(open_frames > 0 && open_menu_frames == open_frames, "menu's frames counted",
        "the menu open: %u frames' costs, %u of them the menu's, as the spike's observer reads them (D338)",
        open_frames, open_menu_frames);
  check(compact.best().costs.own.p99_us <= 1000.0 && compact.allocations() == 0 && full.allocations() == 0 &&
            compact.every([](const CostWindow& run) { return run.after.frames_drawn > run.before.frames_drawn; }),
        "menu frame cost",
        "with the menu open, own work median / p99 in us: at 640x360 %s (budget: p99 1000 us, the least window's); at "
        "1920x1080 %s (measured); allocations and frees on the present thread: %llu; the list at 1920x1080: %u "
        "vertices, %u indices, %u commands, laid out in %u us on GraceUI's thread",
        compact.text().c_str(), full.text().c_str(),
        static_cast<unsigned long long>(compact.allocations() + full.allocations()), counted.vertices, counted.indices,
        counted.commands, counted.layout_us);
  game.resize(1920, 1080);
  menu = menu_after(game, grace, grace.menu().lists);

  // 5. Every way out ends it through the one close routine: Esc to the rail and Esc again (released); F5 (the menu
  // key); a provider's danger (invariant 9), after which F5 opens nothing and says why. It reopens where it was.
  // The fades (§3.10, D271) are counted as it goes: frames drawn fading out after each close, fading in after each open.
  const auto fade_for = [&](DWORD ms) {  // frames presented for `ms`, for a fade to run its course
    const DWORD start = GetTickCount();
    while (GetTickCount() - start < ms) {
      game.frame(kInputColour, PresentWith::present);
      Sleep(10);
    }
  };
  const GraceUiTestMenu before_esc = grace.menu();
  const GraceUiTestState alloc_before = grace.state();
  press(window, VK_ESCAPE, kScanEscape);
  press(window, VK_ESCAPE, kScanEscape);
  for (int i = 0; i < 100 && grace.menu().open != 0; ++i) {
    frames(game, 1);  // one at a time, so that what is drawn after input went back is seen
    Sleep(5);
  }
  const GraceUiTestInput escaped = grace.input();
  const GraceUiTestMenu esc_released = grace.menu();
  fade_for(400);
  const GraceUiTestMenu esc_faded = grace.menu();
  fade_for(200);
  const GraceUiTestMenu esc_after = grace.menu();
  press(window, VK_F5, kScanF5);
  menu = menu_after(game, grace, grace.menu().lists);
  const std::string reopened_on = menu.page;
  fade_for(300);
  const GraceUiTestMenu reopened = grace.menu();
  const GraceUiTestState alloc_after = grace.state();
  press(window, VK_F5, kScanF5);
  frames(game, 3);
  const GraceUiTestInput by_key = grace.input();
  fade_for(400);
  const GraceUiTestMenu key_faded = grace.menu();
  press(window, VK_F5, kScanF5);
  menu = menu_after(game, grace, grace.menu().lists);
  fade_for(300);
  const GraceUiTestMenu before_danger = grace.menu();
  grace.set_world(GRACEUI_TEST_WORLD_DANGER);
  frames(game, 3);
  const GraceUiTestInput by_danger = grace.input();
  fade_for(400);
  const GraceUiTestMenu danger_faded = grace.menu();
  const std::uint32_t notices_before = static_cast<std::uint32_t>(grace.notices().size());
  press(window, VK_F5, kScanF5);
  frames(game, 3);
  std::string why_not;
  for (const GraceUiTestNotice& notice : grace.notices()) {
    if (notice.owner == 0 && std::strstr(notice.text, "Not now") != nullptr) {
      why_not = notice.text;
    }
  }
  const GraceUiTestMenu after_danger = grace.menu();
  grace.set_world(0);
  frames(game, 2);
  check(escaped.holder_kind == 0 && escaped.last_close_reason == GRACEUI_TEST_CLOSED_RELEASED &&
            reopened_on == "graceui.menu" && by_key.holder_kind == 0 &&
            by_key.last_close_reason == GRACEUI_TEST_CLOSED_MENU_KEY && by_danger.holder_kind == 0 &&
            by_danger.last_close_reason == GRACEUI_TEST_CLOSED_DANGER && after_danger.open == 0 &&
            why_not == "Not now: you are in danger." && g_seen.key_down[VK_F5] + g_seen.key_up[VK_F5] == 0 &&
            g_seen.key_down[VK_ESCAPE] + g_seen.key_up[VK_ESCAPE] == 0,
        "menu closes",
        "Esc, Esc: %s; F5 reopened it on %s and F5 closed it (%s); danger closed it (%s), and F5 then said \"%s\" "
        "(%u notices before); F5's and Esc's messages reaching the game: %d",
        reason_name(escaped.last_close_reason), reopened_on.c_str(), reason_name(by_key.last_close_reason),
        reason_name(by_danger.last_close_reason), why_not.c_str(), notices_before,
        g_seen.key_down[VK_F5] + g_seen.key_up[VK_F5] + g_seen.key_down[VK_ESCAPE] + g_seen.key_up[VK_ESCAPE]);
  // Each counted by its holder's kind and its way out, as the spike's observer reads them for run B (U3, D339).
  const std::uint32_t key_closes =
      by_key.menu_closes[GRACEUI_TEST_CLOSED_MENU_KEY] - escaped.menu_closes[GRACEUI_TEST_CLOSED_MENU_KEY];
  const std::uint32_t danger_closes =
      by_danger.menu_closes[GRACEUI_TEST_CLOSED_DANGER] - by_key.menu_closes[GRACEUI_TEST_CLOSED_DANGER];
  const std::uint32_t panel_closes = by_danger.panel_closes[GRACEUI_TEST_CLOSED_MENU_KEY] +
                                     by_danger.panel_closes[GRACEUI_TEST_CLOSED_DANGER] -
                                     escaped.panel_closes[GRACEUI_TEST_CLOSED_MENU_KEY] -
                                     escaped.panel_closes[GRACEUI_TEST_CLOSED_DANGER];
  check(escaped.menu_closes[GRACEUI_TEST_CLOSED_RELEASED] >= 1 && key_closes == 1 && danger_closes == 1 &&
            panel_closes == 0,
        "menu closes counted",
        "the menu's closes by way out: by Esc %u so far, by F5 %u, by danger %u; a panel's by either %u (D339)",
        escaped.menu_closes[GRACEUI_TEST_CLOSED_RELEASED], key_closes, danger_closes, panel_closes);
  // §8's first frames after F5 (D342): the two openings above (after Esc, and after the menu key) counted, the opening
  // F5 refused under danger not, and the worst of their first frames measured (printed: Mesa's renderer shares the
  // present thread's cores, so the budget is judged in game).
  const GraceUiTestState opened = grace.state();
  const std::uint32_t openings = opened.menu_openings - alloc_before.menu_openings;
  check(openings == 2 && opened.menu_opening_max_us > 0, "menu's openings counted",
        "%u openings since step 5 began (the danger's F5 opened nothing); the worst of their first five frames: "
        "GraceUI's own work %u us (budget in game: 1200 us, 1.5 times the menu's, §8)",
        openings, opened.menu_opening_max_us);

  // The fades: Esc's close drawn fading out after input went back, and then not at all; F5's open fading in to whole;
  // F5's close fading out; danger's close at once. Then Reduce motion on (Enter on its row): Esc's close and F5's open
  // at once, with no fading frame; off again for what follows.
  const std::uint32_t esc_out = esc_faded.fade_out_frames - before_esc.fade_out_frames;
  const std::uint32_t esc_out_after_release = esc_faded.fade_out_frames - esc_released.fade_out_frames;
  const std::uint32_t open_in = reopened.fade_in_frames - esc_after.fade_in_frames;
  const std::uint32_t key_out = key_faded.fade_out_frames - reopened.fade_out_frames;
  const std::uint32_t danger_out = danger_faded.fade_out_frames - before_danger.fade_out_frames;
  press(window, VK_F5, kScanF5);
  menu = menu_after(game, grace, grace.menu().lists);
  // The menu opens now: why it did not a moment ago is told no longer (D490).
  int still_told = 0;
  for (const GraceUiTestNotice& notice : grace.notices()) {
    still_told += notice.owner == 0 && std::strstr(notice.text, "Not now") != nullptr ? 1 : 0;
  }
  check(!why_not.empty() && menu.open == 1 && still_told == 0, "menu opens: its refusal goes",
        "danger over, F5 opened the menu (%s); \"%s\" shown still: %d", menu.open == 1 ? "yes" : "NO", why_not.c_str(),
        still_told);
  if (std::string_view(menu.focused).starts_with("rail:")) {
    press(window, VK_RIGHT, 0x4D);  // it reopens where it was left, on the rail: → into the page
    menu = menu_after(game, grace, menu.lists);
  }
  for (int i = 0; i < 10 && std::strcmp(menu.focused, "setting:ui.menu.reduce_motion") != 0; ++i) {
    press(window, VK_DOWN, 0x50);
    menu = menu_after(game, grace, menu.lists);
  }
  const bool on_motion = std::strcmp(menu.focused, "setting:ui.menu.reduce_motion") == 0;
  press(window, VK_RETURN, 0x1C);
  for (int i = 0; i < 150 && grace.setting("ui.menu.reduce_motion") != "true"; ++i) {
    frames(game, 1);
    Sleep(20);
  }
  fade_for(200);
  const GraceUiTestMenu still_before = grace.menu();
  press(window, VK_ESCAPE, kScanEscape);
  press(window, VK_ESCAPE, kScanEscape);
  for (int i = 0; i < 50 && grace.menu().open != 0; ++i) {
    frames(game, 1);
    Sleep(20);
  }
  fade_for(400);
  press(window, VK_F5, kScanF5);
  menu = menu_after(game, grace, grace.menu().lists);
  fade_for(300);
  const GraceUiTestMenu still_after = grace.menu();
  const std::string still_setting = grace.setting("ui.menu.reduce_motion");
  // Page Down and Page Up with Reduce motion on: the page's body comes at once (D272).
  press(window, VK_NEXT, 0x51);
  menu = menu_after(game, grace, still_after.lists);
  const std::string still_next_page(menu.page);
  press(window, VK_PRIOR, 0x49);
  menu = menu_after(game, grace, menu.lists);
  fade_for(200);
  const std::uint32_t still_body = grace.menu().body_fade_frames - still_after.body_fade_frames;
  if (std::string_view(menu.focused).starts_with("rail:")) {
    press(window, VK_RIGHT, 0x4D);  // from the rail, → into the page
    menu = menu_after(game, grace, menu.lists);
  }
  for (int i = 0; i < 10 && std::strcmp(menu.focused, "setting:ui.menu.reduce_motion") != 0; ++i) {
    press(window, VK_DOWN, 0x50);  // back to its row
    menu = menu_after(game, grace, menu.lists);
  }
  const std::string back_on(menu.focused);
  press(window, VK_RETURN, 0x1C);  // Reduce motion off again
  for (int i = 0; i < 150 && grace.setting("ui.menu.reduce_motion") != "false"; ++i) {
    frames(game, 1);
    Sleep(20);
  }
  press(window, VK_ESCAPE, kScanEscape);
  press(window, VK_ESCAPE, kScanEscape);
  for (int i = 0; i < 50 && grace.menu().open != 0; ++i) {
    frames(game, 1);
    Sleep(20);
  }
  fade_for(400);
  const std::uint64_t fade_allocations = (alloc_after.allocations + alloc_after.frees) -
                                         (alloc_before.allocations + alloc_before.frees);
  // A page change with Reduce motion off: the page's body fades in over 120 ms, each way (D272); then closed again.
  press(window, VK_F5, kScanF5);
  menu = menu_after(game, grace, grace.menu().lists);
  const GraceUiTestMenu before_pages = grace.menu();
  press(window, VK_NEXT, 0x51);
  menu = menu_after(game, grace, before_pages.lists);
  const std::string next_page(menu.page);
  const std::uint32_t body_next = menu.body_fade_frames - before_pages.body_fade_frames;
  const std::uint32_t whole_after_next = menu.alpha_milli;
  press(window, VK_PRIOR, 0x49);
  menu = menu_after(game, grace, menu.lists);
  const std::uint32_t body_back = menu.body_fade_frames - before_pages.body_fade_frames - body_next;
  press(window, VK_ESCAPE, kScanEscape);
  press(window, VK_ESCAPE, kScanEscape);
  for (int i = 0; i < 50 && grace.menu().open != 0; ++i) {
    frames(game, 1);
    Sleep(20);
  }
  faded_out(game, grace);
  const std::uint32_t still_out = still_after.fade_out_frames - still_before.fade_out_frames;
  const std::uint32_t still_in = still_after.fade_in_frames - still_before.fade_in_frames;
  check(esc_out >= 2 && esc_out_after_release >= 1 && esc_after.fade_out_frames == esc_faded.fade_out_frames &&
            open_in >= 2 && reopened.alpha_milli == 1000 && key_out >= 2 && danger_out == 0 && on_motion &&
            still_setting == "true" && back_on == "setting:ui.menu.reduce_motion" && still_out == 0 && still_in == 0 &&
            still_after.alpha_milli == 1000 &&
            grace.setting("ui.menu.reduce_motion") == "false" && grace.menu().open == 0 && fade_allocations == 0 &&
            still_next_page != "graceui.menu" && still_body == 0 && next_page != "graceui.menu" && body_next >= 2 &&
            body_back >= 2 && whole_after_next == 1000,
        "menu: it fades in and out",
        "Esc's close: %u frame(s) fading out, %u after input went back, %u more later; F5's open: %u fading in, then "
        "at %u/1000; F5's close: %u fading out; danger's: %u; with Reduce motion (%s, %s): %u fading out and %u in, "
        "at %u/1000; Reduce motion %s again; allocations and frees on the present thread across Esc's fade out and "
        "F5's fade in: %llu; a page's body: %u frame(s) drawn fading in after Page Down (to %s), %u after Page Up, "
        "whole at %u/1000, none with Reduce motion (%s: %u)",
        esc_out, esc_out_after_release, esc_after.fade_out_frames - esc_faded.fade_out_frames, open_in,
        reopened.alpha_milli, key_out, danger_out, on_motion ? "its row found" : "ITS ROW NOT FOUND",
        still_setting.c_str(), still_out, still_in, still_after.alpha_milli,
        grace.setting("ui.menu.reduce_motion").c_str(), static_cast<unsigned long long>(fade_allocations), body_next,
        next_page.c_str(), body_back, whole_after_next, still_next_page.c_str(), still_body);
  DeleteFileW(settings_file_of(dll).c_str());  // nothing kept for the next scenario (D179)
  check(grace.menu().off == 0 && grace.state().render_off == 0, "menu: still on", "no fault in the menu or the render "
        "path after every check");
  grace.print_log();
}

// ---- The spaces across the ABI (D169), end to end in graceui.dll under Wine: a mod registers the demo space for both
// views, and GraceUI's server starts for it; the harness is a browser too (the server suite's client), taking the
// session's cookie from the GraceUI folder's page, a ticket, and a WebSocket whose welcome names both spaces. A view's
// sub reaches the mod as a frame from poll and its state reaches the view; a command reaches it with a reply handle (a
// buffer too small kept for the next poll), and its answer reaches the one view that asked, once. A setting the browser
// changes is the menu's too (one store). When the mod disconnects, its space goes, and the server stops: no socket.

struct SpaceEvent {
  GraceUiStatus status = GRACEUI_FAULT;
  std::uint32_t kind = GRACEUI_EVENT_NONE;
  std::uint64_t reply = 0;
  std::uint64_t length = 0;
  std::string frame;
};

SpaceEvent poll_space(const GraceUiApi1* table, GraceUiConsumer mod, std::uint64_t capacity = 16384) {
  std::vector<char> buffer(static_cast<std::size_t>(capacity) + 1);
  GraceUiEvent event{};
  event.size = sizeof event;
  event.frame = buffer.data();
  event.frame_capacity = capacity;
  SpaceEvent out;
  out.status = table->poll(mod, &event);
  out.kind = event.kind;
  out.reply = event.reply;
  out.length = event.frame_length;
  if (out.status == GRACEUI_OK) {
    out.frame.assign(buffer.data(), static_cast<std::size_t>(event.frame_length));
  }
  return out;
}

// Polls (with frames between) until the mod has an event of its space, at most 3 s. The display's event (D180), which
// every mod polling at 1.2's size gets after warm-up, is not a space's: it is passed over.
SpaceEvent wait_space(Game& game, const GraceUiApi1* table, GraceUiConsumer mod, std::uint64_t capacity = 16384) {
  SpaceEvent event;
  for (int i = 0; i < 150; ++i) {
    event = poll_space(table, mod, capacity);
    if (event.status == GRACEUI_OK && event.kind == GRACEUI_EVENT_DISPLAY) {
      continue;
    }
    if (event.status != GRACEUI_OK || event.kind != GRACEUI_EVENT_NONE) {
      return event;
    }
    game.frame(kInputColour, PresentWith::present);
    Sleep(20);
  }
  return event;
}

// A test build's free port (D234): with GRACEUI_TEST_PORT=free the browser view is served on a port the system gave,
// not the settings' 8642, and the page loads there; GraceUI's settings file is not changed.
// ---- D235: the test build's heap guard. GraceUI's own blocks are guarded from the DLL's load and checked on GraceUI's
// thread; each kind of breach a probe makes is found and recorded (not raised), with its block's size and a maker in
// graceui.dll, and GraceUI goes on drawing. A breach that is not a probe's ends its process: a handler first in the
// process's list (as the spike observer's recorder is) sees it first, and without one GraceUI's own ends the run.
bool in_module(std::uint64_t address, HMODULE module) {
  HMODULE found = nullptr;
  // SAFETY: an address given as a number, read by GetModuleHandleExW only to find the module it lies in.
  return address != 0 &&
         GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                            reinterpret_cast<LPCWSTR>(static_cast<std::uintptr_t>(address)), &found) &&
         found == module;
}

std::wstring this_program();
int run_child(const std::wstring& dll, const wchar_t* scenario, std::wstring program);

void run_heap_guard(const std::wstring& dll) {
  SetEnvironmentVariableW(L"GRACEUI_TEST_HEAP_GUARD", L"on");  // whatever the run: this scenario is the guard's own
  SetEnvironmentVariableW(L"GRACEUI_TEST_HEAP_CHECK_MS", L"200");
  Game game(false);
  GraceUi grace;
  if (!grace.load(dll)) {
    fatal("graceui.dll did not load, or lacks the test exports");
  }
  start_host(game, grace);
  until_atlas(game, grace);
  frames(game, 5);
  GraceUiTestHeapGuard on = grace.heap_guard();
  for (int i = 0; i < 150 && (on.checks < 2 || on.stats_read == 0); ++i) {
    frames(game, 1);
    Sleep(20);
    on = grace.heap_guard();
  }
  check(on.on == 1 && on.stats_read == 1 && on.check_period_ms == 200 && on.check_max_us > 0 && on.made > 0 && on.live_blocks > 0 && on.checks >= 2 &&
            on.blocks_checked > 0 && on.breaches == 0 && on.breach.breach == 0 && on.last_check_ms != 0,
        "heap guard: GraceUI's own blocks guarded and checked",
        "%llu blocks made, %llu live (%llu bytes), %llu kept after their free; %llu whole checks every %u ms, over "
        "%llu blocks, the longest %llu us; %llu breaches",
        static_cast<unsigned long long>(on.made), static_cast<unsigned long long>(on.live_blocks),
        static_cast<unsigned long long>(on.live_bytes), static_cast<unsigned long long>(on.quarantined_blocks),
        static_cast<unsigned long long>(on.checks), on.check_period_ms,
        static_cast<unsigned long long>(on.blocks_checked), static_cast<unsigned long long>(on.check_max_us),
        static_cast<unsigned long long>(on.breaches));

  struct Kind {
    std::uint32_t kind;
    const char* name;
    std::uint64_t size;
  };
  const Kind kinds[] = {{1, "written before its start", 24}, {2, "written past its end", 24},
                        {3, "written after its free", 24},   {4, "freed twice", 24},
                        {5, "not a block of the guard's", 0}};
  const std::uint64_t presents = grace.state().presents;
  bool found_each = true;
  std::string detail;
  for (const Kind& k : kinds) {
    const std::uint32_t found = grace.heap_guard_probe(k.kind, 0);
    const GraceUiTestHeapGuard after = grace.heap_guard();
    const bool maker = k.kind == 5 ? after.probe.maker[0] == 0 : in_module(after.probe.maker[0], grace.module);
    const bool sound = found == k.kind && after.probe.breach == k.kind && after.probe.size == k.size && maker &&
                       after.breach.breach == 0;
    found_each = found_each && sound;
    char line[160];
    std::snprintf(line, sizeof line, "%s%s: %s (%llu bytes, made %s)", detail.empty() ? "" : "; ", k.name,
                  sound ? "found" : "NOT FOUND AS IT SHOULD BE", static_cast<unsigned long long>(after.probe.size),
                  k.kind == 5 ? "by none" : maker ? "in graceui.dll" : "ELSEWHERE");
    detail += line;
  }
  // GraceUI goes on: the game presents through its detour, and its thread checks every block again.
  const std::uint64_t checks = grace.heap_guard().checks;
  GraceUiTestHeapGuard later = grace.heap_guard();
  for (int i = 0; i < 150 && later.checks < checks + 2; ++i) {
    frames(game, 1);
    Sleep(20);
    later = grace.heap_guard();
  }
  const std::uint64_t presents_after = grace.state().presents;
  check(found_each && presents_after > presents && later.checks >= checks + 2 && later.breach.breach == 0,
        "heap guard: each kind of breach found, with its block",
        "%s; then %llu presents through GraceUI's detour and %llu more whole checks, the session's breach none",
        detail.c_str(), static_cast<unsigned long long>(presents_after - presents),
        static_cast<unsigned long long>(later.checks - checks));
  SetEnvironmentVariableW(L"GRACEUI_TEST_HEAP_CHECK_MS", nullptr);

  for (const wchar_t* child : {L"heap-guard-seen", L"heap-guard-end"}) {
    std::fflush(stdout);
    const auto status = static_cast<DWORD>(run_child(dll, child, this_program()));
    const bool seen = std::wcscmp(child, L"heap-guard-seen") == 0;
    // GraceUI's own handler fails fast; Wine's RaiseFailFastException ends a process with STATUS_FAIL_FAST_EXCEPTION.
    const bool ended = status == GRACEUI_TEST_HEAP_GUARD_BREACH || (!seen && status == 0xC0000602u);
    check(ended, seen ? "heap guard: a breach seen first by a handler before GraceUI's"
                      : "heap guard: a breach ends its process, by GraceUI's own handler",
          "its process ended with %#lx%s", static_cast<unsigned long>(status),
          status == GRACEUI_TEST_HEAP_GUARD_BREACH ? " (the guard's code)"
          : status == 0xC0000602u                  ? " (a fail-fast)"
                                                   : " (NOT A BREACH'S END)");
  }
}

// GRACEUI_TEST_HEAP_GUARD=off: the test build makes GraceUI's blocks as a release build does, and the guard says so.
void run_heap_guard_off(const std::wstring& dll) {
  SetEnvironmentVariableW(L"GRACEUI_TEST_HEAP_GUARD", L"off");
  Game game(false);
  GraceUi grace;
  if (!grace.load(dll)) {
    fatal("graceui.dll did not load, or lacks the test exports");
  }
  start_host(game, grace);
  until_atlas(game, grace);
  frames(game, 5);
  const GraceUiTestHeapGuard off = grace.heap_guard();
  const std::uint32_t probe = grace.heap_guard_probe(2, 0);
  const bool logged = grace.logged("the heap guard is off (GRACEUI_TEST_HEAP_GUARD=off)");
  check(off.on == 0 && off.made == 0 && off.live_blocks == 0 && off.checks == 0 && probe == 0 && logged,
        "heap guard: off when GRACEUI_TEST_HEAP_GUARD=off",
        "on %u, %llu blocks made by it, %llu whole checks; a probe found %u; the log %s", off.on,
        static_cast<unsigned long long>(off.made), static_cast<unsigned long long>(off.checks), probe,
        logged ? "says so" : "DOES NOT SAY SO");
}

// The first handler in the list, as the spike observer's recorder is: it sees the breach and ends the process with its
// code, so that the harness knows it was seen before GraceUI's own handler.
LONG CALLBACK harness_sees_breach(EXCEPTION_POINTERS* pointers) {
  if (pointers->ExceptionRecord->ExceptionCode == GRACEUI_TEST_HEAP_GUARD_BREACH) {
    TerminateProcess(GetCurrentProcess(), GRACEUI_TEST_HEAP_GUARD_BREACH);
  }
  return EXCEPTION_CONTINUE_SEARCH;
}

void run_heap_guard_child(const std::wstring& dll, bool seen) {
  GraceUi grace;
  if (!grace.load(dll)) {
    fatal("graceui.dll did not load, or lacks the test exports");
  }
  if (grace.request_api(1) == nullptr) {  // the first request: the guard's own handler is added, last
    fatal("GraceUI_RequestApi(1) answered null");
  }
  if (seen) {
    AddVectoredExceptionHandler(1, &harness_sees_breach);
  }
  grace.heap_guard_probe(2, 1);  // a breach raised as a real one: it never returns
  std::printf("FAIL heap guard: a raised breach returned\n");
  std::fflush(stdout);
  ExitProcess(3);
}

void run_free_port(const std::wstring& dll) {
  namespace io = grace::serve::iotest;
  SetEnvironmentVariableW(L"GRACEUI_TEST_PORT", L"free");
  Game game(false);
  GraceUi grace;
  if (!grace.load(dll)) {
    fatal("graceui.dll did not load, or lacks the test exports");
  }
  const GraceUiApi1* table = start_host(game, grace);
  until_atlas(game, grace);
  const Connected demo = connect(table, request_for("demo", GRACEUI_VERSION_PACK(0, 1, 0), "The demo space", "notices"));
  const grace::pages::BuiltinSpace& space = grace::pages::builtin_spaces()[1];
  GraceUiSpaceDesc desc{};
  desc.size = sizeof desc;
  desc.views = GRACEUI_VIEW_GAME | GRACEUI_VIEW_BROWSER;
  desc.version = GRACEUI_VERSION_PACK(1, 0, 0);
  desc.pages = space.pages.data();
  desc.pages_length = space.pages.size();
  desc.settings = space.settings.data();
  desc.settings_length = space.settings.size();
  desc.increment = "0.2";
  desc.increment_length = 3;
  const GraceUiStatus registered = table->register_pages(demo.answer.consumer, &desc);
  GraceUiTestServer server = grace.server();
  for (int i = 0; i < 150 && server.running == 0; ++i) {
    frames(game, 1);
    Sleep(20);
    server = grace.server();
  }
  io::start_client_network();
  const auto port = static_cast<std::uint16_t>(server.port);
  const io::Reply page = server.running != 0 ? io::request(port, io::page_load(port)) : io::Reply{};
  const std::string kept = grace.setting("dashboard.port");
  check(registered == GRACEUI_OK && server.running == 1 && server.port != 8642 && server.port >= 1024 &&
            page.status == 200 && kept == "8642",
        "free port: the browser view on a port of the system's",
        "GRACEUI_TEST_PORT=free: the server %s on port %u; its page: %d; the settings' dashboard.port still %s",
        server.running != 0 ? "runs" : "DOES NOT RUN", server.port, page.status, kept.c_str());
  SetEnvironmentVariableW(L"GRACEUI_TEST_PORT", nullptr);
}

// The port held by another program as the game starts (D403), such as the dashboard of the closed game about to end:
// the server waits, says so on its page and in the log but not yet to the player, and serves once the port is let go.
void run_held_port(const std::wstring& dll) {
  namespace io = grace::serve::iotest;
  io::start_client_network();
  const std::uint16_t port = io::free_port();
  std::optional<io::PortHolder> holder(port);
  if (!holder->held()) {
    fatal("held port: the port could not be held");
  }
  SetEnvironmentVariableW(L"GRACEUI_TEST_PORT", std::to_wstring(port).c_str());
  Game game(false);
  GraceUi grace;
  if (!grace.load(dll)) {
    fatal("graceui.dll did not load, or lacks the test exports");
  }
  const GraceUiApi1* table = start_host(game, grace);
  until_atlas(game, grace);
  const Connected demo = connect(table, request_for("demo", GRACEUI_VERSION_PACK(0, 1, 0), "The demo space", "notices"));
  const grace::pages::BuiltinSpace& space = grace::pages::builtin_spaces()[1];
  GraceUiSpaceDesc desc{};
  desc.size = sizeof desc;
  desc.views = GRACEUI_VIEW_GAME | GRACEUI_VIEW_BROWSER;
  desc.version = GRACEUI_VERSION_PACK(1, 0, 0);
  desc.pages = space.pages.data();
  desc.pages_length = space.pages.size();
  desc.settings = space.settings.data();
  desc.settings_length = space.settings.size();
  desc.increment = "0.2";
  desc.increment_length = 3;
  const GraceUiStatus registered = table->register_pages(demo.answer.consumer, &desc);
  // Seven seconds: the first try and the one after it, both met by the holder.
  const ULONGLONG start = GetTickCount64();
  while (GetTickCount64() - start < 7000) {
    frames(game, 1);
    Sleep(20);
  }
  const GraceUiTestServer held = grace.server();
  const bool waits = grace.logged("it is tried again every few seconds");
  const std::size_t told = grace.notices().size();  // the mod's own aside, none: the player is not told yet
  holder.reset();
  GraceUiTestServer server = held;
  const ULONGLONG freed = GetTickCount64();
  while (server.running == 0 && GetTickCount64() - freed < 8000) {
    frames(game, 1);
    Sleep(20);
    server = grace.server();
  }
  const ULONGLONG took = GetTickCount64() - freed;
  const io::Reply page = server.running != 0 ? io::request(port, io::page_load(port)) : io::Reply{};
  check(registered == GRACEUI_OK && held.running == 0 && held.failed == 0 && waits && told == 0 &&
            server.running == 1 && server.port == port && page.status == 200 && grace.logged("the browser view's port was let go after"),
        "held port: tried again until it is let go",
        "held for 7 s: running %u, failed %u, the log %s, %zu notices; let go: served after %llu ms on the port asked "
        "for (%s), its page %d",
        held.running, held.failed, waits ? "says it is tried again" : "DOES NOT SAY SO", told, took,
        server.port == port ? "yes" : "NO", page.status);
  SetEnvironmentVariableW(L"GRACEUI_TEST_PORT", nullptr);
}

GraceUiTestMenu to_focus(Game& game, const GraceUi& grace, HWND window, const char* page, const std::string& focus,
                         bool open);

// Another port chosen while the first is held (D405): it is tried at once, its own wait told in the log anew; and an
// anti-cheat loaded during the wait is found before the server starts, however long after the first request.
void run_held_port_changed(const std::wstring& dll) {
  namespace io = grace::serve::iotest;
  io::start_client_network();
  const std::uint16_t port = io::free_port();
  std::optional<io::PortHolder> first(port);
  const std::uint16_t other = io::free_port();
  std::optional<io::PortHolder> second(other);
  if (!first->held() || !second->held() || port == other) {
    fatal("held port: two ports could not be held");
  }
  SetEnvironmentVariableW(L"GRACEUI_TEST_PORT", std::to_wstring(port).c_str());
  Game game(false);
  GraceUi grace;
  if (!grace.load(dll)) {
    fatal("graceui.dll did not load, or lacks the test exports");
  }
  const GraceUiApi1* table = start_host(game, grace);
  until_atlas(game, grace);
  const Connected demo = connect(table, request_for("demo", GRACEUI_VERSION_PACK(0, 1, 0), "The demo space", "notices"));
  const grace::pages::BuiltinSpace& space = grace::pages::builtin_spaces()[1];
  GraceUiSpaceDesc desc{};
  desc.size = sizeof desc;
  desc.views = GRACEUI_VIEW_BROWSER;  // the menu shows GraceUI's own pages
  desc.version = GRACEUI_VERSION_PACK(1, 0, 0);
  desc.pages = space.pages.data();
  desc.pages_length = space.pages.size();
  desc.settings = space.settings.data();
  desc.settings_length = space.settings.size();
  desc.increment = "0.2";
  desc.increment_length = 3;
  const GraceUiStatus registered = table->register_pages(demo.answer.consumer, &desc);
  constexpr const char* kAgain = "it is tried again every few seconds";
  const auto until_said = [&](std::size_t times) {
    const ULONGLONG from = GetTickCount64();
    while (grace.times_logged(kAgain) < times && GetTickCount64() - from < 10000) {
      frames(game, 1);
      Sleep(20);
    }
    return grace.times_logged(kAgain);
  };
  const std::size_t once = until_said(1);
  const GraceUiTestMenu on = to_focus(game, grace, game.window(), "graceui.browser", "setting:dashboard.port", true);
  const std::size_t before = grace.times_logged(kAgain);
  SetEnvironmentVariableW(L"GRACEUI_TEST_PORT", std::to_wstring(other).c_str());
  press(game.window(), VK_RIGHT, 0x4D);  // one port up
  const std::size_t twice = until_said(2);
  const std::string kept = grace.setting("dashboard.port");
  // An anti-cheat comes before the port is let go: its module is found by the check before the start.
  grace.set_anti_cheat_names(L"grace-harness", nullptr);
  first.reset();
  second.reset();
  bool ran = false;
  const ULONGLONG freed = GetTickCount64();
  while (!ran && GetTickCount64() - freed < 7000 && !grace.logged("GraceUI's module re-check found an anti-cheat")) {
    frames(game, 1);
    Sleep(20);
    ran = grace.server().running != 0;
  }
  frames(game, 30);
  ran = ran || grace.server().running != 0;
  const bool closed = grace.logged("GraceUI's module re-check found an anti-cheat: the browser view is closed for the "
                                   "rest of the session");
  check(registered == GRACEUI_OK && once == 1 && std::string_view(on.focused) == "setting:dashboard.port" &&
            before == 1 && twice == 2 && kept == "8643" && !ran && closed,
        "held port: another one tried at once, and an anti-cheat found before a late start",
        "held: said %zu times; the port changed on %s to %s: said %zu times; let go with this program's module an "
        "anti-cheat's: the server %s, the log %s",
        before, on.focused, kept.c_str(), twice, ran ? "RAN" : "never ran", closed ? "says why" : "DOES NOT SAY WHY");
  SetEnvironmentVariableW(L"GRACEUI_TEST_PORT", nullptr);
}

void run_pages(const std::wstring& dll) {
  namespace io = grace::serve::iotest;
  using grace::protocol::Json;
  Game game(false);
  GraceUi grace;
  if (!grace.load(dll)) {
    fatal("graceui.dll did not load, or lacks the test exports");
  }
  const GraceUiApi1* table = start_host(game, grace);
  until_atlas(game, grace);

  // 1. Registration: checked, one space a mod, its id the mod's; the server starts for a browser space.
  const Connected demo = connect(table, request_for("demo", GRACEUI_VERSION_PACK(0, 1, 0), "The demo space", "notices"));
  const Connected other = connect(table, request_for("lantern"));
  const grace::pages::BuiltinSpace& space = grace::pages::builtin_spaces()[1];
  const auto describe = [&](std::string_view pages, std::uint32_t views) {
    GraceUiSpaceDesc desc{};
    desc.size = sizeof desc;
    desc.views = views;
    desc.version = GRACEUI_VERSION_PACK(1, 0, 0);
    desc.pages = pages.data();
    desc.pages_length = pages.size();
    desc.settings = space.settings.data();
    desc.settings_length = space.settings.size();
    desc.increment = "0.2";
    desc.increment_length = 3;
    return desc;
  };
  // Page data written for a newer GraceUI (D264): refused, and GraceUI says so in one notice of its own, both minors
  // named; the mod's right page data is then taken as ever.
  std::string newer(space.pages);
  const std::string minor_now = "\"minor\":" + std::to_string(grace::protocol::kProtocolMinor);
  const std::size_t minor_at = newer.find(minor_now);
  if (minor_at != std::string::npos) {
    newer.replace(minor_at, minor_now.size(), "\"minor\":" + std::to_string(grace::protocol::kProtocolMinor + 1));
  }
  const GraceUiSpaceDesc too_new = describe(newer, GRACEUI_VIEW_GAME | GRACEUI_VIEW_BROWSER);
  const GraceUiStatus newer_refused = table->register_pages(demo.answer.consumer, &too_new);
  frames(game, 3);
  std::string said_newer;
  for (const GraceUiTestNotice& notice : grace.notices()) {
    if (notice.owner == 0 && std::string_view(notice.text).find("needs a newer GraceUI") != std::string_view::npos) {
      said_newer = notice.text;
    }
  }
  const std::string want_minors = "page data for protocol 1." + std::to_string(grace::protocol::kProtocolMinor + 1) +
                                  "; this GraceUI reads up to 1." + std::to_string(grace::protocol::kProtocolMinor);
  check(minor_at != std::string::npos && newer_refused == GRACEUI_REFUSED &&
            said_newer.find(want_minors) != std::string::npos,
        "spaces: page data for a newer GraceUI refused, in a notice (D264)", "register_pages %s; GraceUI's notice: %s",
        status_name(newer_refused), said_newer.empty() ? "NONE" : said_newer.c_str());
  const GraceUiSpaceDesc both = describe(space.pages, GRACEUI_VIEW_GAME | GRACEUI_VIEW_BROWSER);
  // Before register_pages, publish is not yet, whatever the frame, as graceui.h promises (D286).
  const std::string early_frame =
      R"({"v":1,"t":"state","space":"demo","topic":"lantern.status","rev":1,"body":{"sentence":"Too soon."}})";
  const GraceUiStatus early = table->publish(demo.answer.consumer, early_frame.data(), early_frame.size());
  const GraceUiStatus registered = table->register_pages(demo.answer.consumer, &both);
  const GraceUiStatus twice = table->register_pages(demo.answer.consumer, &both);
  const GraceUiStatus not_its_own = table->register_pages(other.answer.consumer, &both);
  const GraceUiSpaceDesc no_view = describe(space.pages, 0);
  const GraceUiStatus viewless = table->register_pages(other.answer.consumer, &no_view);
  GraceUiTestServer server = grace.server();
  for (int i = 0; i < 150 && server.running == 0; ++i) {
    frames(game, 1);
    Sleep(20);
    server = grace.server();
  }
  check(early == GRACEUI_NOT_YET && registered == GRACEUI_OK && twice == GRACEUI_DUPLICATE_ID &&
            not_its_own == GRACEUI_REFUSED && viewless == GRACEUI_REFUSED && server.running == 1 && server.spaces == 1 &&
            server.port == 8642,
        "spaces: register",
        "a publish before it %s; the demo space: %s, again %s; another mod's register of it %s, with no view %s; the "
        "server %s on port %u with %u space(s)",
        status_name(early), status_name(registered), status_name(twice), status_name(not_its_own),
        status_name(viewless), server.running != 0 ? "runs" : "DOES NOT RUN", server.port, server.spaces);
  if (server.running == 0) {
    grace.print_log();
    return;
  }

  // 2. The browser: the page's cookie, a ticket, and a WebSocket whose welcome names GraceUI's space and the demo's.
  io::start_client_network();
  const std::uint16_t port = static_cast<std::uint16_t>(server.port);
  const io::Reply page = io::request(port, io::page_load(port));
  const std::string cookie = io::cookie_from(page);
  const std::string ticket = cookie.empty() ? std::string() : io::fetch_ticket(port, cookie);
  io::WsClient view;
  Json welcome;
  const bool joined = !ticket.empty() && view.join(port, cookie, ticket, &welcome);
  std::string names;
  if (joined) {
    for (const Json& named : welcome["spaces"]) {
      names += (names.empty() ? "" : ", ") + named["id"].get<std::string>();
    }
  }
  check(page.status == 200 && !cookie.empty() && joined && names == "graceui, demo", "browser view: joins",
        "the page %d with %s; a ticket %s; the WebSocket %s, its welcome naming %s", page.status,
        cookie.empty() ? "NO COOKIE" : "the session's cookie", ticket.empty() ? "REFUSED" : "taken",
        joined ? "joined" : "REFUSED", names.c_str());
  if (!joined) {
    grace.print_log();
    return;
  }

  // 3. A view's sub reaches the mod as a sub frame; its state reaches the view.
  view.send_json({{"v", 1}, {"t", "sub"}, {"space", "demo"}, {"id", 1}, {"topic", "lantern.status"}});
  const SpaceEvent watched = wait_space(game, table, demo.answer.consumer);
  const std::string state_frame =
      R"({"v":1,"t":"state","space":"demo","topic":"lantern.status","rev":1,"body":{"sentence":"Burning steady."}})";
  const GraceUiStatus published = table->publish(demo.answer.consumer, state_frame.data(), state_frame.size());
  const std::string wrong_topic =
      R"({"v":1,"t":"state","space":"demo","topic":"lantern.smoke","rev":1,"body":{}})";
  const GraceUiStatus undeclared = table->publish(demo.answer.consumer, wrong_topic.data(), wrong_topic.size());
  const std::optional<Json> state = view.next_of("state", std::chrono::milliseconds(3000));
  check(watched.kind == GRACEUI_EVENT_WATCHED && watched.frame.find("\"lantern.status\"") != std::string::npos &&
            published == GRACEUI_OK && undeclared == GRACEUI_REFUSED && state &&
            (*state)["body"]["sentence"] == "Burning steady.",
        "spaces: sub and state", "the mod polled %s; its state %s and reached the view: %s; an undeclared topic's %s",
        watched.kind == GRACEUI_EVENT_WATCHED ? watched.frame.c_str() : "NO SUB", status_name(published),
        state ? "yes" : "NO", status_name(undeclared));

  // 4. A command: a buffer too tight keeps it; its answer reaches the view that asked, once.
  view.send_json({{"v", 1}, {"t", "cmd"}, {"space", "demo"}, {"id", 7}, {"name", "lantern.trim"},
                  {"args", Json::object()}});
  const SpaceEvent tight = wait_space(game, table, demo.answer.consumer, 8);
  const SpaceEvent command = poll_space(table, demo.answer.consumer);
  const std::string ok = R"({"v":1,"t":"result","space":"demo","id":0,"ok":true})";
  const GraceUiStatus answered = table->answer(demo.answer.consumer, command.reply, ok.data(), ok.size());
  const GraceUiStatus again = table->answer(demo.answer.consumer, command.reply, ok.data(), ok.size());
  const std::optional<Json> result = view.next_of("result", std::chrono::milliseconds(3000));
  check(tight.status == GRACEUI_FULL && tight.kind == GRACEUI_EVENT_COMMAND && tight.length == command.length &&
            command.kind == GRACEUI_EVENT_COMMAND && command.reply != 0 &&
            command.frame.find("\"lantern.trim\"") != std::string::npos && answered == GRACEUI_OK &&
            again == GRACEUI_REFUSED && result && (*result)["id"] == 7 && (*result)["ok"] == true,
        "spaces: a command and its answer",
        "8 bytes: %s (%llu needed); then %s with reply %llu; answered %s, again %s; the view's result %s",
        status_name(tight.status), static_cast<unsigned long long>(tight.length), command.frame.c_str(),
        static_cast<unsigned long long>(command.reply), status_name(answered), status_name(again),
        result ? result->dump().c_str() : "NONE");

  // 5. GraceUI's own space in the browser: a setting set there is the menu's too.
  view.send_json({{"v", 1}, {"t", "cmd"}, {"space", "graceui"}, {"id", 8}, {"name", "settings.set"},
                  {"args", {{"key", "ui.scale"}, {"value", 1.1}}}});
  std::optional<Json> set;
  for (int i = 0; i < 30 && !set; ++i) {
    frames(game, 1);
    set = view.next_of("result", std::chrono::milliseconds(100));
  }
  const std::string scale = grace.setting("ui.scale");
  check(set && (*set)["ok"] == true && scale == "1.1", "spaces: one store for both views",
        "settings.set ui.scale 1.1 from the browser: %s; the menu's store holds %s", set ? set->dump().c_str() : "NONE",
        scale.c_str());
  // 5a. Plain text turned on from the browser while the menu has never opened (D273): the test build's field follows
  // it at once, as the mods hear of it; then off again.
  const auto plain_from_browser = [&](int id, bool on) {
    view.send_json({{"v", 1}, {"t", "cmd"}, {"space", "graceui"}, {"id", id}, {"name", "settings.set"},
                    {"args", {{"key", "ui.menu.plain_text"}, {"value", on}}}});
    for (int i = 0; i < 30; ++i) {
      frames(game, 1);
      if (view.next_of("result", std::chrono::milliseconds(100))) {
        break;
      }
    }
    std::uint32_t seen = on ? 0u : 1u;
    for (int i = 0; i < 50 && seen != (on ? 1u : 0u); ++i) {
      frames(game, 1);
      Sleep(20);
      seen = grace.menu().plain_text;
    }
    return seen;
  };
  const std::uint32_t never_opened = grace.menu().open;
  const std::uint32_t plain_on = plain_from_browser(20, true);
  const std::uint32_t plain_off = plain_from_browser(21, false);
  check(never_opened == 0 && plain_on == 1 && plain_off == 0, "spaces: GraceUI's settings followed with the menu closed",
        "the menu %s; Plain text on from the browser: the test build's field %u; off again: %u",
        never_opened == 0 ? "closed" : "OPEN", plain_on, plain_off);

  // 5b. An upload (G28, D226): the view's ticket and POST; the mod's poll with no room for the file is full, naming its
  // size; with room, the frame and the file, once; its answer reaches the view.
  std::string roster;
  while (roster.size() < 100000) {
    roster += "[[keeper]]\nname = \"Invented keeper\"\npost = \"North wall\"\n";
  }
  grace::serve::Sha256 sha;
  sha.update(roster);
  std::string hash;
  for (const std::uint8_t b : sha.finish()) {
    constexpr std::string_view kHex = "0123456789abcdef";
    hash += kHex[b >> 4];
    hash += kHex[b & 0xF];
  }
  view.send_json({{"v", 1}, {"t", "upload"}, {"space", "demo"}, {"id", 9}, {"name", "keepers.import"},
                  {"args", Json::object()}, {"size", roster.size()}, {"sha256", hash}});
  const std::optional<Json> upload_ticket = view.next_of("upload_ticket", std::chrono::milliseconds(3000));
  const std::string upload_head =
      "POST /upload HTTP/1.1\r\nHost: " + io::host_of(port) + "\r\nOrigin: " + io::origin_of(port) +
      "\r\nSec-Fetch-Site: same-origin\r\nContent-Type: application/octet-stream\r\nCookie: en_session=" + cookie +
      "\r\nGrace-Upload-Ticket: " + (upload_ticket ? (*upload_ticket)["ticket"].get<std::string>() : std::string()) +
      "\r\nContent-Length: " + std::to_string(roster.size()) + "\r\n\r\n";
  const io::Reply uploaded = io::request(port, upload_head + roster, std::chrono::milliseconds(10000));
  GraceUiEvent no_room{};
  std::vector<char> frame_buffer(16384);
  GraceUiStatus first = GRACEUI_OK;
  for (int i = 0; i < 150; ++i) {
    no_room = GraceUiEvent{};
    no_room.size = sizeof no_room;
    no_room.frame = frame_buffer.data();
    no_room.frame_capacity = frame_buffer.size();
    first = table->poll(demo.answer.consumer, &no_room);
    if (first != GRACEUI_OK || (no_room.kind != GRACEUI_EVENT_NONE && no_room.kind != GRACEUI_EVENT_DISPLAY)) {
      break;
    }
    frames(game, 1);
    Sleep(20);
  }
  std::vector<std::uint8_t> file_buffer(GRACEUI_UPLOAD_MAX);
  GraceUiEvent with_room{};
  with_room.size = sizeof with_room;
  with_room.frame = frame_buffer.data();
  with_room.frame_capacity = frame_buffer.size();
  with_room.file = file_buffer.data();
  with_room.file_capacity = file_buffer.size();
  const GraceUiStatus second = table->poll(demo.answer.consumer, &with_room);
  const std::string upload_frame(frame_buffer.data(), static_cast<std::size_t>(with_room.frame_length));
  const bool same = with_room.file_length == roster.size() &&
                    std::equal(roster.begin(), roster.end(), file_buffer.begin(),
                               [](char a, std::uint8_t b) { return static_cast<std::uint8_t>(a) == b; });
  const std::string done_frame = R"({"v":1,"t":"result","space":"demo","id":0,"ok":true})";
  const GraceUiStatus done = table->answer(demo.answer.consumer, with_room.reply, done_frame.data(), done_frame.size());
  std::optional<Json> upload_result;
  for (int i = 0; i < 30 && !upload_result; ++i) {
    frames(game, 1);
    upload_result = view.next_of("result", std::chrono::milliseconds(100));
  }
  check(upload_ticket.has_value() && uploaded.status == 202 && first == GRACEUI_FULL &&
            no_room.kind == GRACEUI_EVENT_COMMAND && no_room.file_length == roster.size() && second == GRACEUI_OK &&
            with_room.kind == GRACEUI_EVENT_COMMAND && upload_frame.find("\"keepers.import\"") != std::string::npos &&
            same && done == GRACEUI_OK && upload_result && (*upload_result)["id"] == 9 && (*upload_result)["ok"] == true,
        "spaces: an upload to the mod (D226)",
        "a ticket %s; the POST %d; no room: %s, %llu bytes named; with room: %s, the file %s; answered %s; the view's "
        "result %s",
        upload_ticket ? "given" : "NOT GIVEN", uploaded.status, status_name(first),
        static_cast<unsigned long long>(no_room.file_length), status_name(second), same ? "whole" : "NOT WHOLE",
        status_name(done), upload_result ? upload_result->dump().c_str() : "NONE");

  // 5b'. A file from the mod (ABI 1.24, D464): the view's download command, refused a file under a bad name and still
  // waiting, then answered with one; the view fetches it once with the ticket its result names; the menu's, never.
  view.send_json({{"v", 1}, {"t", "cmd"}, {"space", "demo"}, {"id", 10}, {"name", "keepers.roster"}, {"args", Json::object()}});
  GraceUiEvent asked{};
  for (int i = 0; i < 150; ++i) {
    asked = GraceUiEvent{};
    asked.size = sizeof asked;
    asked.frame = frame_buffer.data();
    asked.frame_capacity = frame_buffer.size();
    if (table->poll(demo.answer.consumer, &asked) != GRACEUI_OK || asked.kind == GRACEUI_EVENT_COMMAND) {
      break;
    }
    frames(game, 1);
    Sleep(20);
  }
  const std::string given_name = "harbour logs 2026-12-25.7z";
  GraceUiFile given{};
  given.size = sizeof given;
  given.name = "harbour.exe";
  given.name_length = 11;
  given.bytes = reinterpret_cast<const std::uint8_t*>(roster.data());
  given.length = roster.size();
  const GraceUiStatus bad_name =
      table->answer_file(demo.answer.consumer, asked.reply, done_frame.data(), done_frame.size(), &given);
  given.name = given_name.data();
  given.name_length = given_name.size();
  const GraceUiStatus gave = table->answer_file(demo.answer.consumer, asked.reply, done_frame.data(), done_frame.size(), &given);
  const GraceUiStatus gave_again =
      table->answer_file(demo.answer.consumer, asked.reply, done_frame.data(), done_frame.size(), &given);
  std::optional<Json> given_result;
  for (int i = 0; i < 30 && !given_result; ++i) {
    frames(game, 1);
    given_result = view.next_of("result", std::chrono::milliseconds(100));
  }
  const bool named = given_result && given_result->contains("file") && (*given_result)["file"]["name"] == given_name;
  const std::string file_get = "GET /file HTTP/1.1\r\nHost: " + io::host_of(port) +
                               "\r\nSec-Fetch-Site: same-origin\r\nSec-Fetch-Mode: cors\r\nSec-Fetch-Dest: empty"
                               "\r\nCookie: en_session=" + cookie + "\r\nGrace-File-Ticket: " +
                               (named ? (*given_result)["file"]["ticket"].get<std::string>() : std::string()) + "\r\n\r\n";
  const io::Reply fetched = io::request(port, file_get, std::chrono::milliseconds(10000));
  const io::Reply fetched_again = io::request(port, file_get, std::chrono::milliseconds(10000));
  check(GRACEUI_API1_COVERS(table, answer_file) && table->has_cap(GRACEUI_CAP_FILES, std::strlen(GRACEUI_CAP_FILES)) == 1 &&
            asked.kind == GRACEUI_EVENT_COMMAND && bad_name == GRACEUI_REFUSED && gave == GRACEUI_OK &&
            gave_again == GRACEUI_REFUSED && named && fetched.status == 200 && fetched.body == roster &&
            fetched_again.status == 403,
        "spaces: a file from the mod (D464)",
        "a program refused: %s; the file: %s, again: %s; the view's result %s it; fetched %d, %zu of %zu bytes; again %d",
        status_name(bad_name), status_name(gave), status_name(gave_again), named ? "names" : "DOES NOT NAME", fetched.status,
        fetched.body.size(), roster.size(), fetched_again.status);

  // 5c. A map's tile (ABI 1.12, D298, D299): a view's GET asks the mod, which polls GRACEUI_EVENT_TILE with its frame
  // and answers once, held to its kind's length; the bytes reach the view, and the same tile again comes from GraceUI's
  // cache without asking the mod.
  const std::string tile_path = "/tiles/demo/isle/height/1/1/3/2";
  const std::string tile_get = "GET " + tile_path + " HTTP/1.1\r\nHost: " + io::host_of(port) +
                               "\r\nSec-Fetch-Site: same-origin\r\nSec-Fetch-Mode: cors\r\nSec-Fetch-Dest: empty"
                               "\r\nCookie: en_session=" + cookie + "\r\n\r\n";
  io::Reply tile_served;
  std::thread tile_view([&] { tile_served = io::request(port, tile_get, std::chrono::milliseconds(10000)); });
  GraceUiEvent tile_event{};
  for (int i = 0; i < 150; ++i) {
    tile_event = GraceUiEvent{};
    tile_event.size = sizeof tile_event;
    tile_event.frame = frame_buffer.data();
    tile_event.frame_capacity = frame_buffer.size();
    if (table->poll(demo.answer.consumer, &tile_event) != GRACEUI_OK || tile_event.kind == GRACEUI_EVENT_TILE) {
      break;
    }
    frames(game, 1);
    Sleep(20);
  }
  const std::string tile_frame(frame_buffer.data(), static_cast<std::size_t>(tile_event.frame_length));
  std::vector<std::uint8_t> heights(GRACEUI_TILE_HEIGHT_LENGTH);
  for (std::size_t i = 0; i < heights.size(); ++i) {
    heights[i] = static_cast<std::uint8_t>(i * 7);
  }
  const std::vector<std::uint8_t> image_bytes(GRACEUI_TILE_IMAGE_LENGTH, 1);
  const graceui::Api tile_api(table);
  const GraceUiStatus wrong_kind = tile_api.answer_tile(demo.answer.consumer, tile_event.reply, GRACEUI_TILE_BYTES,
                                                        image_bytes.data(), image_bytes.size());
  const GraceUiStatus tile_answered = tile_api.answer_tile(demo.answer.consumer, tile_event.reply, GRACEUI_TILE_BYTES,
                                                           heights.data(), heights.size());
  const GraceUiStatus tile_again = tile_api.answer_tile(demo.answer.consumer, tile_event.reply, GRACEUI_TILE_NONE);
  tile_view.join();
  const bool tile_whole = tile_served.body.size() == heights.size() &&
                          std::equal(heights.begin(), heights.end(), tile_served.body.begin(),
                                     [](std::uint8_t a, char b) { return a == static_cast<std::uint8_t>(b); });
  const io::Reply tile_cached = io::request(port, tile_get, std::chrono::milliseconds(3000));
  bool asked_again = false;
  for (int i = 0; i < 10; ++i) {
    GraceUiEvent later{};
    later.size = sizeof later;
    later.frame = frame_buffer.data();
    later.frame_capacity = frame_buffer.size();
    if (table->poll(demo.answer.consumer, &later) == GRACEUI_OK && later.kind == GRACEUI_EVENT_TILE) {
      asked_again = true;
    }
    frames(game, 1);
  }
  check(table->has_cap(GRACEUI_CAP_TILES, std::strlen(GRACEUI_CAP_TILES)) == 1 &&
            tile_event.kind == GRACEUI_EVENT_TILE &&
            tile_frame == R"({"v":1,"t":"tile","space":"demo","map":"isle","kind":"height","rev":1,"level":1,"x":3,)"
                          R"("y":2})" &&
            wrong_kind == GRACEUI_REFUSED && tile_answered == GRACEUI_OK && tile_again == GRACEUI_REFUSED &&
            tile_served.status == 200 && tile_whole && tile_cached.status == 200 && tile_cached.body == tile_served.body &&
            !asked_again,
        "spaces: a map's tile asked of the mod and served (D298, D299)",
        "polled %s: %s; an image's length %s, the right one %s, again %s; the view's GET %d, %zu bytes %s; again %d "
        "from the cache, the mod %s",
        tile_event.kind == GRACEUI_EVENT_TILE ? "a tile" : "NO TILE", tile_frame.c_str(), status_name(wrong_kind),
        status_name(tile_answered), status_name(tile_again), tile_served.status, tile_served.body.size(),
        tile_whole ? "whole" : "NOT WHOLE", tile_cached.status, asked_again ? "ASKED AGAIN" : "not asked");

  // With GRACE_HOLD_S set, the mod stays for that many seconds and answers as the demo space would, so that a real
  // browser can be pointed at the server meanwhile (BUILD.md): fixture states on watched, ok to every command.
  char hold_text[16] = {};
  const DWORD hold_length = GetEnvironmentVariableA("GRACE_HOLD_S", hold_text, sizeof hold_text);
  const int hold_s = hold_length > 0 && hold_length < sizeof hold_text ? std::atoi(hold_text) : 0;
  if (hold_s > 0) {
    std::printf("   (holding %d s: the browser view is at http://127.0.0.1:%u/)\n", hold_s, server.port);
    std::fflush(stdout);
    const Json fixtures = Json::parse(R"({"lantern.status":{"tiles":[{"label":"Flame","value":"Steady"},)"
                                      R"({"label":"Oil","value":"62%"}],"sentence":"The lantern burns steady amber."},)"
                                      R"("settings":null})");
    std::uint64_t rev = 10;
    const DWORD until = GetTickCount() + static_cast<DWORD>(hold_s) * 1000u;
    while (GetTickCount() < until) {
      const SpaceEvent event = poll_space(table, demo.answer.consumer);
      if (event.kind == GRACEUI_EVENT_WATCHED) {
        const Json sub = Json::parse(event.frame);
        const std::string topic = sub["topic"].get<std::string>();
        Json body;
        if (topic == "settings") {
          body = {{"schema", Json::parse(space.settings)["schema"]}, {"description", Json::parse(space.settings)["settings"]},
                  {"values", Json::object()}, {"changed", Json::array()}};
        } else if (fixtures.contains(topic)) {
          body = fixtures[topic];
        }
        if (!body.is_null()) {
          const std::string frame_text =
              Json{{"v", 1}, {"t", "state"}, {"space", "demo"}, {"topic", topic}, {"rev", ++rev}, {"body", body}}.dump();
          table->publish(demo.answer.consumer, frame_text.data(), frame_text.size());
        }
      } else if (event.kind == GRACEUI_EVENT_COMMAND) {
        const std::string done = R"({"v":1,"t":"result","space":"demo","id":0,"ok":true})";
        table->answer(demo.answer.consumer, event.reply, done.data(), done.size());
      }
      game.frame(kInputColour, PresentWith::present);
      Sleep(15);
    }
  }

  // 6. The mod disconnects: its space goes, the server stops, the view is told and closed.
  table->disconnect(demo.answer.consumer);
  table->disconnect(other.answer.consumer);
  for (int i = 0; i < 150 && grace.server().running != 0; ++i) {
    frames(game, 1);
    Sleep(20);
  }
  server = grace.server();
  const bool closed = view.closed(std::chrono::milliseconds(3000));
  check(server.running == 0 && server.spaces == 0 && closed && grace.state().render_off == 0, "spaces: disconnect",
        "the server %s with %u space(s) left; the view %s", server.running == 0 ? "stopped" : "STILL RUNS",
        server.spaces, closed ? "closed" : "STILL OPEN");
  grace.print_log();
}

// ---- The menu on mods' spaces (D171), end to end in graceui.dll under Wine: a mod registers the demo space for the
// game's view only, and F5 opens the menu on it; the menu watches its settings as a view does, its commands reach the
// mod with a reply handle, a refusal's words show under the row; a second mod's space puts a switcher on the rail; a
// link at the rail's foot opens GraceUI's own, whose head links back.

GraceUiSpaceDesc game_space(std::string_view pages, std::string_view settings) {
  GraceUiSpaceDesc desc{};
  desc.size = sizeof desc;
  desc.views = GRACEUI_VIEW_GAME;
  desc.version = GRACEUI_VERSION_PACK(1, 0, 0);
  desc.pages = pages.data();
  desc.pages_length = pages.size();
  desc.settings = settings.data();
  desc.settings_length = settings.size();
  desc.increment = "0.2";
  desc.increment_length = 3;
  return desc;
}

// The mod's next event of `kind`, the others it polls on the way dropped, at most 3 s.
SpaceEvent wait_kind(Game& game, const GraceUiApi1* table, GraceUiConsumer mod, std::uint32_t kind) {
  SpaceEvent event;
  for (int i = 0; i < 150; ++i) {
    event = poll_space(table, mod);
    if (event.status != GRACEUI_OK || event.kind == kind) {
      return event;
    }
    if (event.kind == GRACEUI_EVENT_NONE) {
      game.frame(kInputColour, PresentWith::present);
      Sleep(20);
    }
  }
  return event;
}

// A menu element's bounds, by its name as the view names it, in the back buffer's pixels (§5.5).
struct MenuBounds {
  bool found = false;
  float row[4] = {};
  float control[4] = {};
};

MenuBounds menu_bounds(const GraceUi& grace, const char* name) {
  MenuBounds out;
  float values[8] = {};
  out.found = grace.get_menu_bounds(name, values) != 0;
  std::copy(values, values + 4, out.row);
  std::copy(values + 4, values + 8, out.control);
  return out;
}

void post_mouse(HWND window, UINT message, float x, float y, WPARAM wparam = 0) {
  PostMessageW(window, message, wparam, MAKELPARAM(static_cast<int>(x), static_cast<int>(y)));
}

// ---- The top bar's Open in browser (D492): Windows is given the browser view's own address and no other, at a press;
// the address beside the button is blurred, shown at a press and blurred again at the next, or as the menu closes.
// Under Wine alone the player's browser is this program for the scenario's length: it writes down what it was asked to
// open.
int opened_as_browser(const wchar_t* file, const wchar_t* address) {
  const HANDLE out = CreateFileW(file, GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL,
                                 nullptr);
  if (out == INVALID_HANDLE_VALUE) {
    return 1;
  }
  char text[256] = {};
  const int length = WideCharToMultiByte(CP_UTF8, 0, address, -1, text, sizeof text, nullptr, nullptr);
  DWORD wrote = 0;
  WriteFile(out, text, length > 0 ? static_cast<DWORD>(length - 1) : 0, &wrote, nullptr);
  CloseHandle(out);
  return 0;
}

bool under_wine() {
  const HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
  return ntdll != nullptr && GetProcAddress(ntdll, "wine_get_version") != nullptr;
}

constexpr wchar_t kHttpCommand[] = L"Software\\Classes\\http\\shell\\open\\command";

void run_open_browser(const std::wstring& dll) {
  namespace io = grace::serve::iotest;
  if (!under_wine()) {
    std::printf("-- not under Wine: the player's own browser is not opened by a test\n");
    return;
  }
  const std::wstring asked = folder_of_this_program() + L"opened-address.txt";
  DeleteFileW(asked.c_str());
  const std::wstring command = L"\"" + this_program() + L"\" --opened-as-browser \"" + asked + L"\" \"%1\"";
  // Wine reads the machine's own entry, not a user's over it: this one is the test prefix's, and is put back at the
  // end.
  wchar_t before[1024] = {};
  DWORD before_size = sizeof before - sizeof(wchar_t);
  constexpr DWORD kText = RRF_RT_REG_SZ | RRF_RT_REG_EXPAND_SZ | RRF_NOEXPAND;
  const bool had = RegGetValueW(HKEY_LOCAL_MACHINE, kHttpCommand, nullptr, kText, nullptr, before, &before_size) ==
                   ERROR_SUCCESS;
  const auto browser_is = [](const std::wstring& with, DWORD type) {
    HKEY key = nullptr;
    const bool set =
        RegCreateKeyExW(HKEY_LOCAL_MACHINE, kHttpCommand, 0, nullptr, 0, KEY_SET_VALUE, nullptr, &key, nullptr) ==
            ERROR_SUCCESS &&
        RegSetValueExW(key, nullptr, 0, type, reinterpret_cast<const BYTE*>(with.c_str()),
                       static_cast<DWORD>((with.size() + 1) * sizeof(wchar_t))) == ERROR_SUCCESS;
    if (key != nullptr) {
      RegCloseKey(key);
    }
    return set;
  };
  const bool stands_in = browser_is(command, REG_SZ);
  SetEnvironmentVariableW(L"GRACEUI_TEST_PORT", L"free");
  Game game(false, 1920, 1080);
  const HWND window = game.window();
  cursor_into(window);
  GraceUi grace;
  if (!grace.load(dll)) {
    fatal("graceui.dll did not load, or lacks the test exports");
  }
  const GraceUiApi1* table = start_host(game, grace);
  until_atlas(game, grace);
  // Not served yet, with no mod's space that asks for a browser: neither the button nor the address.
  press(window, VK_F5, kScanF5);
  menu_after(game, grace, 0);
  const bool early = menu_bounds(grace, "top:browser").found || menu_bounds(grace, "top:address").found;
  press(window, VK_F5, kScanF5);
  frames(game, 5);
  const Connected demo =
      connect(table, request_for("demo", GRACEUI_VERSION_PACK(0, 1, 0), "The demo space", "notices"));
  const grace::pages::BuiltinSpace& space = grace::pages::builtin_spaces()[1];
  GraceUiSpaceDesc desc{};
  desc.size = sizeof desc;
  desc.views = GRACEUI_VIEW_GAME | GRACEUI_VIEW_BROWSER;
  desc.version = GRACEUI_VERSION_PACK(1, 0, 0);
  desc.pages = space.pages.data();
  desc.pages_length = space.pages.size();
  desc.settings = space.settings.data();
  desc.settings_length = space.settings.size();
  desc.increment = "0.2";
  desc.increment_length = 3;
  const GraceUiStatus registered = table->register_pages(demo.answer.consumer, &desc);
  GraceUiTestServer server = grace.server();
  for (int i = 0; i < 150 && server.running == 0; ++i) {
    frames(game, 1);
    Sleep(20);
    server = grace.server();
  }
  const std::string shown = "127.0.0.1:" + std::to_string(server.port);
  const auto until = [&](const auto& done) {
    for (int i = 0; i < 200 && !done(); ++i) {
      frames(game, 1);
      Sleep(10);
    }
    return done();
  };
  const auto click = [&](const char* name) {
    const MenuBounds at = menu_bounds(grace, name);
    if (!at.found) {
      return false;
    }
    const float x = at.row[0] + at.row[2] / 2;
    const float y = at.row[1] + at.row[3] / 2;
    post_mouse(window, WM_MOUSEMOVE, x, y);
    post_mouse(window, WM_LBUTTONDOWN, x, y, MK_LBUTTON);
    post_mouse(window, WM_LBUTTONUP, x, y);
    return true;
  };
  press(window, VK_F5, kScanF5);
  const bool there =
      until([&] { return menu_bounds(grace, "top:browser").found && menu_bounds(grace, "top:address").found; });
  const bool words = grace.menu_shows("Open in browser") != 0;
  const bool hidden = grace.menu_shows(shown.c_str()) == 0;
  frames(game, 30);
  const Frame blurred = game.frame_and_read(kInputColour, PresentWith::present);
  save_shot(blurred, "menu-browser-blurred-1920x1080.bmp");
  check(!early && registered == GRACEUI_OK && server.running == 1 && there && words && hidden,
        "open browser: the button",
        "before the browser view is served %s; served on port %u, the top bar %s Open in browser and the address, which "
        "is %s",
        early ? "IT IS THERE" : "neither is there", server.port, there && words ? "has" : "LACKS",
        hidden ? "blurred" : "SHOWN");

  // The address: shown at a press, blurred at the next, shown again, and blurred as the menu closes.
  click("top:address");
  const bool shows = until([&] { return grace.menu_shows(shown.c_str()) != 0; });
  frames(game, 5);
  save_shot(game.frame_and_read(kInputColour, PresentWith::present), "menu-browser-shown-1920x1080.bmp");
  click("top:address");
  const bool blurs = until([&] { return grace.menu_shows(shown.c_str()) == 0; });
  click("top:address");
  const bool again = until([&] { return grace.menu_shows(shown.c_str()) != 0; });
  press(window, VK_F5, kScanF5);
  until([&] { return grace.menu().open == 0; });
  press(window, VK_F5, kScanF5);
  until([&] { return grace.menu().open == 1 && menu_bounds(grace, "top:address").found; });
  frames(game, 5);
  const bool closed_hides = grace.menu_shows(shown.c_str()) == 0;
  check(shows && blurs && again && closed_hides, "open browser: the address",
        "%s at a press, %s at the next, %s at a third, and after the menu closed and opened %s",
        shows ? "shown" : "NOT SHOWN", blurs ? "blurred" : "STILL SHOWN", again ? "shown" : "NOT SHOWN",
        closed_hides ? "blurred" : "STILL SHOWN");

  // The button: Windows is asked to open the view's own address, whole and alone, and the log says so without it.
  const bool pressed = click("top:browser");
  std::string opened;
  until([&] {
    const std::vector<unsigned char> bytes = read_file(asked);
    opened.assign(bytes.begin(), bytes.end());
    return !opened.empty();
  });
  const std::string wanted = "http://" + shown + "/";
  const bool logged = grace.logged("the browser view was opened in the player's browser");
  const bool private_log = !grace.logged(shown.c_str());
  check(stands_in && pressed && opened == wanted && logged && private_log, "open browser: opened",
        "the button %s, and Windows was asked for %s (%s); the log %s, %s", pressed ? "pressed" : "NOT FOUND",
        opened == wanted ? "the view's own address" : "ANOTHER", opened.empty() ? "nothing" : "with its port",
        logged ? "says so" : "DOES NOT SAY SO", private_log ? "without the address" : "WITH THE ADDRESS");
  browser_is(had ? std::wstring(before) : std::wstring(), REG_EXPAND_SZ);
  DeleteFileW(asked.c_str());
  SetEnvironmentVariableW(L"GRACEUI_TEST_PORT", nullptr);
  grace.print_log();
}

// ---- The in-game map (D301 to D304, G26): the demo space's isle, its revision published once the menu watches it,
// composed from the mod's tiles into one texture of GraceUI's own, uploaded once a revision and drawn on its relief
// (D305); reopened with no upload; moved, zoomed and turned with keys, tilted with the right button; a new revision
// composed and uploaded once more; and a page key that opens it, then lets its second press through (D306).
void run_menu_map(const std::wstring& dll) {
  using grace::protocol::Json;
  namespace island = grace::dev::island;
  Game game(false, 1920, 1080);
  const HWND window = game.window();
  cursor_into(window);
  GraceUi grace;
  if (!grace.load(dll)) {
    fatal("graceui.dll did not load, or lacks the test exports");
  }
  const GraceUiApi1* table = start_host(game, grace);
  until_atlas(game, grace);
  const Connected demo = connect(table, request_for("demo", GRACEUI_VERSION_PACK(0, 1, 0), "The demo space", "notices"));
  const grace::pages::BuiltinSpace& space = grace::pages::builtin_spaces()[1];
  const GraceUiSpaceDesc desc = game_space(space.pages, space.settings);
  const GraceUiStatus registered = table->register_pages(demo.answer.consumer, &desc);
  const graceui::Api api(table);

  // The mod's side, at every frame: the isle's revision published once the menu watches it, and each tile answered
  // from the island at the revision asked, stale for any other.
  std::uint32_t isle_rev = 1;
  std::uint64_t state_rev = 0;
  bool watched = false;
  int tiles = 0;
  int tiles_refused = 0;
  int tiles_stale = 0;  // asked at a revision the mod is no longer at
  const auto publish_revision = [&] {
    const std::string frame = R"({"v":1,"t":"state","space":"demo","topic":"isle.revision","rev":)" +
                              std::to_string(++state_rev) + R"(,"body":{"rev":)" + std::to_string(isle_rev) +
                              R"(,"name":"The isle"}})";
    table->publish(demo.answer.consumer, frame.data(), frame.size());
  };
  // Its layers (D307 to D312), from step 7: the demo's isle as its fixtures have it, each published once the menu
  // watches it; before then a watched one waits, unpublished.
  const Json layer_bodies = Json::parse(R"({
    "isle.lanterns": {"items": [
      {"id": "harbour-mouth", "at": [2160, 3140], "tip": "The harbour-mouth lamp, behind its green glass",
       "detail": "harbour-mouth", "t": 600, "size": "large"},
      {"id": "fish-steps", "at": [1720, 3010], "tip": "The fish-steps lamp, by the landing", "detail": "fish-steps",
       "t": 1500},
      {"id": "old-crane", "at": [2560, 3040], "tip": "The old-crane lamp, on the east quay", "detail": "old-crane",
       "t": 2400, "new": true},
      {"id": "north-light", "at": [1620, 1210], "label": "North light", "tip": "The north light, high on the cliff",
       "t": 4200, "size": "large"}]},
    "isle.walk": {"parts": ["first-evening"], "items": [
      {"id": "to-the-north", "points": [[1720, 3010, 1500], [1500, 2600, 2000], [1450, 1900, 2900],
       [1620, 1210, 4200]], "fade": true, "tip": "Up the west shore to the north light"}]},
    "isle.walk_part/first-evening": {"items": [
      {"id": "round-the-harbour", "points": [[2560, 3040, 300], [2160, 3140, 600], [1950, 3050, 900],
       [1720, 3010, 1500]], "fade": true, "tip": "Round the harbour on the first evening"}]},
    "isle.harbour": {"items": [{"id": "harbour", "points": [[1980, 3080], [2340, 3080], [2380, 3200], [1940, 3200]],
                                "tip": "The harbour, inside its wall"}]},
    "isle.names": {"items": [{"id": "high-moor", "at": [2000, 2000], "text": "The high moor", "size": "large"},
                             {"id": "harbour", "at": [2160, 3230], "text": "Harbour", "size": "small"},
                             {"id": "west-shore", "at": [1150, 2200], "text": "West shore"}]},
    "isle.now": {"now": 4500},
    "lantern.lamp/harbour-mouth": {"facts": {"items": [{"label": "Glass", "value": "Green, for the harbour mouth"},
                                                        {"label": "Lit", "value": "At dusk"}]}}
  })");
  bool layers_on = false;
  std::set<std::string> layers_waiting;
  std::vector<Json> seen_commands;
  const auto publish_body = [&](const std::string& topic) {
    const std::string frame = R"({"v":1,"t":"state","space":"demo","topic":")" + topic + R"(","rev":)" +
                              std::to_string(++state_rev) + R"(,"body":)" + layer_bodies[topic].dump() + "}";
    table->publish(demo.answer.consumer, frame.data(), frame.size());
  };
  const auto serve_mod = [&] {
    for (int i = 0; i < 64; ++i) {
      const SpaceEvent e = poll_space(table, demo.answer.consumer);
      if (e.status != GRACEUI_OK || e.kind == GRACEUI_EVENT_NONE) {
        return;
      }
      if (e.kind == GRACEUI_EVENT_WATCHED && e.frame.find("\"isle.revision\"") != std::string::npos) {
        watched = true;
        publish_revision();
      }
      if (e.kind == GRACEUI_EVENT_WATCHED) {
        const Json f = Json::parse(e.frame, nullptr, false);
        const std::string topic = f.is_object() && f.contains("topic") && f["topic"].is_string()
                                      ? f["topic"].get<std::string>() : std::string();
        if (layer_bodies.contains(topic)) {
          if (layers_on) {
            publish_body(topic);
          } else {
            layers_waiting.insert(topic);
          }
        }
      }
      if (e.kind == GRACEUI_EVENT_COMMAND) {
        // The seen command (D310), and any other: answered ok.
        const Json f = Json::parse(e.frame, nullptr, false);
        if (f.is_object() && f.contains("name") && f["name"] == "isle.seen") {
          seen_commands.push_back(f.contains("args") ? f["args"] : Json::object());
        }
        const std::string ok = R"({"v":1,"t":"result","space":"demo","id":0,"ok":true})";
        table->answer(demo.answer.consumer, e.reply, ok.data(), ok.size());
        continue;
      }
      if (e.kind != GRACEUI_EVENT_TILE) {
        continue;
      }
      ++tiles;
      const Json f = Json::parse(e.frame);
      const int level = f["level"].get<int>();
      const int x = f["x"].get<int>();
      const int y = f["y"].get<int>();
      const std::uint32_t rev = f["rev"].get<std::uint32_t>();
      GraceUiStatus answered = GRACEUI_OK;
      if (rev != isle_rev) {
        ++tiles_stale;
        answered = api.answer_tile(demo.answer.consumer, e.reply, GRACEUI_TILE_STALE);
      } else if (f["kind"] == "height") {
        const auto samples = island::height_tile(level, x, y, rev);
        std::vector<std::uint8_t> bytes;
        for (const std::int16_t v : samples ? *samples : std::vector<std::int16_t>{}) {
          const auto u = static_cast<std::uint16_t>(v);
          bytes.push_back(static_cast<std::uint8_t>(u & 0xFF));
          bytes.push_back(static_cast<std::uint8_t>(u >> 8));
        }
        answered = samples ? api.answer_tile(demo.answer.consumer, e.reply, GRACEUI_TILE_BYTES, bytes.data(), bytes.size())
                           : api.answer_tile(demo.answer.consumer, e.reply, GRACEUI_TILE_NONE);
      } else {
        const auto pixels = island::image_tile(level, x, y, rev);
        answered = pixels ? api.answer_tile(demo.answer.consumer, e.reply, GRACEUI_TILE_BYTES, pixels->data(),
                                            pixels->size())
                          : api.answer_tile(demo.answer.consumer, e.reply, GRACEUI_TILE_NONE);
      }
      tiles_refused += answered == GRACEUI_OK ? 0 : 1;
    }
  };
  const auto step = [&](int n) {
    for (int i = 0; i < n; ++i) {
      serve_mod();
      game.frame(kInputColour, PresentWith::present);
      Sleep(20);
    }
  };
  const auto logged = [&](std::string_view words) {
    char line[200];
    for (std::uint32_t i = 0; grace.log_line(i, line, sizeof line) > 0; ++i) {
      if (std::string_view(line).find(words) != std::string_view::npos) {
        return true;
      }
    }
    return false;
  };

  // 1. F5 opens the menu on the demo space; the rail is walked to Records' last page, The isle.
  press(window, VK_F5, kScanF5);
  GraceUiTestMenu menu = menu_after(game, grace, 0);
  press(window, VK_ESCAPE, kScanEscape);  // to the rail
  menu = menu_after(game, grace, menu.lists);
  for (int i = 0; i < 40 && std::string_view(menu.focused) != "rail:demo.map"; ++i) {
    if (std::string_view(menu.focused) == "rail:records") {
      press(window, VK_RETURN, 0x1C);  // Records opens, on its first page
      menu = menu_after(game, grace, menu.lists);
      if (std::string_view(menu.focused).rfind("rail:", 0) != 0) {
        press(window, VK_ESCAPE, kScanEscape);  // back to the rail, if Enter took focus into the page
        menu = menu_after(game, grace, menu.lists);
      }
      continue;
    }
    press(window, VK_DOWN, 0x50);
    menu = menu_after(game, grace, menu.lists);
    serve_mod();
  }
  press(window, VK_RETURN, 0x1C);
  menu = menu_after(game, grace, menu.lists);
  check(registered == GRACEUI_OK && std::string_view(menu.page) == "demo.map", "map: the page in game",
        "the demo space for the game's view: %s; the rail walked to page %s, focus %s", status_name(registered),
        menu.page, menu.focused);

  // 2. Watched, published, asked, composed and drawn: one upload (G26).
  GraceUiTestState st = grace.state();
  for (int i = 0; i < 600 && !(st.maps_drawn == 1 && grace.menu_shows("The whole map.") != 0); ++i) {
    step(1);
    st = grace.state();
  }
  const int tiles_first = tiles;
  check(watched && tiles_first == 128 && tiles_refused == 0 && st.map_uploads == 1 && st.maps_drawn == 1 &&
            grace.menu_shows("The whole map.") != 0 && grace.menu_shows("Drawing the map.") == 0 &&
            logged("the map isle composed at 2048x2048 for revision 1"),
        "map: composed from the mod's tiles, uploaded once, drawn (D301, D302)",
        "the revision watched %s; %d tiles asked (128 wanted), %d answers refused; %u upload(s), %u drawn; \"The whole "
        "map.\" %s; the log says so %s",
        watched ? "yes" : "NO", tiles_first, tiles_refused, st.map_uploads, st.maps_drawn,
        grace.menu_shows("The whole map.") != 0 ? "shown" : "NOT SHOWN",
        logged("the map isle composed") ? "yes" : "NO");
  save_shot(game.frame_and_read(kInputColour, PresentWith::present), "menu-map-1920x1080.bmp");

  // 3. Closed and opened again at the same revision: drawn at once, nothing asked, nothing uploaded.
  press(window, VK_F5, kScanF5);
  faded_out(game, grace);
  press(window, VK_F5, kScanF5);
  menu = menu_after(game, grace, 0);
  step(30);
  st = grace.state();
  check(std::string_view(menu.page) == "demo.map" && tiles == tiles_first && st.map_uploads == 1 &&
            grace.menu_shows("The whole map.") != 0,
        "map: reopened at the same revision, no upload (G26)", "page %s; %d more tiles asked; %u upload(s)",
        menu.page, tiles - tiles_first, st.map_uploads);

  // 4. Enter begins moving it; Page Down zooms a step; R shows it whole. Each waits for its words, at most 3 s: the list
  // after a press may be one an earlier event made.
  const auto shows_soon = [&](const char* words) {
    for (int i = 0; i < 150 && grace.menu_shows(words) == 0; ++i) {
      frames(game, 1);
      Sleep(20);
    }
    return grace.menu_shows(words) != 0;
  };
  // Focus is on the map already: it landed there by itself as the map came (D381), with no key pressed for it.
  menu = grace.menu();
  for (int i = 0; i < 150 && std::string_view(menu.focused) != "map:isle"; ++i) {
    frames(game, 1);
    Sleep(20);
    menu = grace.menu();
  }
  const std::string on_map = menu.focused;
  press(window, VK_RETURN, 0x1C);
  menu = menu_after(game, grace, menu.lists);
  press(window, VK_NEXT, 0x51);
  menu = menu_after(game, grace, menu.lists);
  const bool zoomed = shows_soon("Zoomed in 1.3 times.");
  const std::string zoom_hints = menu.footer;
  press(window, VK_NEXT, 0x51);
  press(window, VK_RIGHT, 0x4D);
  press(window, VK_DOWN, 0x50);
  menu = menu_after(game, grace, menu.lists);
  save_shot(game.frame_and_read(kInputColour, PresentWith::present), "menu-map-zoomed-1920x1080.bmp");
  press(window, 'R', 0x13);
  menu = menu_after(game, grace, menu.lists);
  const bool whole = shows_soon("Facing north, from straight above. The whole map.");
  check(on_map == "map:isle" && zoomed && zoom_hints.find("Whole map") != std::string::npos &&
            zoom_hints.find("Turn") != std::string::npos && zoom_hints.find("Tilt") != std::string::npos && whole,
        "map: moved and zoomed with keys (D303, D305)",
        "focus %s; Page Down: zoomed %s, the hints \"%s\"; R: the whole map from straight above %s", on_map.c_str(),
        zoomed ? "yes" : "NO", zoom_hints.c_str(), whole ? "yes" : "NO");

  // 4b. In 3D (D305): E turns it a step at a time, to face east; the right button's drag down tilts it; R brings it
  // home; Esc ends moving, the page and focus kept.
  for (int i = 0; i < 6; ++i) {
    press(window, 'E', 0x12);
  }
  menu = menu_after(game, grace, menu.lists);
  const bool east = shows_soon("Facing east, from straight above.");
  const MenuBounds frame = menu_bounds(grace, "map:isle");
  RECT client{};
  GetClientRect(window, &client);
  const float to_x = client.right > 0 ? static_cast<float>(client.right) / 1920.0f : 1.0f;
  const float to_y = client.bottom > 0 ? static_cast<float>(client.bottom) / 1080.0f : 1.0f;
  const float mx = (frame.row[0] + frame.row[2] / 2) * to_x;
  const float my = (frame.row[1] + frame.row[3] / 3) * to_y;
  post_mouse(window, WM_MOUSEMOVE, mx, my);
  frames(game, 2);
  post_mouse(window, WM_RBUTTONDOWN, mx, my, MK_RBUTTON);
  frames(game, 2);
  for (int i = 1; i <= 8; ++i) {
    post_mouse(window, WM_MOUSEMOVE, mx, my + 10.0f * static_cast<float>(i) * to_y, MK_RBUTTON);
    frames(game, 1);
  }
  post_mouse(window, WM_RBUTTONUP, mx, my + 80.0f * to_y);
  menu = menu_after(game, grace, menu.lists);
  const bool tilted = shows_soon("Facing east, tilted");
  const std::string view_words = grace.menu_shows("tilted 40°") != 0 ? "tilted 40°" : "another tilt";
  save_shot(game.frame_and_read(kInputColour, PresentWith::present), "menu-map-tilted-1920x1080.bmp");
  press(window, 'R', 0x13);
  menu = menu_after(game, grace, menu.lists);
  const bool home = shows_soon("Facing north, from straight above. The whole map.");
  press(window, VK_ESCAPE, kScanEscape);
  menu = menu_after(game, grace, menu.lists);
  check(east && frame.found && tilted && home && std::string_view(menu.page) == "demo.map" &&
            std::string_view(menu.focused) == "map:isle",
        "map: turned with keys and tilted with the right button, in 3D (D305)",
        "E six times: facing east %s; the map's frame %s at %.0f,%.0f %.0fx%.0f; the right button's drag: %s (%s); "
        "R: home %s; Esc: page %s, focus %s",
        east ? "yes" : "NO", frame.found ? "drawn" : "NOT FOUND", frame.row[0], frame.row[1], frame.row[2],
        frame.row[3], tilted ? "tilted" : "NOT TILTED", view_words.c_str(), home ? "yes" : "NO", menu.page,
        menu.focused);

  // 5. A piece gained: the revision raised, the map composed and uploaded once more (G26's one exception).
  isle_rev = 2;
  publish_revision();
  st = grace.state();
  bool kept = true;  // the earlier texture drawn while the new one is composed: never "Drawing the map." again
  for (int i = 0; i < 600 && st.map_uploads < 2; ++i) {
    step(1);
    st = grace.state();
    kept = kept && grace.menu_shows("Drawing the map.") == 0;
  }
  step(20);
  st = grace.state();
  const bool shown = grace.menu_shows("The whole map.") != 0;
  const bool said = logged("for revision 2");
  check(tiles - tiles_first == 128 && st.map_uploads == 2 && st.maps_drawn == 1 && shown && said && kept,
        "map: a new revision composed and uploaded once more (G26)",
        "%d tiles asked again (128 wanted); %u upload(s) in all, %u drawn; \"The whole map.\" %s; the log says so %s; "
        "the earlier texture kept meanwhile %s",
        tiles - tiles_first, st.map_uploads, st.maps_drawn, shown ? "shown" : "NOT SHOWN", said ? "yes" : "NO",
        kept ? "yes" : "NO");

  // 5b. A piece gained while the last is still being composed (the map review, GraceUI 0.2.106): revision 3's first
  // tiles asked and left unanswered, then revision 4. Revision 3's requests still hold the space's eight, so revision
  // 4's wait their turn rather than being drawn as none: all 128 asked, and one upload more, revision 3's never made.
  const int tiles_before = tiles;
  const int stale_before = tiles_stale;
  isle_rev = 3;
  publish_revision();
  for (int i = 0; i < 25; ++i) {  // asked of the space, which does not poll meanwhile
    game.frame(kInputColour, PresentWith::present);
    Sleep(20);
  }
  isle_rev = 4;
  publish_revision();
  st = grace.state();
  for (int i = 0; i < 600 && st.map_uploads < 3; ++i) {
    step(1);
    st = grace.state();
  }
  step(20);
  st = grace.state();
  const int stale = tiles_stale - stale_before;
  const int fourth = tiles - tiles_before - stale;
  check(fourth == 128 && stale > 0 && stale <= 8 && st.map_uploads == 3 && logged("for revision 4") &&
            !logged("for revision 3"),
        "map: a revision gained while the last is composed waits for the space's requests (the map review)",
        "revision 4: %d tiles asked (128 wanted); revision 3's answered stale: %d (1 to 8); %u upload(s) in all (3 "
        "wanted); the log names revision 4 %s, revision 3 %s",
        fourth, stale, st.map_uploads, logged("for revision 4") ? "yes" : "NO",
        logged("for revision 3") ? "TOO" : "no");

  // 6. A page key (ABI 1.13, D306), as EldenNet's map key: G opens the menu on the isle's page with focus on its map,
  // the press masked from the game; pressed there again, the menu closes and the press reaches the game (G25 (a)); the
  // mod's pause makes G the game's at once.
  press(window, VK_F5, kScanF5);
  faded_out(game, grace);
  std::uint32_t page_key = 0;
  const GraceUiStatus page_status =
      api.register_page_key(demo.answer.consumer, "map", "Open the map", 'G', 0, "demo.map", page_key);
  step(10);  // armed on GraceUI's thread once it finds the page among the space's
  const int g_before = g_seen.key_down['G'];
  press(window, 'G', 0x22);
  menu = menu_after(game, grace, 0);
  for (int i = 0; i < 100 && std::string_view(grace.menu().focused) != "map:isle"; ++i) {
    step(1);
  }
  menu = grace.menu();
  const bool opened = menu.open == 1 && std::string_view(menu.page) == "demo.map" &&
                      std::string_view(menu.focused) == "map:isle";
  const int masked = g_seen.key_down['G'] - g_before;
  press(window, 'G', 0x22);
  faded_out(game, grace);
  step(5);
  const GraceUiTestMenu after_second = grace.menu();
  const int passed = g_seen.key_down['G'] - g_before;
  const GraceUiStatus pause_status = table->set_hotkey_enabled(demo.answer.consumer, page_key, 0);
  press(window, 'G', 0x22);
  step(10);
  const GraceUiTestMenu paused = grace.menu();
  const int paused_passed = g_seen.key_down['G'] - g_before;
  check(page_status == GRACEUI_OK && opened && masked == 0 && after_second.open == 0 && passed == 1 &&
            pause_status == GRACEUI_OK && paused.open == 0 && paused_passed == 2,
        "map: a page key opens its page, focus on the map; pressed again it closes the menu and reaches the game "
        "(D306)",
        "register_page_key: %s; G: the menu %s on %s, focus %s, %d press(es) reached the game; G again: the menu %s, "
        "%d in all reached it; paused: the menu %s, %d in all",
        status_name(page_status), menu.open == 1 ? "open" : "CLOSED", menu.page, menu.focused, masked,
        after_second.open == 0 ? "closed" : "STILL OPEN", passed, paused.open == 0 ? "closed" : "OPEN", paused_passed);

  // The key typed into a desktop's window, or into the menu's search, is that one's (D378): the menu, on the key's own
  // page, neither closes nor moves, and the letter never reaches the game.
  table->set_hotkey_enabled(demo.answer.consumer, page_key, 1);
  const Connected typist = connect(table, request_for("map-typist", GRACEUI_VERSION_PACK(0, 1, 0), "Map typist",
                                                      "panels textures holder-events windows"));
  GraceUiWindowDesc notes{};
  notes.size = sizeof notes;
  notes.key = "notes";
  notes.key_length = 5;
  notes.width = 300;
  notes.height = 200;
  notes.anchor = GRACEUI_ANCHOR_CENTRE;
  std::uint64_t notes_id = 0;
  const GraceUiStatus notes_made = table->create_window(typist.answer.consumer, &notes, &notes_id);
  step(10);
  press(window, 'G', 0x22);
  for (int i = 0; i < 100 && !(grace.menu().open == 1 && std::string_view(grace.menu().focused) == "map:isle"); ++i) {
    step(1);  // open first: the focus it had is told while it is closed too
  }
  const bool menu_first = grace.menu().open == 1;
  GraceUiInputAnswer notes_answer{};
  notes_answer.size = sizeof notes_answer;
  table->open_window(typist.answer.consumer, notes_id, &notes_answer);
  step(6);
  const int typed_before = g_seen.key_down['G'];
  press(window, 'G', 0x22);
  step(10);
  int g_told = 0;
  for (int i = 0; i < 64; ++i) {
    GraceUiEvent event{};
    event.size = sizeof event;
    if (table->poll(typist.answer.consumer, &event) != GRACEUI_OK || event.kind == GRACEUI_EVENT_NONE) {
      break;
    }
    g_told += event.kind == GRACEUI_EVENT_KEY && event.key == 'G' ? 1 : 0;
  }
  const GraceUiTestMenu while_typing = grace.menu();
  table->hide_panel(typist.answer.consumer, notes_id);
  step(4);
  post_key(window, VK_OEM_2, 0x35, true, false);  // "/", with its character as TranslateMessage posts it: the search
  PostMessageW(window, WM_CHAR, L'/', key_lparam(0x35, false, false));
  post_key(window, VK_OEM_2, 0x35, false, false);
  for (int i = 0; i < 100 && std::string_view(grace.menu().focused) != "search"; ++i) {
    step(1);
  }
  press(window, 'G', 0x22);
  step(10);
  const GraceUiTestMenu in_search = grace.menu();
  const int typed_through = g_seen.key_down['G'] - typed_before;
  check(notes_made == GRACEUI_OK && menu_first && notes_answer.answer == GRACEUI_INPUT_GRANTED && g_told == 2 &&
            while_typing.open == 1 && std::string_view(while_typing.page) == "demo.map" && in_search.open == 1 &&
            std::string_view(in_search.focused) == "search" && typed_through == 0,
        "map: its page key typed into a window or the search is theirs, not the menu's (D378)",
        "a window over the menu: %s; G told its mod %d time(s), the menu %s on %s; G in the search: the menu %s at %s; "
        "%d press(es) reached the game",
        answer_name(notes_answer.answer), g_told, while_typing.open == 1 ? "open" : "CLOSED", while_typing.page,
        in_search.open == 1 ? "open" : "CLOSED", in_search.focused, typed_through);
  table->disconnect(typist.answer.consumer);
  press(window, VK_ESCAPE, 0x01);  // out of the search
  step(4);
  press(window, VK_F5, kScanF5);
  faded_out(game, grace);
  table->set_hotkey_enabled(demo.answer.consumer, page_key, 0);
  step(4);

  // 7. Its layers (D307 to D312): published once the menu watches them, drawn over the land with their legend; F walks
  // them, the arrows to the harbour-mouth lamp, Enter shows its detail under the map; the menu's close tells the mod
  // the isle was seen, and for how long.
  layers_on = true;
  for (const std::string& topic : layers_waiting) {
    publish_body(topic);
  }
  seen_commands.clear();
  press(window, VK_F5, kScanF5);
  menu = menu_after(game, grace, 0);
  const auto shown_soon = [&](const char* words) {
    for (int i = 0; i < 150 && grace.menu_shows(words) == 0; ++i) {
      step(1);
    }
    return grace.menu_shows(words) != 0;
  };
  const bool legend = shown_soon("The keepers' walk") && shown_soon("Up to");
  // The walk, which its setting opens hidden, shown from the legend: its line drawn in one stroke (D316).
  for (int i = 0; i < 24 && std::string_view(grace.menu().focused) != "map-layer:isle/walk"; ++i) {
    press(window, VK_UP, 0x48);
    step(2);
  }
  for (int i = 0; i < 24 && std::string_view(grace.menu().focused) != "map-layer:isle/walk"; ++i) {
    press(window, VK_DOWN, 0x50);
    step(2);
  }
  const bool walk_entry = std::string_view(grace.menu().focused) == "map-layer:isle/walk";
  press(window, VK_RETURN, 0x1C);
  step(4);
  for (int i = 0; i < 24 && std::string_view(grace.menu().focused) != "map:isle"; ++i) {
    press(window, VK_UP, 0x48);
    step(2);
  }
  const bool on_isle = std::string_view(grace.menu().focused) == "map:isle";
  press(window, VK_RETURN, 0x1C);  // moving it
  step(4);
  press(window, 'F', 0x21);  // the item nearest the middle
  const bool found = shown_soon("Names: The high moor");
  bool lamp = false;
  for (int i = 0; i < 8 && !lamp; ++i) {
    press(window, VK_DOWN, 0x50);
    step(2);
    lamp = grace.menu_shows("Lanterns: The harbour-mouth lamp") != 0;
  }
  press(window, VK_RETURN, 0x1C);  // its detail
  const bool detail = shown_soon("Green, for the harbour mouth");
  save_shot(game.frame_and_read(kInputColour, PresentWith::present), "menu-map-layers-1920x1080.bmp");
  // The marks from the atlas (D313): baked at warm-up, every lantern its glow, disc, halo and lamp, four quads or more.
  const GraceUiTestMenu marks = grace.menu();
  const bool baked = marks.map_sprites == 1 && marks.sprites_drawn >= 4 * 4;
  press(window, VK_ESCAPE, kScanEscape);  // back to moving the map
  step(4);
  const bool walk_ended = grace.menu_shows("Facing north") != 0;
  press(window, VK_ESCAPE, kScanEscape);  // done moving it
  step(4);
  press(window, VK_F5, kScanF5);  // the menu closes: the isle was seen
  faded_out(game, grace);
  for (int i = 0; i < 100 && seen_commands.empty(); ++i) {
    step(1);
  }
  const Json seen = seen_commands.empty() ? Json::object() : seen_commands.front();
  const bool told = seen_commands.size() == 1 && seen.value("map", std::string()) == "isle" &&
                    seen.contains("shown_ms") && seen["shown_ms"].is_number_integer() &&
                    seen["shown_ms"].get<std::int64_t>() > 0;
  check(legend && walk_entry && on_isle && found && lamp && detail && walk_ended && told && baked,
        "map: its layers drawn with their legend, the marks from the atlas; F walks them to a lamp, Enter shows its "
        "detail; the close says the isle was seen (D307 to D313)",
        "legend and timeline %s; the walk shown from it %s; marks baked %s, %u sprites drawn; focus on the map %s; F "
        "found the high moor %s; the arrows reached the lamp %s; its detail %s; Esc back to moving %s; seen "
        "command(s) %zu: %s",
        legend ? "shown" : "NOT SHOWN", walk_entry ? "yes" : "NO", marks.map_sprites == 1 ? "yes" : "NO",
        marks.sprites_drawn,
        on_isle ? "yes" : "NO", found ? "yes" : "NO", lamp ? "yes" : "NO", detail ? "shown" : "NOT SHOWN",
        walk_ended ? "yes" : "NO", seen_commands.size(), seen.dump().c_str());
  grace.print_log();
}

// ---- The graph in game (D362): the demo space's keepers' year, published once the menu watches it, drawn from the
// atlas's lit bodies within its share of the list, its stops the browser's; explored with the keys: → through it in
// time, Enter on a place opening its lamp below the graph, as a map's item does (D312). Its body in two (D364): the
// first things a part the topic names, watched and published once named, the nights the topic's own, linked across;
// its topic the season's member, the page being scoped (D365).
void run_menu_graph(const std::wstring& dll) {
  using grace::protocol::Json;
  Game game(false, 1920, 1080);
  const HWND window = game.window();
  cursor_into(window);
  GraceUi grace;
  if (!grace.load(dll)) {
    fatal("graceui.dll did not load, or lacks the test exports");
  }
  const GraceUiApi1* table = start_host(game, grace);
  until_atlas(game, grace);
  const Connected demo = connect(table, request_for("demo", GRACEUI_VERSION_PACK(0, 1, 0), "The demo space", "notices"));
  const grace::pages::BuiltinSpace& space = grace::pages::builtin_spaces()[1];
  const GraceUiSpaceDesc desc = game_space(space.pages, space.settings);
  const GraceUiStatus registered = table->register_pages(demo.answer.consumer, &desc);

  // An invented year: its first things as the demo's fixture has them, a part of their own, then forty nights at the
  // harbour, each linked to the one before and to the place, so that the graph has depth, links and a thread.
  const Json first = Json::parse(R"({"nodes": [
    {"id": "place-00", "kind": "place", "label": "North light", "t": 0, "group": "north"},
    {"id": "person-00", "kind": "person", "label": "Orla Venn", "t": 120, "group": "north", "tip": "Met at North light",
     "chain": "keeper.orla"},
    {"id": "talk-00", "kind": "talk", "label": "A lamp lit", "t": 200, "group": "north"},
    {"id": "place-01", "kind": "place", "label": "Harbour wall", "t": 300, "group": "harbour", "detail": "harbour-mouth"},
    {"id": "story-00", "kind": "story", "label": "The long dark", "t": 400}],
    "links": [{"from": "person-00", "to": "place-00", "kind": "met"}, {"from": "place-01", "to": "story-00", "kind": "at"}]
  })");
  // Orla Venn's chain (1.30, proposal 0021): her meeting, then the nights at the North light, a strand of their own.
  Json year = Json::parse(R"({"parts": ["first"], "nodes": [], "links": [],
    "chains": [{"id": "keeper.orla", "title": "Orla Venn", "kind": "person"}]})");
  for (int i = 0; i < 40; ++i) {
    const std::string id = "night-" + std::to_string(i);
    year["nodes"].push_back(Json::object({{"id", id}, {"kind", "event"}, {"label", "Night " + std::to_string(i + 1)},
                                          {"t", 600 + i * 300}, {"group", i % 3 == 0 ? "north" : "harbour"}}));
    if (i % 3 == 0) {
      year["nodes"].back()["chain"] = "keeper.orla";
    }
    if (i < 7) {
      year["nodes"].back()["image"] = "year.n" + std::to_string(i);  // the first six captured below, the seventh never
    }
    year["links"].push_back(Json::object({{"from", id}, {"to", i % 3 == 0 ? "place-00" : "place-01"}, {"kind", "at"}}));
    if (i > 0) {
      year["links"].push_back(Json::object({{"from", "night-" + std::to_string(i - 1)}, {"to", id}, {"kind", "then"}}));
    }
  }
  const Json lamp = Json::parse(R"({"facts": {"items": [{"label": "Glass", "value": "Green, for the harbour mouth"}]}})");
  std::uint64_t state_rev = 0;
  bool watched = false;
  bool part_watched = false;
  // A long journey, as EldenNet's figures for 120 hours of play have it (K43): 60 people and 2,030 moments, 2,090
  // nodes and 4,059 links, its moments in 11 closed parts and the newest run in the topic with the people.
  std::map<std::string, Json> long_parts;
  int long_watched = 0;
  const auto publish = [&](const std::string& topic, const Json& body) {
    const std::string frame = R"({"v":1,"t":"state","space":"demo","topic":")" + topic + R"(","rev":)" +
                              std::to_string(++state_rev) + R"(,"body":)" + body.dump() + "}";
    table->publish(demo.answer.consumer, frame.data(), frame.size());
  };
  const auto serve_mod = [&] {
    for (int i = 0; i < 64; ++i) {
      const SpaceEvent e = poll_space(table, demo.answer.consumer);
      if (e.status != GRACEUI_OK || e.kind == GRACEUI_EVENT_NONE) {
        return;
      }
      if (e.kind == GRACEUI_EVENT_WATCHED) {
        const Json f = Json::parse(e.frame, nullptr, false);
        const std::string topic = f.is_object() && f.contains("topic") && f["topic"].is_string()
                                      ? f["topic"].get<std::string>() : std::string();
        if (topic == "lantern.seasons") {  // the page is scoped (D365): the season first, then its year
          publish(topic, Json::parse(R"({"choices": [{"id": "winter", "label": "This winter"}], "current": "winter"})"));
        } else if (topic == "lantern.year/winter") {
          watched = true;
          publish(topic, year);
        } else if (topic == "lantern.year_part/first") {  // named by the year's body: watched once it came (D364)
          part_watched = true;
          publish(topic, first);
        } else if (const auto at = long_parts.find(topic); at != long_parts.end()) {
          ++long_watched;
          publish(topic, at->second);
        } else if (topic == "lantern.lamp/harbour-mouth") {
          publish(topic, lamp);
        }
      }
      if (e.kind == GRACEUI_EVENT_COMMAND) {
        const std::string ok = R"({"v":1,"t":"result","space":"demo","id":0,"ok":true})";
        table->answer(demo.answer.consumer, e.reply, ok.data(), ok.size());
      }
    }
  };
  const auto shows_soon = [&](const char* words) {
    for (int i = 0; i < 150 && grace.menu_shows(words) == 0; ++i) {
      serve_mod();
      frames(game, 1);
      Sleep(20);
    }
    return grace.menu_shows(words) != 0;
  };
  const auto logged = [&](std::string_view words) {
    char line[200];
    for (std::uint32_t i = 0; grace.log_line(i, line, sizeof line) > 0; ++i) {
      if (std::string_view(line).find(words) != std::string_view::npos) {
        return true;
      }
    }
    return false;
  };

  // 0. The demo mod's pictures (ABI 1.17, D369): the game's frame captured under six of the keys its nights name, one
  // at a time, each end polled while the game presents, before the menu first opens (G47, D371).
  const auto take_picture = [&](const char* key) {
    GraceUiCaptureRequest request{};
    request.size = sizeof request;
    request.key = key;
    request.key_length = std::strlen(key);
    std::uint64_t ticket = 0;
    if (table->capture(demo.answer.consumer, &request, &ticket) != GRACEUI_OK) {
      return false;
    }
    char buffer[4096];
    for (int i = 0; i < 600; ++i) {
      for (int polls = 0; polls < 64; ++polls) {
        GraceUiEvent event{};
        event.size = sizeof event;
        event.frame = buffer;
        event.frame_capacity = sizeof buffer;
        if (table->poll(demo.answer.consumer, &event) != GRACEUI_OK || event.kind == GRACEUI_EVENT_NONE) {
          break;
        }
        if (event.kind == GRACEUI_EVENT_CAPTURED && event.ticket == ticket) {
          return event.capture_status == GRACEUI_CAPTURE_OK;
        }
      }
      frames(game, 1);
      Sleep(5);
    }
    return false;
  };
  int captured = 0;
  for (int i = 0; i < 6; ++i) {
    captured += take_picture(("year.n" + std::to_string(i)).c_str()) ? 1 : 0;
  }
  // 1. F5 opens the menu on the demo space; the rail is walked to Records' last page, The year.
  press(window, VK_F5, kScanF5);
  GraceUiTestMenu menu = menu_after(game, grace, 0);
  press(window, VK_ESCAPE, kScanEscape);  // to the rail
  menu = menu_after(game, grace, menu.lists);
  for (int i = 0; i < 40 && std::string_view(menu.focused) != "rail:demo.year"; ++i) {
    if (std::string_view(menu.focused) == "rail:records") {
      press(window, VK_RETURN, 0x1C);
      menu = menu_after(game, grace, menu.lists);
      if (std::string_view(menu.focused).rfind("rail:", 0) != 0) {
        press(window, VK_ESCAPE, kScanEscape);
        menu = menu_after(game, grace, menu.lists);
      }
      continue;
    }
    press(window, VK_DOWN, 0x50);
    menu = menu_after(game, grace, menu.lists);
    serve_mod();
  }
  press(window, VK_RETURN, 0x1C);
  menu = menu_after(game, grace, menu.lists);
  // 2. Watched and published: its stops come, the graph first.
  for (int i = 0; i < 300 && !watched; ++i) {
    serve_mod();
    frames(game, 1);
    Sleep(10);
  }
  const bool legend = shows_soon("Talks");
  // Focus lands on it by itself as it comes (D381): no key is pressed for it.
  menu = grace.menu();
  for (int i = 0; i < 300 && std::string_view(menu.focused) != "graph:year"; ++i) {
    serve_mod();
    frames(game, 1);
    Sleep(10);
    menu = grace.menu();
  }
  const std::string on_graph = menu.focused;
  const bool offered = shows_soon("Explore the graph");
  check(registered == GRACEUI_OK && std::string_view(menu.page) == "demo.year" && watched && part_watched &&
            legend && on_graph == "graph:year" && offered && !logged("no room for the map's marks"),
        "graph: drawn in game once published, its part watched once named, focus landing on it, its stops the browser's "
        "(D362, D364, D381)",
        "the demo space: %s; page %s; the year watched and published %s; its part %s; its legend %s; focus on %s; "
        "Enter's hint %s; the atlas %s", status_name(registered), menu.page, watched ? "yes" : "NO",
        part_watched ? "watched and published" : "NOT WATCHED", legend ? "drawn" : "NOT DRAWN",
        on_graph.c_str(), offered ? "shown" : "NOT SHOWN",
        logged("no room for the map's marks") ? "HAD NO ROOM FOR THE SPRITES" : "held its sprites");
  // 2b. Its pictures (G47, D371): the six kept, composed into one batch at the page's opening and uploaded once,
  // worn as faces in the graph and in Orla Venn's row; the seventh's node keeps its body.
  const auto batch_shown = [&](std::uint32_t uploads) {
    for (int i = 0; i < 300; ++i) {
      const GraceUiTestState st = grace.state();
      if (st.picture_uploads >= uploads && st.pictures_drawn == 1 && grace.menu().picture_cells == 6 &&
          grace.menu().picture_faces > 0) {
        return true;
      }
      serve_mod();
      frames(game, 1);
      Sleep(10);
    }
    return false;
  };
  const bool faces_shown = batch_shown(1);
  frames(game, 4);
  const GraceUiTestMenu faced = grace.menu();
  const std::uint32_t first_uploads = grace.state().picture_uploads;
  check(captured == 6 && faces_shown && first_uploads == 1 && faced.picture_cells == 6 && faced.picture_faces >= 2,
        "graph: its nodes' pictures composed into one batch at the page's opening, uploaded once and worn as faces "
        "(G47, D371)",
        "captured %d of 6; the batch %s; uploads %u (want 1); its pictures %u of 6; faces and row pictures drawn %u",
        captured, faces_shown ? "drawn" : "NOT DRAWN", first_uploads, faced.picture_cells, faced.picture_faces);
  // 3. Enter explores it; → three times: North light, Orla Venn, then (the talks hidden) the Harbour wall; Enter opens
  // its lamp below the graph. The list stays within the menu's reach and the menu stays on.
  press(window, VK_RETURN, 0x1C);
  menu = menu_after(game, grace, menu.lists);
  const bool exploring = shows_soon("Along links");
  for (int i = 0; i < 3; ++i) {
    press(window, VK_RIGHT, 0x4D);
    menu = menu_after(game, grace, menu.lists);
  }
  const bool walked = shows_soon("Harbour wall, Places, 5 min of play");
  save_shot(game.frame_and_read(kInputColour, PresentWith::present), "menu-graph-1920x1080.bmp");
  press(window, VK_RETURN, 0x1C);
  menu = menu_after(game, grace, menu.lists);
  const bool lamp_shown = shows_soon("Green, for the harbour mouth");
  frames(game, 4);
  const GraceUiTestMenu drawn = grace.menu();
  check(exploring && walked && lamp_shown && drawn.off == 0 && drawn.vertices > 2000 && drawn.vertices < 65536 &&
            std::string_view(drawn.focused) == "graph:year",
        "graph: explored with the keys, a place's lamp opened below it (D362)",
        "exploring %s; → to the Harbour wall %s; its lamp %s; the menu %s; the last list %u vertices, laid out in %u us; "
        "focus %s",
        exploring ? "began" : "DID NOT BEGIN", walked ? "said so" : "NOT SAID", lamp_shown ? "shown" : "NOT SHOWN",
        drawn.off == 0 ? "on" : "TURNED OFF", drawn.vertices, drawn.layout_us, drawn.focused);
  // 3b. Its chains (1.30, proposal 0021): Esc twice ends the exploring; ↓ is the first keeper's row; → lights its first
  // step, Enter frames the chain, the others falling back; the row drawn within the list's bound. Then back to the
  // graph, exploring again, for the long journey.
  press(window, VK_ESCAPE, kScanEscape);
  press(window, VK_ESCAPE, kScanEscape);
  menu = menu_after(game, grace, menu.lists);
  press(window, VK_DOWN, 0x50);
  menu = menu_after(game, grace, menu.lists);
  const std::string on_row = menu.focused;
  const bool row_hint = shows_soon("Show the chain, then open the step");
  press(window, VK_RIGHT, 0x4D);
  press(window, VK_RETURN, 0x1C);
  menu = menu_after(game, grace, menu.lists);
  frames(game, 4);
  const GraceUiTestMenu framed = grace.menu();
  save_shot(game.frame_and_read(kInputColour, PresentWith::present), "menu-graph-chains-1920x1080.bmp");
  check(on_row == "graph-chain:year/keeper.orla" && row_hint && framed.off == 0 && framed.vertices <= 13107,
        "graph: a keeper's chain, its row's first step lit and the chain framed (1.30, proposal 0021)",
        "focus %s; the row's hint %s; the menu %s; the list %u vertices of 13,107", on_row.c_str(),
        row_hint ? "shown" : "NOT SHOWN", framed.off == 0 ? "on" : "TURNED OFF", framed.vertices);
  press(window, VK_ESCAPE, kScanEscape);
  for (int i = 0; i < 30 && std::string_view(menu.focused) != "graph:year"; ++i) {
    press(window, VK_UP, 0x48);
    menu = menu_after(game, grace, menu.lists);
  }
  press(window, VK_RETURN, 0x1C);
  menu = menu_after(game, grace, menu.lists);
  // 4. The long journey (K43): the topic republished naming 11 parts, each watched and published once named; the
  // graph drawn whole once all have come, within its share of the list, and its layout's cost on GraceUI's thread.
  Json journey = Json::parse(R"({"parts": [], "nodes": [], "links": []})");
  const char* kinds[] = {"event", "event", "story", "event", "place", "talk"};
  constexpr int kMoments = 2030;
  constexpr int kPerPart = 185;
  for (int p = 0; p < 60; ++p) {
    journey["nodes"].push_back(Json::object({{"id", "p" + std::to_string(p)}, {"kind", "person"},
                                             {"label", "Keeper " + std::to_string(p + 1)}, {"t", p * 7000},
                                             {"group", "g" + std::to_string(p % 8)}}));
  }
  for (int m = 0; m < kMoments; ++m) {
    const int part = m / kPerPart;
    Json& into = part < 11 ? long_parts["lantern.year_part/s" + std::to_string(part)] : journey;
    if (!into.contains("nodes")) {
      into = Json::parse(R"({"nodes": [], "links": []})");
    }
    const std::string id = "m" + std::to_string(m);
    into["nodes"].push_back(Json::object({{"id", id}, {"kind", kinds[m % 6]}, {"label", "Moment " + std::to_string(m)},
                                          {"t", 300 + m * 212}, {"group", "g" + std::to_string((m / 40) % 8)},
                                          {"tip", "A moment of the long journey"}}));
    into["links"].push_back(Json::object({{"from", id}, {"to", "p" + std::to_string((m * 7) % 60)}, {"kind", "part"}}));
    if (m > 0) {
      into["links"].push_back(Json::object({{"from", "m" + std::to_string(m - 1)}, {"to", id}, {"kind", "then"}}));
    }
  }
  std::size_t largest = 0;
  for (int k = 0; k < 11; ++k) {
    journey["parts"].push_back("s" + std::to_string(k));
    largest = std::max(largest, long_parts["lantern.year_part/s" + std::to_string(k)].dump().size());
  }
  publish("lantern.year/winter", journey);
  for (int i = 0; i < 300 && long_watched < 11; ++i) {
    serve_mod();
    frames(game, 1);
    Sleep(10);
  }
  for (int i = 0; i < 10; ++i) {
    serve_mod();
    frames(game, 1);
  }
  press(window, 'R', 0x13);  // the whole journey in view: the camera stays where the player left it otherwise
  frames(game, 4);
  const GraceUiTestMenu long_drawn = grace.menu();
  save_shot(game.frame_and_read(kInputColour, PresentWith::present), "menu-graph-long-1920x1080.bmp");
  std::uint32_t slowest = 0;
  for (int i = 0; i < 8; ++i) {  // the menu lays out again each frame it draws: its cost, the worst of eight
    frames(game, 1);
    slowest = std::max(slowest, grace.menu().layout_us);
  }
  check(long_watched == 11 && long_drawn.off == 0 && long_drawn.vertices <= 13107 && slowest < 20000,
        "graph: a long journey in 11 parts, each watched once named, drawn to its end within a mod's bound for a "
        "list (K43, D364, D367)",
        "parts watched and published %d of 11 (the largest %zu bytes); the menu %s; the list %u vertices of 13,107; its "
        "layout and tessellation %u us at worst of eight frames", long_watched, largest,
        long_drawn.off == 0 ? "on" : "TURNED OFF", long_drawn.vertices, slowest);
  press(window, VK_ESCAPE, kScanEscape);
  press(window, VK_ESCAPE, kScanEscape);
  press(window, VK_F5, kScanF5);
  frames(game, 2);
  // 5. The menu opened again on the year, its pictures as they were: the batch drawn serves, nothing uploaded (G47).
  // Then one of them captured again while the menu is closed: the next opening composes and uploads it once more.
  const auto reopen = [&] {
    press(window, VK_F5, kScanF5);
    for (int i = 0; i < 60 && std::string_view(grace.menu().page) != "demo.year"; ++i) {
      serve_mod();
      frames(game, 1);
      Sleep(10);
    }
  };
  reopen();
  const bool again_shown = batch_shown(1);
  for (int i = 0; i < 30; ++i) {  // time for an upload that should not come
    serve_mod();
    frames(game, 1);
  }
  const std::uint32_t again_uploads = grace.state().picture_uploads;
  const std::string again_page = grace.menu().page;
  press(window, VK_F5, kScanF5);
  frames(game, 2);
  const bool recaptured = take_picture("year.n1");
  reopen();
  const bool changed_shown = batch_shown(2);
  const std::uint32_t changed_uploads = grace.state().picture_uploads;
  check(again_page == "demo.year" && again_shown && again_uploads == 1 && recaptured && changed_shown &&
            changed_uploads == 2,
        "graph: its batch uploaded again only at an opening after a picture it names changed (G47, D371)",
        "opened again on %s; its batch %s, uploads %u (want 1); a picture captured again %s; at the next opening the "
        "batch %s, uploads %u (want 2)", again_page.c_str(), again_shown ? "drawn" : "NOT DRAWN", again_uploads,
        recaptured ? "yes" : "NO", changed_shown ? "drawn" : "NOT DRAWN", changed_uploads);
  press(window, VK_F5, kScanF5);
  frames(game, 2);
}

// ---- GraceUI's desktop (G46, proposal 0019): two mods' windows inside GraceUI's area, over the menu. Each window's
// content is one solid quad of its mod's; GraceUI draws its frame. Opened with open_window, focused by a click, moved
// by its title bar, closed by Escape and by its close button, cycled with View and RB, and closed with the whole
// desktop by F5 and by danger; each change told to its mod as GRACEUI_EVENT_WINDOW, and its keys and clicks to it
// alone.
// The desktop scenarios' probes (G46): a mod's events polled with an event of ABI 1.16's size, gathered a few frames
// after what caused them; where a window is drawn; open_window's answer; and the events told in a line.
struct DeskProbe {
  Game& game;
  const GraceUi& grace;
  const GraceUiApi1* table;

  std::vector<GraceUiEvent> drain(GraceUiConsumer me) const {
    std::vector<GraceUiEvent> out;
    for (int i = 0; i < 64; ++i) {
      GraceUiEvent event{};
      event.size = sizeof event;
      if (table->poll(me, &event) != GRACEUI_OK || event.kind == GRACEUI_EVENT_NONE) {
        break;
      }
      out.push_back(event);
    }
    return out;
  }
  std::vector<GraceUiEvent> events(GraceUiConsumer me) const {
    frames(game, 4);
    std::vector<GraceUiEvent> out;
    for (int i = 0; i < 20; ++i) {
      for (const GraceUiEvent& e : drain(me)) {
        out.push_back(e);
      }
      if (!out.empty()) {
        frames(game, 2);
        for (const GraceUiEvent& e : drain(me)) {
          out.push_back(e);
        }
        break;
      }
      frames(game, 1);
    }
    return out;
  }
  std::array<float, 8> where(std::uint64_t panel) const {
    std::array<float, 8> out{};
    grace.get_window(panel, out.data());
    return out;
  }
  GraceUiInputAnswer open(GraceUiConsumer me, std::uint64_t panel) const {
    GraceUiInputAnswer answer{};
    answer.size = sizeof answer;
    table->open_window(me, panel, &answer);
    return answer;
  }
  static bool has(const std::vector<GraceUiEvent>& events, std::uint32_t what, std::uint32_t why = 0) {
    for (const GraceUiEvent& e : events) {
      if (e.kind == GRACEUI_EVENT_WINDOW && e.window_event == what && (why == 0 || e.window_why == why)) {
        return true;
      }
    }
    return false;
  }
  static std::string describe(const std::vector<GraceUiEvent>& events) {
    std::string text;
    for (const GraceUiEvent& e : events) {
      char part[96];
      if (e.kind == GRACEUI_EVENT_WINDOW) {
        static const char* const kWhat[] = {"?", "opened", "closed", "focused", "unfocused", "resized"};
        static const char* const kWhy[] = {"", "(button)", "(escape)", "(desktop)", "(danger)", "(mod)"};
        const bool closed = e.window_event == GRACEUI_WINDOW_CLOSED && e.window_why <= 5;
        std::snprintf(part, sizeof part, "%s%s", e.window_event <= 5 ? kWhat[e.window_event] : "?",
                      closed ? kWhy[e.window_why] : "");
      } else {
        std::snprintf(part, sizeof part, "kind %u", e.kind);
      }
      text += text.empty() ? "" : " ";
      text += part;
    }
    return text.empty() ? std::string("none") : text;
  }
};

void run_desktop(const std::wstring& dll) {
  Game game(false, 1920, 1080);
  const HWND window = game.window();
  cursor_into(window);
  GraceUi grace;
  if (!grace.load(dll)) {
    fatal("graceui.dll did not load, or lacks the test exports");
  }
  const GraceUiApi1* table = start_host(game, grace);
  until_atlas(game, grace);
  // The back buffer's pixels (where GraceUI places windows) as the window's client area's, where the mouse is posted.
  RECT client{};
  GetClientRect(window, &client);
  const float to_x = client.right > 0 ? static_cast<float>(client.right) / 1920.0f : 1.0f;
  const float to_y = client.bottom > 0 ? static_cast<float>(client.bottom) / 1080.0f : 1.0f;
  const auto mouse = [&](UINT message, float x, float y, WPARAM wparam = 0) {
    post_mouse(window, message, x * to_x, y * to_y, wparam);
  };
  constexpr Colour kOne{200, 60, 160};
  constexpr Colour kTwo{60, 170, 220};
  const char* caps = "panels textures hotkeys holder-events windows";
  const Connected one_mod = connect(table, request_for("desk-one", GRACEUI_VERSION_PACK(0, 1, 0), "Desk one", caps));
  const Connected two_mod = connect(table, request_for("desk-two", GRACEUI_VERSION_PACK(0, 1, 0), "Desk two", caps));
  HarnessMod one{table, one_mod.answer.consumer, 0};
  HarnessMod two{table, two_mod.answer.consumer, 0};
  const std::uint32_t white[16] = {0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu,
                                   0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu,
                                   0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu};
  const GraceUiStatus white_one = one.texture(4, 4, white, one.white);
  const GraceUiStatus white_two = two.texture(4, 4, white, two.white);
  const auto window_desc = [](const char* key, std::uint32_t flags, float w, float h, std::uint32_t anchor, float x,
                              float y) {
    GraceUiWindowDesc desc{};
    desc.size = sizeof desc;
    desc.flags = flags;
    desc.key = key;
    desc.key_length = std::strlen(key);
    desc.width = w;
    desc.height = h;
    desc.anchor = anchor;
    desc.x = x;
    desc.y = y;
    return desc;
  };
  GraceUiWindowDesc lamps = window_desc("lamps", GRACEUI_WINDOW_RESIZABLE, 400, 300, GRACEUI_ANCHOR_CENTRE, 0, 0);
  GraceUiWindowDesc ledger =
      window_desc("ledger", GRACEUI_WINDOW_TAKES_ESCAPE, 300, 200, GRACEUI_ANCHOR_TOP_LEFT, 60, 60);
  std::uint64_t first = 0;
  std::uint64_t second = 0;
  const GraceUiStatus made_one = table->create_window(one.me, &lamps, &first);
  const GraceUiStatus made_two = table->create_window(two.me, &ledger, &second);
  std::uint64_t again = 0;
  const GraceUiStatus same_key = table->create_window(one.me, &lamps, &again);
  GraceUiConnectRequest older = request_for("desk-old", GRACEUI_VERSION_PACK(0, 1, 0), "Desk old", caps);
  older.abi_minor = 15;
  const Connected old_mod = connect(table, older);
  const GraceUiStatus old_window = table->create_window(old_mod.answer.consumer, &lamps, &again);
  const GraceUiStatus shown = table->show_panel(one.me, first);
  GraceUiInputRequest held{};
  held.size = sizeof held;
  held.kind = GRACEUI_HOLDER_PANEL;
  held.wants = 7;
  held.panel = first;
  GraceUiInputAnswer held_answer{};
  held_answer.size = sizeof held_answer;
  const GraceUiStatus held_status = table->request_input(one.me, &held, &held_answer);
  const GraceUiStatus drawn_one = one.quad(first, 400, 300, kOne);
  const GraceUiStatus drawn_two = two.quad(second, 300, 200, kTwo);
  check(white_one == GRACEUI_OK && white_two == GRACEUI_OK && made_one == GRACEUI_OK && made_two == GRACEUI_OK &&
            same_key == GRACEUI_REFUSED && old_window == GRACEUI_REFUSED && shown == GRACEUI_REFUSED &&
            held_status == GRACEUI_REFUSED && drawn_one == GRACEUI_OK && drawn_two == GRACEUI_OK &&
            grace.desktop().open == 0,
        "desktop: windows made", "two mods' windows: %s, %s (closed: %u open); the same key again %s, a mod built for "
        "1.15 %s; show_panel %s, request_input %s; their lists %s, %s",
        status_name(made_one), status_name(made_two), grace.desktop().open, status_name(same_key),
        status_name(old_window), status_name(shown), status_name(held_status), status_name(drawn_one),
        status_name(drawn_two));

  // A window's events, polled with an event of ABI 1.16's size.
  const DeskProbe probe{game, grace, table};
  const auto drain = [&](GraceUiConsumer me) { return probe.drain(me); };
  const auto describe_events = [](const std::vector<GraceUiEvent>& events) { return DeskProbe::describe(events); };
  const auto window_events = [&](GraceUiConsumer me) { return probe.events(me); };
  const auto has = [](const std::vector<GraceUiEvent>& events, std::uint32_t what, std::uint32_t why = 0) {
    return DeskProbe::has(events, what, why);
  };
  const auto where = [&](std::uint64_t panel) { return probe.where(panel); };
  const auto open = [&](const HarnessMod& mod, std::uint64_t panel) { return probe.open(mod.me, panel); };

  // 1. open_window: the desktop opens (the menu's holder) with the window in front; opened with its size, focused.
  const GraceUiInputAnswer opened_one = open(one, first);
  const std::vector<GraceUiEvent> one_opened = window_events(one.me);
  GraceUiEvent opened_event{};
  for (const GraceUiEvent& e : one_opened) {
    if (e.kind == GRACEUI_EVENT_WINDOW && e.window_event == GRACEUI_WINDOW_OPENED) {
      opened_event = e;
    }
  }
  GraceUiTestDesktop desk = grace.desktop();
  const GraceUiTestMenu menu_open = grace.menu();
  const std::array<float, 8> at_one = where(first);
  Frame frame = game.frame_and_read(kBaseline, PresentWith::present);
  std::string why;
  const UINT cx = static_cast<UINT>(at_one[4] + at_one[6] / 2);
  const UINT cy = static_cast<UINT>(at_one[5] + at_one[7] / 2);
  // Away from the Grace pointer, which starts at the display's centre.
  const bool content_drawn = pixel_is(frame, static_cast<UINT>(at_one[4] + 30),
                                      static_cast<UINT>(at_one[5] + at_one[7] - 30), kOne, "its content", why, 12);
  const bool frame_drawn = !close_to(frame.at(static_cast<UINT>(at_one[0] + 60), static_cast<UINT>(at_one[1] + 8)),
                                     kOne, 30);
  check(opened_one.answer == GRACEUI_INPUT_GRANTED && has(one_opened, GRACEUI_WINDOW_OPENED) &&
            has(one_opened, GRACEUI_WINDOW_FOCUSED) && opened_event.window_width == 400 &&
            opened_event.window_height == 300 &&
            menu_open.open == 1 && desk.open == 1 && desk.focus == first && content_drawn && frame_drawn,
        "desktop: open_window", "answer %s; its events %s (%.0fx%.0f); the menu %s; %u window(s) open, focus %s; at "
        "%.0f,%.0f %.0fx%.0f, its content at %.0f,%.0f %.0fx%.0f%s; its title bar GraceUI's: %s",
        answer_name(opened_one.answer), describe_events(one_opened).c_str(), opened_event.window_width,
        opened_event.window_height, menu_open.open == 1 ? "open" : "CLOSED",
        desk.open, desk.focus == first ? "the window" : "NOT IT", at_one[0], at_one[1], at_one[2], at_one[3],
        at_one[4], at_one[5], at_one[6], at_one[7], why.c_str(), frame_drawn ? "yes" : "NO");

  // 2. The second mod's window joins it, in front, with the focus; the first hears unfocused.
  const GraceUiInputAnswer opened_two = open(two, second);
  const std::vector<GraceUiEvent> two_opened = window_events(two.me);
  const std::vector<GraceUiEvent> one_unfocused = window_events(one.me);
  desk = grace.desktop();
  const std::array<float, 8> at_two = where(second);
  check(opened_two.answer == GRACEUI_INPUT_GRANTED && has(two_opened, GRACEUI_WINDOW_OPENED) &&
            has(two_opened, GRACEUI_WINDOW_FOCUSED) && has(one_unfocused, GRACEUI_WINDOW_UNFOCUSED) &&
            desk.open == 2 && desk.focus == second && desk.front == second,
        "desktop: a second mod's window", "answer %s; its events %s; the first's %s; %u open, focus and front the "
        "second's: %s, %s; at %.0f,%.0f",
        answer_name(opened_two.answer), describe_events(two_opened).c_str(), describe_events(one_unfocused).c_str(),
        desk.open, desk.focus == second ? "yes" : "NO", desk.front == second ? "yes" : "NO", at_two[4], at_two[5]);

  // 3. A click in the first's content: it takes the focus, comes to the front, and its mod gets the press, in its
  // content's pixels.
  mouse(WM_MOUSEMOVE, static_cast<float>(cx), static_cast<float>(cy));
  frames(game, 2);
  mouse(WM_LBUTTONDOWN, static_cast<float>(cx), static_cast<float>(cy), MK_LBUTTON);
  mouse(WM_LBUTTONUP, static_cast<float>(cx), static_cast<float>(cy));
  const std::vector<GraceUiEvent> clicked = window_events(one.me);
  const std::vector<GraceUiEvent> two_lost = window_events(two.me);
  bool pressed = false;
  float press_x = -1;
  float press_y = -1;
  for (const GraceUiEvent& e : clicked) {
    if (e.kind == GRACEUI_EVENT_POINTER && e.button_event != 0 && e.pressed != 0 && e.panel_id == first) {
      pressed = true;
      press_x = e.x;
      press_y = e.y;
    }
  }
  desk = grace.desktop();
  check(pressed && std::fabs(press_x - at_one[6] / 2) <= 2 && std::fabs(press_y - at_one[7] / 2) <= 2 &&
            has(clicked, GRACEUI_WINDOW_FOCUSED) && has(two_lost, GRACEUI_WINDOW_UNFOCUSED) && desk.focus == first &&
            desk.front == first,
        "desktop: a click focuses", "the first's events %s; its press %s at %.0f,%.0f in its content; the second's %s; "
        "focus and front the first's: %s, %s",
        describe_events(clicked).c_str(), pressed ? "came" : "MISSING", press_x, press_y,
        describe_events(two_lost).c_str(), desk.focus == first ? "yes" : "NO", desk.front == first ? "yes" : "NO");

  // 4. A key while it has the focus: its mod's alone, with the window's id; the menu takes nothing.
  const std::uint32_t inputs_before = grace.menu().inputs;
  press(window, 'K', 0x25);
  const std::vector<GraceUiEvent> keyed = window_events(one.me);
  const std::vector<GraceUiEvent> two_keys = drain(two.me);
  bool key_down = false;
  for (const GraceUiEvent& e : keyed) {
    key_down = key_down || (e.kind == GRACEUI_EVENT_KEY && e.key == 'K' && e.pressed != 0 && e.panel_id == first);
  }
  check(key_down && two_keys.empty() && grace.menu().inputs == inputs_before, "desktop: keys to the focused window",
        "K: the first's events %s, a press %s; the second's %s; the menu's inputs %u then %u",
        describe_events(keyed).c_str(), key_down ? "yes" : "NO", describe_events(two_keys).c_str(), inputs_before,
        grace.menu().inputs);

  // 5. Its title bar dragged: it moves, whole, and its place is kept for the next opening.
  const float tx = at_one[0] + 60;
  const float ty = at_one[1] + 10;
  mouse(WM_MOUSEMOVE, tx, ty);
  frames(game, 2);
  mouse(WM_LBUTTONDOWN, tx, ty, MK_LBUTTON);
  frames(game, 2);
  mouse(WM_MOUSEMOVE, tx + 100, ty + 50, MK_LBUTTON);
  frames(game, 2);
  mouse(WM_LBUTTONUP, tx + 100, ty + 50);
  frames(game, 6);
  const std::array<float, 8> moved = where(first);
  desk = grace.desktop();
  frame = game.frame_and_read(kBaseline, PresentWith::present);
  why.clear();
  const bool moved_drawn = pixel_is(frame, static_cast<UINT>(moved[4] + 30),
                                    static_cast<UINT>(moved[5] + moved[7] - 30), kOne, "moved", why, 12);
  check(std::fabs(moved[4] - at_one[4] - 100) <= 1 && std::fabs(moved[5] - at_one[5] - 50) <= 1 && desk.places >= 1 &&
            moved_drawn,
        "desktop: a title bar dragged", "content from %.0f,%.0f to %.0f,%.0f; places kept %u%s", at_one[4], at_one[5],
        moved[4], moved[5], desk.places, why.c_str());

  // 6. Escape on the first, which does not take it: it closes, told why; the second takes the focus. Escape on the
  // second, which takes it: its mod's key.
  drain(one.me);
  drain(two.me);
  press(window, VK_ESCAPE, 0x01);
  const std::vector<GraceUiEvent> escaped = window_events(one.me);
  const std::vector<GraceUiEvent> two_focused = window_events(two.me);
  press(window, VK_ESCAPE, 0x01);
  const std::vector<GraceUiEvent> two_escape = window_events(two.me);
  bool escape_key = false;
  for (const GraceUiEvent& e : two_escape) {
    escape_key = escape_key || (e.kind == GRACEUI_EVENT_KEY && e.key == VK_ESCAPE && e.panel_id == second);
  }
  desk = grace.desktop();
  check(has(escaped, GRACEUI_WINDOW_CLOSED, GRACEUI_WINDOW_BY_ESCAPE) && has(two_focused, GRACEUI_WINDOW_FOCUSED) &&
            escape_key && desk.open == 1 && desk.focus == second && grace.menu().open == 1,
        "desktop: Escape", "the first's events %s; the second's %s, then %s (its key %s); %u open, the menu %s",
        describe_events(escaped).c_str(), describe_events(two_focused).c_str(), describe_events(two_escape).c_str(),
        escape_key ? "yes" : "NO", desk.open, grace.menu().open == 1 ? "open" : "CLOSED");

  // 7. The second's close button: it closes, told why; the menu stays open, with nothing over it.
  const std::array<float, 8> at_second = where(second);
  const float bx = at_second[0] + at_second[2] - 12;
  const float by = at_second[1] + 12;
  mouse(WM_MOUSEMOVE, bx, by);
  frames(game, 2);
  mouse(WM_LBUTTONDOWN, bx, by, MK_LBUTTON);
  mouse(WM_LBUTTONUP, bx, by);
  const std::vector<GraceUiEvent> buttoned = window_events(two.me);
  desk = grace.desktop();
  check(has(buttoned, GRACEUI_WINDOW_CLOSED, GRACEUI_WINDOW_BY_CLOSE_BUTTON) && desk.open == 0 &&
            grace.menu().open == 1,
        "desktop: the close button", "at %.0f,%.0f: the second's events %s; %u open; the menu %s", bx, by,
        describe_events(buttoned).c_str(), desk.open, grace.menu().open == 1 ? "open" : "CLOSED");

  // 8. Opened again: where the player left it.
  open(one, first);
  window_events(one.me);
  const std::array<float, 8> reopened = where(first);
  check(std::fabs(reopened[4] - moved[4]) <= 1 && std::fabs(reopened[5] - moved[5]) <= 1,
        "desktop: its place remembered", "reopened at %.0f,%.0f, left at %.0f,%.0f", reopened[4], reopened[5],
        moved[4], moved[5]);

  // 9. View with RB: the focus cycles to the menu, then back to the window; the pad's buttons go to the window's mod.
  const auto pad_chord = [&](std::uint32_t buttons) {
    grace.pad_state(0, XINPUT_GAMEPAD_BACK, 0, 0, 0, 0, 0, 0);
    frames(game, 2);
    grace.pad_state(0, XINPUT_GAMEPAD_BACK | buttons, 0, 0, 0, 0, 0, 0);
    frames(game, 2);
    grace.pad_state(0, 0, 0, 0, 0, 0, 0, 0);
    frames(game, 4);
  };
  frames(game, 2);
  grace.pad_state(0, 0, 0, 0, 0, 0, 0, 0);
  frames(game, 2);
  pad_chord(XINPUT_GAMEPAD_RIGHT_SHOULDER);
  const GraceUiTestDesktop cycled = grace.desktop();
  pad_chord(XINPUT_GAMEPAD_RIGHT_SHOULDER);
  const GraceUiTestDesktop back = grace.desktop();
  drain(one.me);
  grace.pad_state(0, XINPUT_GAMEPAD_A, 0, 0, 0, 0, 0, 0);
  frames(game, 2);
  grace.pad_state(0, 0, 0, 0, 0, 0, 0, 0);
  const std::vector<GraceUiEvent> pad_events = window_events(one.me);
  bool pad_a = false;
  for (const GraceUiEvent& e : pad_events) {
    pad_a = pad_a || (e.kind == GRACEUI_EVENT_PAD && e.button == XINPUT_GAMEPAD_A && e.panel_id == first);
  }
  check(cycled.focused == 0 && back.focus == first && pad_a, "desktop: the pad",
        "View and RB: the focus on %s, then on %s; A: the window's events %s (A %s)",
        cycled.focused == 0 ? "the menu" : "A WINDOW", back.focus == first ? "the window" : "NOT IT",
        describe_events(pad_events).c_str(), pad_a ? "yes" : "NO");

  // 10. F5 closes the whole desktop: the window closes, told why; danger likewise, after open_window opens it again.
  press(window, VK_F5, kScanF5);
  const std::vector<GraceUiEvent> by_f5 = window_events(one.me);
  const GraceUiTestDesktop after_f5 = grace.desktop();
  const bool menu_closed = grace.menu().open == 0;
  open(one, first);
  window_events(one.me);
  grace.set_world(GRACEUI_TEST_WORLD_DANGER);
  const std::vector<GraceUiEvent> by_danger = window_events(one.me);
  const GraceUiInputAnswer in_danger = open(one, first);
  grace.set_world(0);
  frames(game, 4);
  check(has(by_f5, GRACEUI_WINDOW_CLOSED, GRACEUI_WINDOW_BY_DESKTOP) && after_f5.open == 0 && menu_closed &&
            has(by_danger, GRACEUI_WINDOW_CLOSED, GRACEUI_WINDOW_BY_DANGER) &&
            in_danger.answer == GRACEUI_INPUT_NOT_NOW && in_danger.why == GRACEUI_NOT_NOW_DANGER,
        "desktop: closed whole", "F5: %s, %u open, the menu %s; danger: %s; open_window in danger %s",
        describe_events(by_f5).c_str(), after_f5.open, menu_closed ? "closed" : "OPEN",
        describe_events(by_danger).c_str(), answer_name(in_danger.answer));

  // 11. A mod gone: its window leaves the desktop, and the desktop stays usable.
  open(one, first);
  open(two, second);
  frames(game, 4);
  const GraceUiTestDesktop both = grace.desktop();
  table->disconnect(two.me);
  frames(game, 4);
  const GraceUiTestDesktop after_gone = grace.desktop();
  press(window, VK_F5, kScanF5);
  frames(game, 4);
  check(both.open == 2 && after_gone.open == 1 && after_gone.focus == first && grace.desktop().open == 0,
        "desktop: a mod gone", "%u open, then %u after its disconnect (focus the first's: %s); F5 closed it: %u open",
        both.open, after_gone.open, after_gone.focus == first ? "yes" : "NO", grace.desktop().open);

  // 12. Windowed (ui.menu.layout, set on GraceUI › Menu's own row): the menu lays out in a frame of 80 % of the display,
  // centred, the game seen around it with no scrim; a window opened then lies inside the frame; full screen again.
  press(window, VK_F5, kScanF5);
  GraceUiTestMenu menu = menu_after(game, grace, 0);
  for (int i = 0; i < 20 && std::string_view(menu.focused) != "setting:ui.menu.layout"; ++i) {
    press(window, VK_DOWN, 0x50);
    menu = menu_after(game, grace, menu.lists);
  }
  const std::string layout_row(menu.focused);
  press(window, VK_RIGHT, 0x4D);
  menu = menu_after(game, grace, menu.lists);
  frames(game, 4);
  const std::string windowed_setting = grace.setting("ui.menu.layout");
  const GraceUiTestDesktop windowed = grace.desktop();
  frame = game.frame_and_read(kBaseline, PresentWith::present);
  const bool game_beside = close_to(frame.at(40, 540), kBaseline, 3) && close_to(frame.at(960, 30), kBaseline, 3);
  const bool menu_inside = !close_to(frame.at(960, 540), kBaseline, 3);
  open(one, first);
  window_events(one.me);
  const std::array<float, 8> inside = where(first);
  const bool within = inside[0] >= windowed.area[0] && inside[1] >= windowed.area[1] &&
                      inside[0] + inside[2] <= windowed.area[0] + windowed.area[2] + 0.5f &&
                      inside[1] + inside[3] <= windowed.area[1] + windowed.area[3] + 0.5f;
  check(layout_row == "setting:ui.menu.layout" && windowed_setting == "\"windowed\"" && windowed.layout == 1 &&
            windowed.area[0] > 150 && windowed.area[2] < 1600 && game_beside && menu_inside && within,
        "desktop: windowed", "the row %s; ui.menu.layout %s; the menu in %.0f,%.0f %.0fx%.0f; the game beside it %s, "
        "the menu drawn inside %s; a window opened inside it at %.0f,%.0f %.0fx%.0f: %s",
        layout_row.c_str(), windowed_setting.c_str(), windowed.area[0], windowed.area[1], windowed.area[2],
        windowed.area[3], game_beside ? "yes" : "NO", menu_inside ? "yes" : "NO", inside[0], inside[1], inside[2],
        inside[3], within ? "yes" : "NO");
  table->hide_panel(one.me, first);  // the mod closes its own window: the menu has the keys again
  window_events(one.me);
  press(window, VK_LEFT, 0x4B);
  menu = menu_after(game, grace, menu.lists);
  frames(game, 4);
  const GraceUiTestDesktop full = grace.desktop();
  check(grace.setting("ui.menu.layout") == "\"full\"" && full.layout == 0 && full.area[0] == 0 && full.area[2] == 1920,
        "desktop: full screen again", "ui.menu.layout %s; the menu in %.0f,%.0f %.0fx%.0f",
        grace.setting("ui.menu.layout").c_str(), full.area[0], full.area[1], full.area[2], full.area[3]);

  // 13. A press's release goes to the window that saw it, wherever the focus is by then (D378): A held in the window
  // while a click gives the menu the focus; and a key held on the menu while a window opens is never that window's.
  open(one, first);
  window_events(one.me);
  const auto keys_told = [](const std::vector<GraceUiEvent>& events, std::uint32_t vk, std::uint32_t pressed) {
    int count = 0;
    for (const GraceUiEvent& e : events) {
      count += e.kind == GRACEUI_EVENT_KEY && e.key == vk && e.pressed == pressed ? 1 : 0;
    }
    return count;
  };
  post_key(window, 'A', 0x1E, true, false);
  const std::vector<GraceUiEvent> held_a = window_events(one.me);
  mouse(WM_MOUSEMOVE, 40, 1000);
  frames(game, 2);
  mouse(WM_LBUTTONDOWN, 40, 1000, MK_LBUTTON);
  mouse(WM_LBUTTONUP, 40, 1000);
  window_events(one.me);  // unfocused
  const bool on_menu = grace.desktop().focused == 0;
  post_key(window, 'A', 0x1E, false, false);
  const std::vector<GraceUiEvent> let_go_a = window_events(one.me);
  table->hide_panel(one.me, first);
  window_events(one.me);
  post_key(window, 'S', 0x1F, true, false);
  frames(game, 4);
  open(one, first);
  window_events(one.me);
  post_key(window, 'S', 0x1F, true, true);
  post_key(window, 'S', 0x1F, false, false);
  frames(game, 6);
  const std::vector<GraceUiEvent> not_its = drain(one.me);
  check(keys_told(held_a, 'A', 1) == 1 && on_menu && keys_told(let_go_a, 'A', 0) == 1 &&
            keys_told(not_its, 'S', 0) == 0 && keys_told(not_its, 'S', 1) == 0,
        "desktop: a release goes to the window that saw the press (D378)",
        "A down: told %d; the focus on the menu: %s; A up: told %d; S held from the menu: %d repeat(s), "
        "%d release(s) told",
        keys_told(held_a, 'A', 1), on_menu ? "yes" : "NO", keys_told(let_go_a, 'A', 0), keys_told(not_its, 'S', 1),
        keys_told(not_its, 'S', 0));

  // 14. An Alt+Tab with the window open and a key held in it: the key's release is told; a window a mod opens meanwhile
  // is answered not now, the kept window stays, and the return finds it open (D378, G40).
  drain(one.me);
  post_key(window, 'D', 0x20, true, false);
  window_events(one.me);
  const HWND other = CreateWindowExW(0, L"GraceHarness", L"other", WS_OVERLAPPEDWINDOW, 700, 400, 200, 120, nullptr,
                                     nullptr, GetModuleHandleW(nullptr), nullptr);
  ShowWindow(other, SW_SHOW);
  SetForegroundWindow(other);
  SetFocus(other);
  pump_messages();
  const std::vector<GraceUiEvent> away_events = window_events(one.me);
  const GraceUiInputAnswer behind = open(one, first);
  frames(game, 4);
  const std::vector<GraceUiEvent> behind_events = drain(one.me);
  const std::uint32_t kept_open = grace.desktop().open;
  const std::array<float, 8> away_at = where(first);  // its content, on the screen as the menu is (G49)
  std::string away_why;
  const Frame away_shot = game.frame_and_read(kInputColour, PresentWith::present);
  const auto drawn_in = [&](const Frame& shot) {
    return pixel_is(shot, static_cast<UINT>(away_at[4] + 30), static_cast<UINT>(away_at[5] + away_at[7] - 30), kOne, "away",
                    away_why, 12);
  };
  const bool still_drawn = drawn_in(away_shot);
  DestroyWindow(other);
  cursor_into(window);
  pump_messages();
  int without = 0;  // the return's frames that lack it
  for (int i = 0; i < 100 && (i < 12 || grace.menu().open == 0); ++i) {
    without += drawn_in(game.frame_and_read(kInputColour, PresentWith::present)) ? 0 : 1;
  }
  frames(game, 4);
  const GraceUiTestDesktop returned = grace.desktop();
  const std::vector<GraceUiEvent> returned_events = drain(one.me);
  check(keys_told(away_events, 'D', 0) == 1 && behind.answer == GRACEUI_INPUT_NOT_NOW &&
            behind.why == GRACEUI_NOT_NOW_NOT_READY && kept_open == 1 && still_drawn && without == 0 && returned.open == 1 &&
            returned.focus == first && !has(away_events, GRACEUI_WINDOW_CLOSED) && !has(behind_events, GRACEUI_WINDOW_CLOSED) &&
            !has(returned_events, GRACEUI_WINDOW_CLOSED),
        "desktop: an Alt+Tab with a window open (D378)",
        "away: D's release told %d time(s), %s; open_window behind another app: %s (why %u), %u kept, %s; back: %d frame(s) "
        "without it, %u open, focus %s, told %s",
        keys_told(away_events, 'D', 0), describe_events(away_events).c_str(), answer_name(behind.answer), behind.why,
        kept_open, still_drawn ? "still drawn" : "NOT DRAWN", without, returned.open, returned.focus == first ? "the window" : "NOT IT",
        describe_events(returned_events).c_str());
  press(window, VK_F5, kScanF5);
  frames(game, 4);
}

std::string user_file_of(const std::wstring& dll, const wchar_t* name);

// The desktop's places across a restart, and the pad's pointer (G46). It runs right after the desktop scenario and
// starts from what that one kept in user\windows.toml: its first window, dragged 100, 50 from where it first opened,
// opens there again. With Pad pointer on (GraceUI › Menu's own row), the left stick moves the Grace pointer over a
// window and A presses there, as the mouse's left button, never as the pad's A. Reset window positions forgets every
// place, and the window opens where it first did.
void run_desktop_kept(const std::wstring& dll) {
  g_keep_settings = true;  // windows.toml as the desktop scenario left it
  Game game(false, 1920, 1080);
  const HWND window = game.window();
  cursor_into(window);
  GraceUi grace;
  if (!grace.load(dll)) {
    fatal("graceui.dll did not load, or lacks the test exports");
  }
  const GraceUiApi1* table = start_host(game, grace);
  until_atlas(game, grace);
  RECT client{};
  GetClientRect(window, &client);
  const float to_x = client.right > 0 ? static_cast<float>(client.right) / 1920.0f : 1.0f;
  const float to_y = client.bottom > 0 ? static_cast<float>(client.bottom) / 1080.0f : 1.0f;
  const DeskProbe probe{game, grace, table};
  constexpr Colour kOne{200, 60, 160};
  const char* caps = "panels textures hotkeys holder-events windows";
  const Connected one_mod = connect(table, request_for("desk-one", GRACEUI_VERSION_PACK(0, 1, 0), "Desk one", caps));
  HarnessMod one{table, one_mod.answer.consumer, 0};
  const std::uint32_t white[16] = {0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu,
                                   0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu,
                                   0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu};
  const GraceUiStatus white_one = one.texture(4, 4, white, one.white);
  // The desktop scenario's resizable window again, by its key, and one like it under a key never kept.
  GraceUiWindowDesc desc{};
  desc.size = sizeof desc;
  desc.flags = GRACEUI_WINDOW_RESIZABLE;
  desc.key = "lamps";
  desc.key_length = 5;
  desc.width = 400;
  desc.height = 300;
  desc.anchor = GRACEUI_ANCHOR_CENTRE;
  std::uint64_t lamps = 0;
  std::uint64_t fresh = 0;
  const GraceUiStatus made_lamps = table->create_window(one.me, &desc, &lamps);
  desc.key = "fresh";
  const GraceUiStatus made_fresh = table->create_window(one.me, &desc, &fresh);
  const GraceUiStatus drawn = one.quad(lamps, 400, 300, kOne);
  const GraceUiStatus drawn_fresh = one.quad(fresh, 400, 300, kOne);
  frames(game, 4);
  const std::uint32_t places_read = grace.desktop().places;
  const std::string kept_file = user_file_of(dll, L"windows.toml");

  // Pad pointer on, on GraceUI › Menu's own row, before any window has the keys.
  press(window, VK_F5, kScanF5);
  GraceUiTestMenu menu = menu_after(game, grace, 0);
  for (int i = 0; i < 24 && std::string_view(menu.focused) != "setting:ui.pad.virtual_mouse"; ++i) {
    press(window, VK_DOWN, 0x50);
    menu = menu_after(game, grace, menu.lists);
  }
  const std::string pointer_row(menu.focused);
  press(window, VK_RETURN, 0x1C);
  for (int i = 0; i < 150 && grace.setting("ui.pad.virtual_mouse") != "true"; ++i) {
    frames(game, 1);
  }

  // 1. The window that was never kept opens where its description puts it; the kept one where the player left it.
  const GraceUiInputAnswer fresh_open = probe.open(one.me, fresh);
  probe.events(one.me);
  const std::array<float, 8> first_place = probe.where(fresh);
  table->hide_panel(one.me, fresh);
  probe.events(one.me);
  const GraceUiInputAnswer lamps_open = probe.open(one.me, lamps);
  const std::vector<GraceUiEvent> opened = probe.events(one.me);
  const std::array<float, 8> kept = probe.where(lamps);
  check(white_one == GRACEUI_OK && made_lamps == GRACEUI_OK && made_fresh == GRACEUI_OK && drawn == GRACEUI_OK &&
            drawn_fresh == GRACEUI_OK && places_read >= 1 && kept_file.find("desk-one") != std::string::npos &&
            kept_file.find("lamps") != std::string::npos && fresh_open.answer == GRACEUI_INPUT_GRANTED &&
            lamps_open.answer == GRACEUI_INPUT_GRANTED && DeskProbe::has(opened, GRACEUI_WINDOW_OPENED) &&
            std::fabs(kept[4] - first_place[4] - 100) <= 2 && std::fabs(kept[5] - first_place[5] - 50) <= 2,
        "desktop kept: a place from the session before",
        "%u place(s) read from windows.toml (%zu bytes, desk-one's lamps %s); a window never kept opened at %.0f,%.0f; "
        "the kept one at %.0f,%.0f (%s)",
        places_read, kept_file.size(), kept_file.find("lamps") != std::string::npos ? "in it" : "MISSING",
        first_place[4], first_place[5], kept[4], kept[5], DeskProbe::describe(opened).c_str());

  // 2. Pad pointer: the pointer put over the window's content by the mouse, then the left stick held half over to the
  // right for 0.3 s: the window's mod sees it move right in its content's pixels; A then presses where it rests, as
  // the left button, and the mod never sees the pad's A.
  const float cx = kept[4] + kept[6] / 2;
  const float cy = kept[5] + kept[7] / 2;
  post_mouse(window, WM_MOUSEMOVE, cx * to_x, cy * to_y);
  float first_x = -1;
  float first_y = -1;
  for (const GraceUiEvent& e : probe.events(one.me)) {
    if (e.kind == GRACEUI_EVENT_POINTER && e.button_event == 0 && e.panel_id == lamps) {
      first_x = e.x;  // where the mouse left it; its moves come merged, the newest place alone
      first_y = e.y;
    }
  }
  const DWORD start = GetTickCount();
  while (GetTickCount() - start < 300) {
    grace.pad_state(0, 0, 0, 0, 20480, 0, 0, 0);  // 0.625 of the stick's travel: a quarter of the pointer's speed
    frames(game, 1);
    Sleep(10);
  }
  grace.pad_state(0, 0, 0, 0, 0, 0, 0, 0);
  float last_x = -1;
  float last_y = -1;
  for (const GraceUiEvent& e : probe.events(one.me)) {
    if (e.kind == GRACEUI_EVENT_POINTER && e.button_event == 0 && e.panel_id == lamps) {
      last_x = e.x;
      last_y = e.y;
    }
  }
  grace.pad_state(0, XINPUT_GAMEPAD_A, 0, 0, 0, 0, 0, 0);
  frames(game, 3);
  grace.pad_state(0, 0, 0, 0, 0, 0, 0, 0);
  const std::vector<GraceUiEvent> pressed = probe.events(one.me);
  bool press_came = false;
  bool pad_a = false;
  float press_x = -1;
  for (const GraceUiEvent& e : pressed) {
    if (e.kind == GRACEUI_EVENT_POINTER && e.button_event != 0 && e.pressed != 0 && e.panel_id == lamps) {
      press_came = true;
      press_x = e.x;
    }
    pad_a = pad_a || (e.kind == GRACEUI_EVENT_PAD && e.button == XINPUT_GAMEPAD_A);
  }
  check(pointer_row == "setting:ui.pad.virtual_mouse" && grace.setting("ui.pad.virtual_mouse") == "true" &&
            first_x >= 0 && last_x - first_x >= 20 && std::fabs(last_y - first_y) <= 2 && press_came &&
            std::fabs(press_x - last_x) <= 3 && !pad_a,
        "desktop kept: the pad's pointer",
        "the row %s, Pad pointer %s; the stick held right 0.3 s: the window saw the pointer from %.0f,%.0f to "
        "%.0f,%.0f in its content; A: a press %s at x %.0f, the pad's A %s",
        pointer_row.c_str(), grace.setting("ui.pad.virtual_mouse").c_str(), first_x, first_y, last_x, last_y,
        press_came ? "came" : "MISSING", press_x, pad_a ? "SEEN" : "not seen");

  // 3. Reset window positions, the Windows section's own action, above its rows: every place forgotten, the file with
  // them; the window opens where it first did.
  table->hide_panel(one.me, lamps);  // the menu has the keys again
  probe.events(one.me);
  menu = grace.menu();
  std::string walk(menu.focused);
  for (int i = 0; i < 6 && !std::string_view(menu.focused).ends_with("reset-windows"); ++i) {
    press(window, VK_UP, 0x48);
    menu = menu_after(game, grace, menu.lists);
    walk += std::string(" ") + menu.focused;
  }
  const std::string reset_row(menu.focused);
  press(window, VK_RETURN, 0x1C);
  menu = menu_after(game, grace, menu.lists);
  press(window, VK_RETURN, 0x1C);  // its confirmation
  menu = menu_after(game, grace, menu.lists);
  std::string after_file = user_file_of(dll, L"windows.toml");
  for (int i = 0; i < 150 && after_file.find("lamps") != std::string::npos; ++i) {
    frames(game, 1);
    Sleep(10);
    after_file = user_file_of(dll, L"windows.toml");
  }
  const std::uint32_t places_after = grace.desktop().places;
  probe.open(one.me, lamps);
  probe.events(one.me);
  const std::array<float, 8> reset_place = probe.where(lamps);
  check(std::string_view(reset_row).ends_with("reset-windows") && places_after == 0 && after_file.find("lamps") == std::string::npos &&
            std::fabs(reset_place[4] - first_place[4]) <= 1 && std::fabs(reset_place[5] - first_place[5]) <= 1,
        "desktop kept: Reset window positions",
        "the walk %s; %u place(s) after it, the file %s; the window opened at %.0f,%.0f (first at %.0f,%.0f)",
        walk.c_str(), places_after, after_file.find("lamps") == std::string::npos ? "without them" : "STILL WITH",
        reset_place[4], reset_place[5], first_place[4], first_place[5]);
  press(window, VK_F5, kScanF5);
  frames(game, 4);
}

void run_menu_space(const std::wstring& dll) {
  using grace::protocol::Json;
  Game game(false, 1920, 1080);
  const HWND window = game.window();
  cursor_into(window);
  GraceUi grace;
  if (!grace.load(dll)) {
    fatal("graceui.dll did not load, or lacks the test exports");
  }
  const GraceUiApi1* table = start_host(game, grace);
  until_atlas(game, grace);

  // 1. The demo space, for the game's view only: registered, and no server, which only a browser space starts.
  const Connected demo = connect(table, request_for("demo", GRACEUI_VERSION_PACK(0, 1, 0), "The demo space", "notices"));
  const grace::pages::BuiltinSpace& space = grace::pages::builtin_spaces()[1];
  const GraceUiSpaceDesc desc = game_space(space.pages, space.settings);
  const GraceUiStatus registered = table->register_pages(demo.answer.consumer, &desc);
  frames(game, 5);
  const GraceUiTestServer server = grace.server();
  check(registered == GRACEUI_OK && server.running == 0 && server.spaces == 1, "menu space: register",
        "the demo space for the game's view: %s; the server %s, %u space(s)", status_name(registered),
        server.running == 0 ? "not started" : "RUNS", server.spaces);

  // 2. F5 opens the menu on the mod's space, its first page; the menu watches its settings, and its state reaches it.
  g_seen = Seen{};
  press(window, VK_F5, kScanF5);
  GraceUiTestMenu menu = menu_after(game, grace, 0);
  const SpaceEvent watched = wait_kind(game, table, demo.answer.consumer, GRACEUI_EVENT_WATCHED);
  const std::string state_frame =
      R"({"v":1,"t":"state","space":"demo","topic":"settings","rev":3,"body":{"values":{"lantern.brightness":0.5}}})";
  const GraceUiStatus published = table->publish(demo.answer.consumer, state_frame.data(), state_frame.size());
  check(menu.open == 1 && std::strcmp(menu.page, "demo.overview") == 0 && watched.kind == GRACEUI_EVENT_WATCHED &&
            watched.frame.find("\"settings\"") != std::string::npos && published == GRACEUI_OK &&
            g_seen.key_down[VK_F5] + g_seen.key_up[VK_F5] == 0,
        "menu space: opens on the mod's", "F5: page %s, focus %s; the mod polled %s; its settings state %s",
        menu.page, menu.focused, watched.kind == GRACEUI_EVENT_WATCHED ? watched.frame.c_str() : "NO SUB",
        status_name(published));

  // 2b. The page's components (D184): the menu watches their topic while the page is open; the mod's state is drawn.
  const SpaceEvent status_watch = wait_kind(game, table, demo.answer.consumer, GRACEUI_EVENT_WATCHED);
  bool empty_before = grace.menu_shows("Nothing to show.") != 0;
  for (int i = 0; i < 100 && !empty_before; ++i) {  // after a moment alone, for a topic on its way (D437)
    frames(game, 1);
    Sleep(10);
    empty_before = grace.menu_shows("Nothing to show.") != 0;
  }
  const std::string status_frame =
      R"({"v":1,"t":"state","space":"demo","topic":"lantern.status","rev":1,"body":{"tiles":[{"label":"Flame","value":"Low"}],"sentence":"The lantern gutters in the wind."}})";
  const GraceUiStatus status_published = table->publish(demo.answer.consumer, status_frame.data(), status_frame.size());
  bool drawn = false;
  for (int i = 0; i < 100 && !drawn; ++i) {
    menu = menu_after(game, grace, menu.lists);
    drawn = grace.menu_shows("The lantern gutters in the wind.") != 0 && grace.menu_shows("Low") != 0;
  }
  check(status_watch.kind == GRACEUI_EVENT_WATCHED && status_watch.frame.find("\"lantern.status\"") != std::string::npos &&
            empty_before && status_published == GRACEUI_OK && drawn,
        "menu space: its components", "the mod polled %s; before its state the page said it had nothing %s; its state "
        "%s, drawn in game %s",
        status_watch.kind == GRACEUI_EVENT_WATCHED ? status_watch.frame.c_str() : "NO SUB", empty_before ? "yes" : "NO",
        status_name(status_published), drawn ? "yes" : "NO");

  // 3. Page Down to Behaviour, ↓ to Brightness, →: the mod's command, from the value its state gave (0.5, not the
  // default 0.8), reaches it as a view's does; the mod refuses it in words, which show under the row.
  press(window, VK_NEXT, 0x51);
  menu = menu_after(game, grace, menu.lists);
  const std::string behaviour = menu.page;
  press(window, VK_DOWN, 0x50);
  menu = menu_after(game, grace, menu.lists);
  const std::string on_row = menu.focused;
  press(window, VK_RIGHT, 0x4D);
  const SpaceEvent command = wait_kind(game, table, demo.answer.consumer, GRACEUI_EVENT_COMMAND);
  Json cmd;
  if (command.kind == GRACEUI_EVENT_COMMAND) {
    cmd = Json::parse(command.frame);
  }
  const bool command_right = cmd.is_object() && cmd["name"] == "settings.set" &&
                             cmd["args"]["key"] == "lantern.brightness" && cmd["args"]["value"].is_number() &&
                             std::fabs(cmd["args"]["value"].get<double>() - 0.55) < 1e-6 && command.reply != 0;
  const std::uint32_t refusals_before = grace.menu().refusals;
  const std::string refusal =
      R"({"v":1,"t":"result","space":"demo","id":0,"error":"not_now","detail":"Not now: the keeper is trimming the wick."})";
  const GraceUiStatus answered = table->answer(demo.answer.consumer, command.reply, refusal.data(), refusal.size());
  for (int i = 0; i < 100 && grace.menu().refusals == refusals_before; ++i) {
    frames(game, 1);
    Sleep(20);
  }
  menu = menu_after(game, grace, grace.menu().lists);
  const Frame shot = game.frame_and_read(kInputColour, PresentWith::present);
  // → again: from the mod's own 0.5, shown again after the refusal, not from the refused 0.55.
  press(window, VK_RIGHT, 0x4D);
  const SpaceEvent again = wait_kind(game, table, demo.answer.consumer, GRACEUI_EVENT_COMMAND);
  Json retry;
  if (again.kind == GRACEUI_EVENT_COMMAND) {
    retry = Json::parse(again.frame);
  }
  const bool from_its_own = retry.is_object() && retry["args"]["value"].is_number() &&
                            std::fabs(retry["args"]["value"].get<double>() - 0.55) < 1e-6;
  const std::string ok = R"({"v":1,"t":"result","space":"demo","id":0,"ok":true})";
  const GraceUiStatus accepted = table->answer(demo.answer.consumer, again.reply, ok.data(), ok.size());
  const std::string taken =
      R"({"v":1,"t":"state","space":"demo","topic":"settings","rev":4,"body":{"values":{"lantern.brightness":0.55}}})";
  table->publish(demo.answer.consumer, taken.data(), taken.size());
  menu = menu_after(game, grace, grace.menu().lists);
  check(behaviour == "demo.behaviour" && on_row == "setting:lantern.brightness" && command_right &&
            answered == GRACEUI_OK && from_its_own && accepted == GRACEUI_OK &&
            menu.refusals == refusals_before + 1 && std::strcmp(menu.focused, "setting:lantern.brightness") == 0,
        "menu space: a command and its refusal",
        "Page Down: %s; ↓: %s; →: the mod polled %s; its refusal %s, shown under the row (%u refusal(s), focus %s); "
        "→ again: %s, accepted %s",
        behaviour.c_str(), on_row.c_str(), command.frame.c_str(), status_name(answered), menu.refusals - refusals_before,
        menu.focused, again.frame.c_str(), status_name(accepted));
  save_shot(shot, "menu-space-1920x1080.bmp");

  // 3b. A mod a step or two behind (D440): → three times, the mod's state of the first coming before the third; the
  // third steps on from the second, which the row has gone on showing, and once all are answered the mod's own stands.
  std::vector<double> stepped;
  std::vector<std::uint64_t> replies;
  const auto step_on = [&] {
    press(window, VK_RIGHT, 0x4D);
    const SpaceEvent sent = wait_kind(game, table, demo.answer.consumer, GRACEUI_EVENT_COMMAND);
    const Json body = sent.kind == GRACEUI_EVENT_COMMAND ? Json::parse(sent.frame, nullptr, false) : Json();
    stepped.push_back(body.is_object() && body["args"]["value"].is_number() ? body["args"]["value"].get<double>() : -1);
    replies.push_back(sent.reply);
  };
  const auto say = [&](int rev, const char* value) {
    const std::string state = R"({"v":1,"t":"state","space":"demo","topic":"settings","rev":)" + std::to_string(rev) +
                              R"(,"body":{"values":{"lantern.brightness":)" + value + "}}}";
    table->publish(demo.answer.consumer, state.data(), state.size());
    for (int i = 0; i < 15; ++i) {
      frames(game, 1);
      Sleep(10);
    }
  };
  step_on();
  step_on();
  say(5, "0.6");
  step_on();
  for (const std::uint64_t reply : replies) {
    table->answer(demo.answer.consumer, reply, ok.data(), ok.size());
  }
  say(6, "0.55");
  for (int i = 0; i < 300 && grace.menu_shows("0.55") == 0; ++i) {  // the mod's own, once no newer state has come
    frames(game, 1);
    Sleep(10);
  }
  step_on();
  table->answer(demo.answer.consumer, replies.back(), ok.data(), ok.size());
  say(7, "0.55");
  const auto near_to = [&](std::size_t i, double want) {
    return i < stepped.size() && std::fabs(stepped[i] - want) < 1e-6;
  };
  check(near_to(0, 0.6) && near_to(1, 0.65) && near_to(2, 0.7) && near_to(3, 0.6),
        "menu space: a held slider and a mod a step behind (D440)",
        "→ → sent %.2f and %.2f, unanswered; the mod's state of the first; → sent %.2f; all answered, the mod's own 0.55; "
        "→ sent %.2f",
        stepped[0], stepped[1], stepped[2], stepped[3]);

  // 4. A second mod's space for the game's view, registered while the menu is open: a switcher heads the rail, and →
  // on it opens the other space; the menu stops watching the first's settings and watches the second's.
  std::string other_pages = std::string(space.pages);
  const std::string from = "\"space\":\"demo\"";
  const std::size_t at = other_pages.find(from);
  if (at != std::string::npos) {
    other_pages.replace(at, from.size(), "\"space\":\"lantern\"");
  }
  const std::size_t named = other_pages.find("\"Demo space\"");
  if (named != std::string::npos) {
    other_pages.replace(named, 12, "\"The second lantern\"");
  }
  // Its Records category holds only pages of a later increment (0.6), so that GraceUI's links back to it leave the
  // category out, as its own rail does (D173, D245).
  {
    grace::protocol::Json parsed = grace::protocol::Json::parse(other_pages, nullptr, false);
    if (parsed.is_object() && parsed.contains("categories") && parsed.contains("pages")) {
      for (const grace::protocol::Json& category : parsed["categories"]) {
        if (category.value("id", std::string()) != "records") {
          continue;
        }
        for (grace::protocol::Json& page : parsed["pages"]) {
          for (const grace::protocol::Json& id : category["pages"]) {
            if (page.value("id", std::string()) == id.get<std::string>()) {
              page["increment"] = "0.6";
            }
          }
        }
      }
      other_pages = parsed.dump();
    }
  }
  const Connected lantern = connect(table, request_for("lantern"));
  const GraceUiSpaceDesc other = game_space(other_pages, space.settings);
  const GraceUiStatus second = table->register_pages(lantern.answer.consumer, &other);
  frames(game, 3);
  press(window, VK_ESCAPE, kScanEscape);
  for (int i = 0; i < 6; ++i) {
    press(window, VK_UP, 0x48);
  }
  menu = menu_after(game, grace, grace.menu().lists);
  const std::string switcher = menu.focused;
  press(window, VK_RIGHT, 0x4D);
  const SpaceEvent left_demo = wait_kind(game, table, demo.answer.consumer, GRACEUI_EVENT_UNWATCHED);
  const SpaceEvent joined = wait_kind(game, table, lantern.answer.consumer, GRACEUI_EVENT_WATCHED);
  menu = menu_after(game, grace, grace.menu().lists);
  check(second == GRACEUI_OK && switcher == "rail:switcher" && left_demo.kind == GRACEUI_EVENT_UNWATCHED &&
            joined.kind == GRACEUI_EVENT_WATCHED && std::strcmp(menu.focused, "rail:switcher") == 0,
        "menu space: a switcher between two",
        "the second space %s; Esc, ↑: %s; →: the demo mod polled %s, the second %s; focus %s", status_name(second),
        switcher.c_str(), left_demo.kind == GRACEUI_EVENT_UNWATCHED ? left_demo.frame.c_str() : "NO UNSUB",
        joined.kind == GRACEUI_EVENT_WATCHED ? joined.frame.c_str() : "NO SUB", menu.focused);

  // 5. The rail's foot opens GraceUI's own space; its head, the open mod's categories, leads back.
  std::string foot;
  for (int i = 0; i < 12 && foot.rfind("rail:graceui/", 0) != 0; ++i) {
    press(window, VK_DOWN, 0x50);
    menu = menu_after(game, grace, grace.menu().lists);
    foot = menu.focused;
  }
  press(window, VK_RETURN, 0x1C);
  const SpaceEvent left_lantern = wait_kind(game, table, lantern.answer.consumer, GRACEUI_EVENT_UNWATCHED);
  menu = menu_after(game, grace, grace.menu().lists);
  const std::string own_page = menu.page;
  const std::string own_focus = menu.focused;
  const bool lanterns_back = grace.menu_shows("Lanterns") != 0;
  const bool records_back = grace.menu_shows("Records") != 0;
  for (int i = 0; i < 12; ++i) {
    press(window, VK_UP, 0x48);
  }
  menu = menu_after(game, grace, grace.menu().lists);
  const std::string head = menu.focused;
  press(window, VK_RETURN, 0x1C);
  const SpaceEvent back = wait_kind(game, table, lantern.answer.consumer, GRACEUI_EVENT_WATCHED);
  menu = menu_after(game, grace, grace.menu().lists);
  check(foot.rfind("rail:graceui/", 0) == 0 && left_lantern.kind == GRACEUI_EVENT_UNWATCHED &&
            own_page.rfind("graceui.", 0) == 0 && own_focus == "rail:" + own_page &&
            head == "rail:lantern/demo.overview" && back.kind == GRACEUI_EVENT_WATCHED &&
            std::strcmp(menu.page, "demo.overview") == 0 && lanterns_back && !records_back,
        "menu space: GraceUI's at the foot, the mod's at the head",
        "↓ to %s, Enter: page %s, focus %s, the second mod polled %s; the links back show Lanterns %s and Records "
        "(no page in the space's increment) %s; ↑ to %s, Enter: %s, the second mod polled %s",
        foot.c_str(), own_page.c_str(), own_focus.c_str(),
        left_lantern.kind == GRACEUI_EVENT_UNWATCHED ? "its unsub" : "NO UNSUB", lanterns_back ? "yes" : "NO",
        records_back ? "SHOWN" : "not", head.c_str(), menu.page, back.kind == GRACEUI_EVENT_WATCHED ? "its sub" : "NO SUB");

  // 6. F5 closes it: the mod hears the menu stop watching. Both mods go while it is closed, and F5 opens GraceUI's.
  press(window, VK_F5, kScanF5);
  const SpaceEvent closed = wait_kind(game, table, lantern.answer.consumer, GRACEUI_EVENT_UNWATCHED);
  table->disconnect(demo.answer.consumer);
  table->disconnect(lantern.answer.consumer);
  frames(game, 5);
  press(window, VK_F5, kScanF5);
  menu = menu_after(game, grace, grace.menu().lists);
  const GraceUiTestServer after = grace.server();
  check(closed.kind == GRACEUI_EVENT_UNWATCHED && after.spaces == 0 && menu.open == 1 &&
            menu.page == own_page && menu.off == 0 && grace.state().render_off == 0 &&
            g_seen.key_down[VK_F5] + g_seen.key_up[VK_F5] + g_seen.key_down[VK_ESCAPE] + g_seen.key_up[VK_ESCAPE] == 0,
        "menu space: the mods go",
        "F5 closed it: the mod polled %s; both disconnected (%u space(s) left); F5 opened %s; no fault; F5's and "
        "Esc's messages reaching the game: %d",
        closed.kind == GRACEUI_EVENT_UNWATCHED ? "its unsub" : "NO UNSUB", after.spaces, menu.page,
        g_seen.key_down[VK_F5] + g_seen.key_up[VK_F5] + g_seen.key_down[VK_ESCAPE] + g_seen.key_up[VK_ESCAPE]);
  grace.print_log();
}

// ---- A flow in game (D278), end to end in graceui.dll under Wine: the demo's setup flow, outside the rail. The mod's
// flow state says start, and the menu's opening lands on the flow; Next sends the flow's command with its step, which
// the mod answers and moves; Done, answered, opens the flow's next page; Set up again, refused, shows its words under
// the header and opens nothing, and answered opens the flow; and the landing is once a session.

void run_menu_flow(const std::wstring& dll) {
  using grace::protocol::Json;
  Game game(false, 1920, 1080);
  const HWND window = game.window();
  cursor_into(window);
  GraceUi grace;
  if (!grace.load(dll)) {
    fatal("graceui.dll did not load, or lacks the test exports");
  }
  const GraceUiApi1* table = start_host(game, grace);
  until_atlas(game, grace);
  const Connected demo = connect(table, request_for("demo", GRACEUI_VERSION_PACK(0, 1, 0), "The demo space", "notices"));
  const grace::pages::BuiltinSpace& space = grace::pages::builtin_spaces()[1];
  const GraceUiSpaceDesc desc = game_space(space.pages, space.settings);
  const GraceUiStatus registered = table->register_pages(demo.answer.consumer, &desc);
  frames(game, 5);
  std::uint64_t rev = 0;
  const auto state = [&](const std::string& body) {  // the flow's state, as the mod publishes it
    const std::string frame = R"({"v":1,"t":"state","space":"demo","topic":"lantern.setup","rev":)" +
                              std::to_string(++rev) + R"(,"body":)" + body + "}";
    return table->publish(demo.answer.consumer, frame.data(), frame.size());
  };
  const auto until = [&](auto&& done) {  // frames until the menu shows what `done` asks, at most 3 s
    for (int i = 0; i < 150 && !done(grace.menu()); ++i) {
      frames(game, 1);
      Sleep(20);
    }
    return menu_after(game, grace, grace.menu().lists);
  };
  const auto command = [&]() {  // the mod's next command, parsed, with its reply handle
    const SpaceEvent event = wait_kind(game, table, demo.answer.consumer, GRACEUI_EVENT_COMMAND);
    Json cmd = event.kind == GRACEUI_EVENT_COMMAND ? Json::parse(event.frame) : Json();
    return std::pair<Json, std::uint64_t>{cmd, event.reply};
  };
  const std::string ok = R"({"v":1,"t":"result","space":"demo","id":0,"ok":true})";

  // 1. F5 opens the menu on the mod's first page, which watches the flow's state with it; the state says start, and the
  // opening lands on the flow's first step, Next focused.
  press(window, VK_F5, kScanF5);
  GraceUiTestMenu menu = menu_after(game, grace, 0);
  const std::string opened_on = menu.page;
  bool watching = false;
  for (int i = 0; i < 6 && !watching; ++i) {
    const SpaceEvent w = wait_kind(game, table, demo.answer.consumer, GRACEUI_EVENT_WATCHED);
    if (w.kind != GRACEUI_EVENT_WATCHED) {
      break;
    }
    watching = w.frame.find("\"lantern.setup\"") != std::string::npos;
  }
  const GraceUiStatus asked = state(R"({"step":"welcome","done":[],"start":true})");
  menu = until([](const GraceUiTestMenu& m) { return std::strcmp(m.page, "demo.setup") == 0; });
  check(registered == GRACEUI_OK && opened_on == "demo.overview" && watching && asked == GRACEUI_OK &&
            std::strcmp(menu.page, "demo.setup") == 0 && std::strcmp(menu.focused, "flow:next") == 0,
        "menu flow: lands at the opening", "F5 opened %s; the flow's state %s, published %s; then %s, focus %s",
        opened_on.c_str(), watching ? "watched" : "NOT WATCHED", status_name(asked), menu.page, menu.focused);

  // 2. Enter on Next: the flow's command with its step; the mod answers and publishes the next step, whose first
  // control takes focus.
  press(window, VK_RETURN, 0x1C);
  const auto [next, next_reply] = command();
  const bool sent_next = next.is_object() && next["name"] == "setup.step" && next["args"]["step"] == "welcome" &&
                         next["args"]["go"] == "next";
  const GraceUiStatus next_answered = table->answer(demo.answer.consumer, next_reply, ok.data(), ok.size());
  const GraceUiStatus moved = state(R"({"step":"flame","done":["welcome"],"start":true})");
  menu = until([](const GraceUiTestMenu& m) { return std::strcmp(m.focused, "shortcut:lantern.colour") == 0; });
  float back[8] = {};
  const bool back_drawn = grace.get_menu_bounds("flow:back", back) != 0;  // the button, not the hints' "Esc  Back"
  check(sent_next && next_answered == GRACEUI_OK && moved == GRACEUI_OK && std::strcmp(menu.page, "demo.setup") == 0 &&
            std::strcmp(menu.focused, "shortcut:lantern.colour") == 0 && back_drawn,
        "menu flow: Next", "Enter: the mod polled %s, answered %s; its next step %s: page %s, focus %s",
        next.is_object() ? next.dump().c_str() : "NO COMMAND", status_name(next_answered), status_name(moved),
        menu.page, menu.focused);

  // 2b. A section of the step comes and goes with what its topic has (1.37, D443), its two pickers on one row (D444);
  // nothing of it before, and the step's buttons stay under it.
  std::uint64_t oils_rev = 0;
  const auto oils = [&](const char* stock) {
    const std::string frame = R"({"v":1,"t":"state","space":"demo","topic":"lantern.oils","rev":)" +
                              std::to_string(++oils_rev) +
                              R"(,"body":{"choices":[{"value":"rapeseed","label":"Rapeseed oil"}],"stock":)" + stock + "}}";
    return table->publish(demo.answer.consumer, frame.data(), frame.size());
  };
  const auto shown_within = [&](bool wanted) {
    for (int i = 0; i < 150 && (grace.menu_shows("Its oil") != 0) != wanted; ++i) {
      frames(game, 1);
      Sleep(20);
    }
    return grace.menu_shows("Its oil") != 0;
  };
  const bool silent = grace.menu_shows("Its oil") == 0;
  const GraceUiStatus stocked = oils(R"({"word":"Low","tone":"ember"})");
  const bool came = shown_within(true);
  frames(game, 5);
  float kind_at[8] = {};
  float grade_at[8] = {};
  float back_at[8] = {};
  const bool both = grace.get_menu_bounds("shortcut:lantern.oil_kind", kind_at) != 0 &&
                    grace.get_menu_bounds("shortcut:lantern.oil_grade", grade_at) != 0 &&
                    grace.get_menu_bounds("flow:back", back_at) != 0;
  const std::string kept_focus = grace.menu().focused;
  const GraceUiStatus emptied = oils("null");
  const bool went = !shown_within(false);
  check(silent && stocked == GRACEUI_OK && came && both && kind_at[1] == grade_at[1] && grade_at[0] > kind_at[0] &&
            back_at[1] > grade_at[1] && kept_focus == "shortcut:lantern.colour" && emptied == GRACEUI_OK && went &&
            std::strcmp(grace.menu().focused, "shortcut:lantern.colour") == 0,
        "menu flow: a section of a step while there is something for it (D443, D444)",
        "before: %s; published %s: %s, its pickers at %.0f,%.0f and %.0f,%.0f, Back at %.0f; focus %s; with none: %s",
        silent ? "nothing said" : "SHOWN", status_name(stocked), came ? "there" : "NOT THERE", kind_at[0], kind_at[1],
        grade_at[0], grade_at[1], back_at[1], kept_focus.c_str(), went ? "gone" : "STILL THERE");

  // 3. The last step: Done, by the flow's own label; answered, the flow's then (Overview).
  const GraceUiStatus last = state(R"({"step":"ready","done":["welcome","flame"],"start":true})");
  menu = until([](const GraceUiTestMenu& m) { return std::strcmp(m.focused, "flow:done") == 0; });
  const bool labelled = grace.menu_shows("Light it") != 0;
  press(window, VK_RETURN, 0x1C);
  const auto [done, done_reply] = command();
  const bool sent_done = done.is_object() && done["args"]["step"] == "ready" && done["args"]["go"] == "done";
  const GraceUiStatus done_answered = table->answer(demo.answer.consumer, done_reply, ok.data(), ok.size());
  menu = until([](const GraceUiTestMenu& m) { return std::strcmp(m.page, "demo.overview") == 0; });
  check(last == GRACEUI_OK && labelled && sent_done && done_answered == GRACEUI_OK &&
            std::strcmp(menu.page, "demo.overview") == 0,
        "menu flow: Done opens its next page", "the last step %s (Light it %s); Enter: %s, answered %s; then %s",
        status_name(last), labelled ? "shown" : "NOT SHOWN", done.is_object() ? done.dump().c_str() : "NO COMMAND",
        status_name(done_answered), menu.page);

  // 4. Set up again, the header's action: refused, its words under the header and nothing opens; answered, the flow.
  for (int i = 0; i < 10 && std::strcmp(grace.menu().focused, "action:setup") != 0; ++i) {
    press(window, VK_UP, 0x48);
    menu = menu_after(game, grace, grace.menu().lists);
  }
  const std::string on_action = grace.menu().focused;
  const std::uint32_t refusals_before = grace.menu().refusals;
  press(window, VK_RETURN, 0x1C);
  const auto [restart, restart_reply] = command();
  const std::string refusal =
      R"({"v":1,"t":"result","space":"demo","id":0,"error":"not_now","detail":"The lantern is lit already."})";
  const GraceUiStatus refused = table->answer(demo.answer.consumer, restart_reply, refusal.data(), refusal.size());
  menu = until([&](const GraceUiTestMenu& m) { return m.refusals > refusals_before; });
  const bool words_shown = grace.menu_shows("The lantern is lit already.") != 0;
  const std::string after_refusal = menu.page;
  press(window, VK_RETURN, 0x1C);
  const auto [again, again_reply] = command();
  const GraceUiStatus again_answered = table->answer(demo.answer.consumer, again_reply, ok.data(), ok.size());
  menu = until([](const GraceUiTestMenu& m) { return std::strcmp(m.page, "demo.setup") == 0; });
  check(on_action == "action:setup" && restart.is_object() && restart["name"] == "setup.restart" &&
            refused == GRACEUI_OK && words_shown && after_refusal == "demo.overview" && again.is_object() &&
            again_answered == GRACEUI_OK && std::strcmp(menu.page, "demo.setup") == 0,
        "menu flow: Set up again", "focus %s; Enter: %s, refused (%s, %s), still %s; again: answered %s, then %s",
        on_action.c_str(), restart.is_object() ? restart.dump().c_str() : "NO COMMAND", status_name(refused),
        words_shown ? "its words shown" : "NO WORDS", after_refusal.c_str(), status_name(again_answered), menu.page);

  // 5. Once a session: the player goes to Overview by the rail and closes the menu; opened again, though the state
  // still says start, it opens where it was left.
  press(window, VK_ESCAPE, kScanEscape);  // to the rail: the flow's category's row
  menu = menu_after(game, grace, grace.menu().lists);
  const std::string rail_row = menu.focused;
  press(window, VK_DOWN, 0x50);
  menu = menu_after(game, grace, grace.menu().lists);
  press(window, VK_RETURN, 0x1C);
  menu = until([](const GraceUiTestMenu& m) { return std::strcmp(m.page, "demo.overview") == 0; });
  const std::string left_for = menu.page;
  press(window, VK_F5, kScanF5);
  for (int i = 0; i < 50 && grace.menu().open != 0; ++i) {
    frames(game, 1);
    Sleep(20);
  }
  faded_out(game, grace);
  press(window, VK_F5, kScanF5);
  menu = menu_after(game, grace, grace.menu().lists);
  state(R"({"step":"welcome","done":[],"start":true})");
  for (int i = 0; i < 30; ++i) {
    frames(game, 1);
    Sleep(20);
  }
  menu = menu_after(game, grace, grace.menu().lists);
  check(rail_row == "rail:lanterns" && left_for == "demo.overview" && menu.open == 1 &&
            std::strcmp(menu.page, "demo.overview") == 0,
        "menu flow: lands once a session", "Esc: %s; Overview by the rail: %s; F5 twice: %s, the state asking still",
        rail_row.c_str(), left_for.c_str(), menu.page);
  press(window, VK_F5, kScanF5);
  frames(game, 5);
}

// ---- The in-game spikes' tools (D175): grace-spike.dll, the observer EldenNet's launcher loads in a spike run, and
// grace-standin.dll, a stand-in for another overlay that patches Present's vtable slot with its own code. "spike" loads
// both before GraceUI (the stand-in's patch first, so GraceUI hooks the stand-in's Present), opens the typing test with
// F9 and types into it; "spike-after" loads both once GraceUI's hooks are in. Each reads back the report the observer
// wrote: its header, its state lines and the typing test's line.

std::string read_text(const std::wstring& path) {
  std::string text;
  const HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                                  OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (file == INVALID_HANDLE_VALUE) {
    return text;
  }
  char buffer[4096];
  DWORD got = 0;
  while (ReadFile(file, buffer, sizeof buffer, &got, nullptr) && got > 0) {
    text.append(buffer, got);
  }
  CloseHandle(file);
  return text;
}

std::vector<grace::protocol::Json> read_report(const std::wstring& path) {
  std::vector<grace::protocol::Json> lines;
  const std::string text = read_text(path);
  std::size_t start = 0;
  for (std::size_t end = text.find('\n'); end != std::string::npos; end = text.find('\n', start)) {
    const grace::protocol::Json line = grace::protocol::Json::parse(text.substr(start, end - start), nullptr, false);
    if (!line.is_discarded()) {
      lines.push_back(line);
    }
    start = end + 1;
  }
  return lines;
}

std::vector<grace::protocol::Json> lines_of(const std::vector<grace::protocol::Json>& lines, const char* kind) {
  std::vector<grace::protocol::Json> out;
  for (const grace::protocol::Json& line : lines) {
    if (line.value("k", std::string()) == kind) {
      out.push_back(line);
    }
  }
  return out;
}

using StandInPatched = LONG (*)();

// Loads the stand-in and the observer from the harness's folder, and waits (presenting) until the stand-in has patched
// Present's slot, at most 5 s.
bool load_spike_tools(Game& game) {
  const HMODULE standin = LoadLibraryW((folder_of_this_program() + GRACE_STANDIN_FILE).c_str());
  const HMODULE spike = LoadLibraryW((folder_of_this_program() + L"grace-spike.dll").c_str());
  const FARPROC found = standin != nullptr ? GetProcAddress(standin, "GraceStandIn_Patched") : nullptr;
  if (spike == nullptr || found == nullptr) {
    return false;
  }
  // SAFETY: standin.c gives the export of that name this type.
  const auto patched = reinterpret_cast<StandInPatched>(reinterpret_cast<void (*)(void)>(found));
  for (int i = 0; i < 250 && patched() == 0; ++i) {
    game.frame(kInputColour, PresentWith::present);
    Sleep(20);
  }
  return patched() == 1;
}

// A fault of the harness's own (D231): a continuable access violation with a mark, which the harness's handler, last in
// the process's list, resumes once the observer's, first, has recorded it.
constexpr ULONG_PTR kHarnessFault = 0x6772616365;

LONG CALLBACK resume_harness_fault(EXCEPTION_POINTERS* pointers) {
  const EXCEPTION_RECORD& record = *pointers->ExceptionRecord;
  return record.ExceptionCode == EXCEPTION_ACCESS_VIOLATION && record.NumberParameters == 3 &&
                 record.ExceptionInformation[2] == kHarnessFault
             ? EXCEPTION_CONTINUE_EXECUTION
             : EXCEPTION_CONTINUE_SEARCH;
}

// Never inlined, so that both of its faults come from one site (an unrolled loop would make two).
#if defined(_MSC_VER)
__declspec(noinline)
#else
__attribute__((noinline))
#endif
void raise_harness_fault() {
  const ULONG_PTR arguments[3] = {0, 0, kHarnessFault};  // a read of the null page, and the harness's mark
  RaiseException(EXCEPTION_ACCESS_VIOLATION, 0, 3, arguments);
}

std::string lower_text(std::string text) {
  for (char& c : text) {
    c = c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
  }
  return text;
}

// ---- D235's breach in the spike observer's report: a child process with GraceUI and the observer raises a probe's
// breach for real; the observer's recorder, first in the list, writes the fault with the guard's record, and GraceUI's
// own handler ends the process. The parent reads what the child left.
std::wstring heap_guard_spike_folder() { return folder_of_this_program() + L"spike-guard\\s4-1"; }

void run_heap_guard_spike(const std::wstring& dll) {
  using grace::protocol::Json;
  const std::wstring folder = heap_guard_spike_folder();
  const std::wstring path = folder + L"\\" + GRACE_SPIKE_FILE;
  SetEnvironmentVariableW(GRACE_SPIKE_DIR_VARIABLE, folder.c_str());
  SetEnvironmentVariableW(L"GRACE_SPIKE_STATE_MS", L"300");
  Game game(false);
  GraceUi grace;
  if (!grace.load(dll)) {
    fatal("graceui.dll did not load, or lacks the test exports");
  }
  start_host(game, grace);
  until_atlas(game, grace);
  if (!load_spike_tools(game)) {
    fatal("grace-spike.dll or the stand-in did not load");
  }
  for (int i = 0; i < 600 && lines_of(read_report(path), "state").size() < 2; ++i) {
    frames(game, 1);
    Sleep(20);
  }
  grace.heap_guard_probe(2, 1);  // never returns
  std::printf("FAIL heap guard: a raised breach returned\n");
  std::fflush(stdout);
  ExitProcess(3);
}

void run_heap_guard_observer(const std::wstring& dll) {
  using grace::protocol::Json;
  const std::wstring parent = folder_of_this_program() + L"spike-guard";
  const std::wstring folder = heap_guard_spike_folder();
  CreateDirectoryW(parent.c_str(), nullptr);
  DeleteFileW((folder + L"\\" + GRACE_SPIKE_FILE).c_str());
  DeleteFileW((folder + L"\\" + GRACE_SPIKE_LOG_FILE).c_str());
  DeleteFileW((folder + L"\\" + GRACE_SPIKE_FAULT_FILE).c_str());
  std::fflush(stdout);
  const auto status = static_cast<DWORD>(run_child(dll, L"heap-guard-spike", this_program()));
  const std::vector<Json> report = read_report(folder + L"\\" + GRACE_SPIKE_FILE);
  const std::vector<Json> faults = lines_of(report, "fault");
  const std::vector<Json> states = lines_of(report, "state");
  const Json fault = faults.empty() ? Json::object() : faults.back();
  const Json guard = fault.contains("heap_guard") ? fault["heap_guard"] : Json::object();
  bool made_ours = false;
  if (guard.contains("made_at") && guard["made_at"].is_array() && !guard["made_at"].empty() &&
      guard["made_at"][0].is_string()) {
    made_ours = guard["made_at"][0].get<std::string>().rfind("graceui+", 0) == 0;
  }
  bool counted = false;
  if (!states.empty() && states.back().contains("heap") && states.back()["heap"].is_array() &&
      states.back()["heap"].size() == 6) {
    counted = states.back()["heap"][0].get<std::uint64_t>() > 0 && states.back().value("heap_breach", "") == "none";
  }
  const std::string text = lower_text(read_text(folder + L"\\" + GRACE_SPIKE_FAULT_FILE));
  const bool ended = status == GRACEUI_TEST_HEAP_GUARD_BREACH || status == 0xC0000602u;  // Wine's fail-fast
  check(ended && fault.value("code", std::uint64_t{0}) == GRACEUI_TEST_HEAP_GUARD_BREACH &&
            guard.value("breach", std::string()) == "past_end" && guard.value("size", std::uint64_t{0}) == 24 &&
            made_ours && counted && text.find("heap guard: a block written past its end, 24 bytes") != std::string::npos &&
            text.find("made at graceui.dll+0x") != std::string::npos,
        "heap guard: a breach in the spike observer's report",
        "the process ended with %#lx; its fault line: %s; the state lines %s the guard's counts; the text file %s",
        static_cast<unsigned long>(status), fault.dump().c_str(), counted ? "carry" : "DO NOT CARRY",
        text.find("made at graceui.dll+0x") != std::string::npos ? "names the maker in graceui.dll"
                                                                  : "DOES NOT NAME THE MAKER");
}

void run_spike(const std::wstring& dll, bool tools_first) {
  using grace::protocol::Json;
  const std::wstring parent = folder_of_this_program() + (tools_first ? L"spike-first" : L"spike-after");
  const std::wstring folder = parent + L"\\s4-1";
  const std::wstring path = folder + L"\\" + GRACE_SPIKE_FILE;
  const std::wstring log_path = folder + L"\\" + GRACE_SPIKE_LOG_FILE;
  const std::wstring fault_path = folder + L"\\" + GRACE_SPIKE_FAULT_FILE;
  CreateDirectoryW(parent.c_str(), nullptr);
  DeleteFileW(path.c_str());
  DeleteFileW(log_path.c_str());
  DeleteFileW(fault_path.c_str());
  SetEnvironmentVariableW(GRACE_SPIKE_DIR_VARIABLE, folder.c_str());
  SetEnvironmentVariableW(L"GRACE_SPIKE_TYPING_MS", L"3000");
  SetEnvironmentVariableW(L"GRACE_SPIKE_STATE_MS", L"300");
  Game game(false);
  const HWND window = game.window();
  cursor_into(window);
  bool loaded = tools_first ? load_spike_tools(game) : true;
  GraceUi grace;
  if (!grace.load(dll)) {
    fatal("graceui.dll did not load, or lacks the test exports");
  }
  start_host(game, grace);
  until_atlas(game, grace);
  if (!tools_first) {
    loaded = load_spike_tools(game);
  }
  std::vector<Json> report;
  // Three state lines, and on a slow machine (a software renderer at a frame or two a second) until one of them shows a
  // frame GraceUI drew: the check below still asks for it, this only waits for it, at most 600 frames.
  const auto drawn_yet = [&] {
    const std::vector<Json> states = lines_of(report, "state");
    return !states.empty() && states.back().value("frames_drawn", std::uint64_t{0}) > 0 &&
           states.back().value("frame_step", std::uint64_t{0}) == 11;
  };
  for (int i = 0; i < 600 && (lines_of(report, "typing_ready").empty() || lines_of(report, "state").size() < 3 ||
                              !drawn_yet());
       ++i) {
    frames(game, 1);
    Sleep(20);
    report = read_report(path);
  }

  // 1. The header: the run's word from its folder, the GraceUI found by name without loading it, and nothing else's.
  const std::vector<Json> headers = lines_of(report, "header");
  const Json header = headers.empty() ? Json::object() : headers.front();
  const Json version = Json::array({GRACE_BUILD_MAJOR, GRACE_BUILD_MINOR, GRACE_BUILD_PATCH});
  check(loaded && headers.size() == 1 && header["report"] == "graceui_spike" && header["schema"] == 1 &&
            header["spike"] == "s4" && header["graceui"] == version && header["build"] == "test" &&
            header["found"] == "by_name" && header["connect"] == "ok" && header["eldennet_at_find"] == "absent" &&
            header["steam_overlay"] == "absent",
        "spike: the report's header",
        "the stand-in and the observer %s, %s GraceUI; the header: %s", loaded ? "loaded" : "NOT LOADED",
        tools_first ? "before" : "after", header.dump().c_str());

  // 2. Both overlays draw: the stand-in's Present counts frames, and GraceUI draws them, whichever came first.
  const std::vector<Json> states = lines_of(report, "state");
  const Json first = states.empty() ? Json::object() : states.front();
  const Json last = states.empty() ? Json::object() : states.back();
  const auto number = [](const Json& line, const char* key) { return line.value(key, std::uint64_t{0}); };
  check(states.size() >= 3 && last["standin"] == "patched" &&
            number(last, "standin_presents") > number(first, "standin_presents") &&
            number(last, "frames_drawn") > 0 && number(last, "install_runs") == 1 && number(last, "init_step") == 7 &&
            number(last, "frame_step") == 11 && number(last, "hooks") >= 6 &&
            last["host"] == "hooked" && last["prologue"] != "unknown" && number(last, "lists_refused") == 0,
        "spike: both overlays draw",
        "%zu state lines; the stand-in %s, its Present called %llu times between the first and the last; GraceUI "
        "%s with %llu hooks from %llu install run(s) (its init at step %llu), %llu frames drawn, Present's prologue %s",
        states.size(), last.value("standin", std::string("?")).c_str(),
        static_cast<unsigned long long>(number(last, "standin_presents") - number(first, "standin_presents")),
        last.value("host", std::string("?")).c_str(), static_cast<unsigned long long>(number(last, "hooks")),
        static_cast<unsigned long long>(number(last, "install_runs")),
        static_cast<unsigned long long>(number(last, "init_step")),
        static_cast<unsigned long long>(number(last, "frames_drawn")),
        last.value("prologue", std::string("?")).c_str());

  // 2b. How far GraceUI's first frames got, and GraceUI's own log (D230): the step only grows, to 11, with a state line
  // at its changes; the log is copied beside the report, numbered in order, and never into it.
  bool rising = true;
  std::uint64_t step = 0;
  std::size_t step_lines = 0;
  for (const Json& state : states) {
    const std::uint64_t now = number(state, "frame_step");
    rising = rising && now >= step;
    step_lines += now != step ? 1 : 0;
    step = now;
  }
  const std::string log = read_text(log_path);
  const std::string report_text = read_text(path);
  const bool queue_logged = log.find("present queue found") != std::string::npos;
  const bool header_line = log.rfind("# GraceUI's own log", 0) == 0;
  bool numbered = true;
  std::uint64_t expected = 0;
  for (std::size_t at = log.find(" n="); at != std::string::npos; at = log.find(" n=", at + 3)) {
    numbered = numbered && std::strtoull(log.c_str() + at + 3, nullptr, 10) == expected;
    ++expected;
  }
  // With the tools after GraceUI, the observer may first look once its first frames are done: one change, 0 to 11.
  check(rising && step == 11 && step_lines >= (tools_first ? 2u : 1u) && header_line && queue_logged && numbered && expected >= 3 &&
            report_text.find("present queue found") == std::string::npos,
        "spike: the first frames' step and GraceUI's log beside the report",
        "the step %s to %llu over %zu change(s); the log file %s, %llu line(s) %s, %s the queue's line; the report %s",
        rising ? "rose" : "DID NOT ONLY RISE", static_cast<unsigned long long>(step), step_lines,
        header_line ? "headed" : "NOT HEADED", static_cast<unsigned long long>(expected),
        numbered ? "numbered in order" : "NOT IN ORDER", queue_logged ? "with" : "WITHOUT",
        report_text.find("present queue found") == std::string::npos ? "holds none of it" : "HOLDS LOG TEXT");

  // 2c. The fault recorder (D231): a fault raised twice from one site is written once, recorded and never handled
  // (the harness's own handler resumes it), with the faulting thread's frames as fixed words in the report and as
  // modules' file names beside it.
  PVOID resume = AddVectoredExceptionHandler(0, &resume_harness_fault);
  for (int i = 0; i < 2; ++i) {
    raise_harness_fault();
  }
  if (resume != nullptr) {
    RemoveVectoredExceptionHandler(resume);
  }
  const std::vector<Json> faults = lines_of(read_report(path), "fault");
  const Json fault = faults.empty() ? Json::object() : faults.front();
  bool system_first = false;
  bool harness_frame = false;
  if (fault.contains("at") && fault["at"].is_array() && !fault["at"].empty() && fault["at"][0].is_string()) {
    const std::string first_at = fault["at"][0].get<std::string>();
    system_first = first_at.rfind("kernel+", 0) == 0 || first_at.rfind("ntdll+", 0) == 0;
    for (const Json& at : fault["at"]) {
      harness_frame = harness_frame || (at.is_string() && at.get<std::string>().rfind("game+", 0) == 0);
    }
  }
  const std::string fault_text = lower_text(read_text(fault_path));
  check(faults.size() == 1 && fault.value("code", std::uint64_t{0}) == EXCEPTION_ACCESS_VIOLATION &&
            fault.value("access", std::string()) == "read" && fault.value("null_target", std::uint64_t{9}) == 1 &&
            system_first && harness_frame && fault_text.rfind("# faults seen", 0) == 0 &&
            fault_text.find("grace-harness.exe+0x") != std::string::npos &&
            fault_text.find("kernelbase.dll+0x") != std::string::npos,
        "spike: the fault recorder",
        "%zu fault line(s) for two faults from one site; the first: %s; the text file %s the harness's and KernelBase's "
        "frames",
        faults.size(), fault.dump().c_str(),
        fault_text.find("grace-harness.exe+0x") != std::string::npos ? "names" : "DOES NOT NAME");

  // 3. The typing test (with the tools first): F9 opens it, letters go to it and none reaches the game, the mouse stays
  // the game's (as EldenNet's chat box leaves it, its O113), and it gives the controls back when its time is up.
  if (tools_first) {
    press(window, VK_F9, 0x43);
    GraceUiTestInput input = grace.input();
    for (int i = 0; i < 150 && input.holder_kind != GRACEUI_TEST_KIND_PANEL; ++i) {
      frames(game, 1);
      Sleep(20);
      input = grace.input();
    }
    const bool held = input.holder_kind == GRACEUI_TEST_KIND_PANEL;
    g_seen = Seen{};
    for (const char letter : {'w', 'a', 's', 'd', 'x'}) {
      const UINT vk = static_cast<UINT>(letter - 'a' + 'A');
      post_key(window, vk, 0, true, false);
      PostMessageW(window, WM_CHAR, static_cast<WPARAM>(letter), 1);
      post_key(window, vk, 0, false, false);
      frames(game, 2);
    }
    const int mouse_before = g_seen.mouse;
    inject_mouse(30, 10, MOUSEEVENTF_MOVE);
    settle();
    frames(game, 2);
    const bool mouse_to_game = g_seen.mouse > mouse_before;
    std::vector<Json> typed;
    for (int i = 0; i < 300 && typed.empty(); ++i) {
      frames(game, 1);
      Sleep(20);
      typed = lines_of(read_report(path), "typing");
    }
    const Json typing = typed.empty() ? Json::object() : typed.front();
    const Json passed = typing.value("passed", Json::array());
    const bool none_passed = passed.size() == 5 && passed[0] == 0 && passed[2] == 0 && passed[3] == 0 && passed[4] == 0;
    // From 0.2.1 (D176) its own panel receives the holder's events: every character GraceUI's Dear ImGui counted, the
    // keys, the pointer, and its end as GraceUI recorded it; and its own Dear ImGui takes every character feed gave it.
    const Json received = typing.value("received", Json::array());
    const bool panel_received = received.size() == 4 && received[0] == typing["chars"] && received[1] >= 10 &&
                                received[2] == 0 && typing["end_event"] == "released" &&
                                number(typing, "dropped") == 0 && typing["imgui_chars"] == received[0];
    check(held && typed.size() == 1 && typing["end"] == "released" && number(typing, "held_ms") >= 3000 &&
              number(typing, "chars") >= 5 && none_passed && panel_received && g_seen.chars == 0 && mouse_to_game &&
              grace.input().holder_kind == 0,
          "spike: the typing test",
          "F9: the observer's panel %s the keyboard and the pad; its line: %s; characters reaching the game: %d; the "
          "mouse %s; the holder after: %u",
          held ? "took" : "DID NOT TAKE", typing.dump().c_str(), g_seen.chars,
          mouse_to_game ? "the game's" : "NOT THE GAME'S", grace.input().holder_kind);

    // 4. The window test (G46): F8 opens the observer's window in GraceUI's desktop, in front. Its button pressed, its
    // title bar dragged, its corner dragged, then Escape: its line counts each, says why it closed, and finds that it
    // stayed inside GraceUI's area and that nothing reached the game while it was open.
    RECT client{};
    GetClientRect(window, &client);
    const float to_x = client.right > 0 ? static_cast<float>(client.right) / static_cast<float>(game.width()) : 1.0f;
    const float to_y = client.bottom > 0 ? static_cast<float>(client.bottom) / static_cast<float>(game.height()) : 1.0f;
    const auto mouse = [&](UINT message, float x, float y, WPARAM wparam = 0) {
      post_mouse(window, message, x * to_x, y * to_y, wparam);
      frames(game, 2);
      Sleep(80);  // the observer draws its window about 30 times a second, on its own thread
    };
    const auto drag = [&](float x, float y, float dx, float dy) {
      mouse(WM_MOUSEMOVE, x, y);
      mouse(WM_LBUTTONDOWN, x, y, MK_LBUTTON);
      mouse(WM_MOUSEMOVE, x + dx, y + dy, MK_LBUTTON);
      mouse(WM_LBUTTONUP, x + dx, y + dy);
    };
    const std::vector<Json> ready = lines_of(read_report(path), "window_ready");
    press(window, VK_F8, 0x42);
    GraceUiTestDesktop desk = grace.desktop();
    for (int i = 0; i < 150 && desk.open == 0; ++i) {
      frames(game, 1);
      Sleep(20);
      desk = grace.desktop();
    }
    std::array<float, 8> at{};
    grace.get_window(desk.front, at.data());
    const float bx = at[4] + GRACE_SPIKE_WINDOW_BUTTON_X;
    const float by = at[5] + GRACE_SPIKE_WINDOW_BUTTON_Y;
    mouse(WM_MOUSEMOVE, bx, by);
    mouse(WM_LBUTTONDOWN, bx, by, MK_LBUTTON);
    mouse(WM_LBUTTONUP, bx, by);
    drag(at[0] + 60, at[1] + 10, 40, 20);
    std::array<float, 8> moved{};
    grace.get_window(desk.front, moved.data());
    drag(moved[0] + moved[2] - 6, moved[1] + moved[3] - 6, 30, 20);
    press(window, VK_ESCAPE, 0x01);
    std::vector<Json> windowed;
    for (int i = 0; i < 300 && windowed.empty(); ++i) {
      frames(game, 1);
      Sleep(20);
      windowed = lines_of(read_report(path), "window");
    }
    press(window, VK_F5, kScanF5);  // the menu, left open behind the window, closed
    frames(game, 4);
    const Json line = windowed.empty() ? Json::object() : windowed.front();
    const Json ready_line = ready.empty() ? Json::object() : ready.front();
    const Json window_passed = line.value("passed", Json::array());
    const Json window_got = line.value("received", Json::array());
    const Json size = line.value("size", Json::array());
    const bool nothing_passed = window_passed.size() == 5 && window_passed[0] == 0 && window_passed[2] == 0 &&
                                window_passed[3] == 0 && window_passed[4] == 0;
    check(header["windows"] == "yes" && ready_line["hotkey"] == "bound" && ready_line["window"] == "made" &&
              desk.open == 1 && windowed.size() == 1 && line["end"] == "escape" && number(line, "moves") >= 1 &&
              number(line, "resizes") >= 1 && number(line, "clicks") == 1 && window_got.size() == 3 &&
              window_got[0] >= 1 && number(line, "outside") == 0 && nothing_passed && size.size() == 2 &&
              size[0] >= GRACE_SPIKE_WINDOW_WIDTH + 20 && line["layout"] == "full" && number(line, "places") >= 1 &&
              grace.desktop().open == 0 && grace.menu().open == 0,
          "spike: the window test",
          "the header's windows %s, ready %s; F8: %u window(s) open, at %.0f,%.0f %.0fx%.0f; its line: %s",
          header.value("windows", std::string("?")).c_str(), ready_line.dump().c_str(), desk.open, at[0], at[1],
          at[2], at[3], line.dump().c_str());
  }
  grace.print_log();
}

// ---- A holder's events (D176): a mod that holds input with GRACEUI_INPUT_EVENTS gets what the player does through
// poll: keys with their modifiers and repeats, characters (a surrogate pair joined, WM_UNICHAR's, an IME's result), the
// pointer in its panel's pixels, a pad's buttons while it takes the pad, and the end of its holder with the reason, last
// and once. A mod that asked without the flag, a request of ABI 1.0's size, and a poll of ABI 1.0's event size get none
// of them; a mod that does not hold input gets none; set_caret places the IME's windows at the holder's caret alone.

constexpr std::size_t kHolderEventsKept = 256;  // a holder's events waiting at most (graceui.h)

// At ABI 1.1's event size unless a step names another: a holder's events, without 1.2's display event (D180).
std::vector<GraceUiEvent> poll_holder(const GraceUiApi1* table, GraceUiConsumer me, std::uint32_t size = 104) {
  std::vector<GraceUiEvent> got;
  for (int i = 0; i < 1000; ++i) {
    GraceUiEvent event{};
    event.size = size;
    if (table->poll(me, &event) != GRACEUI_OK || event.kind == GRACEUI_EVENT_NONE) {
      break;
    }
    got.push_back(event);
  }
  return got;
}

std::string events_text(const std::vector<GraceUiEvent>& events) {
  std::string text;
  for (const GraceUiEvent& e : events) {
    char one[96];
    switch (e.kind) {
      case GRACEUI_EVENT_KEY:
        std::snprintf(one, sizeof one, "key %02X%s%s mod %u", e.key, e.pressed != 0 ? " down" : " up",
                      e.repeat != 0 ? " repeat" : "", e.modifiers);
        break;
      case GRACEUI_EVENT_CHARACTER: std::snprintf(one, sizeof one, "char U+%04X", e.code_point); break;
      case GRACEUI_EVENT_POINTER:
        if (e.button_event != 0) {
          std::snprintf(one, sizeof one, "button %u %s at %.0f,%.0f", e.button, e.pressed != 0 ? "down" : "up", e.x,
                        e.y);
        } else if (e.wheel_x != 0.0f || e.wheel_y != 0.0f) {
          std::snprintf(one, sizeof one, "wheel %.1f,%.1f", e.wheel_x, e.wheel_y);
        } else {
          std::snprintf(one, sizeof one, "move %.0f,%.0f", e.x, e.y);
        }
        break;
      case GRACEUI_EVENT_PAD:
        std::snprintf(one, sizeof one, "pad %u %04X %s", e.pad, e.button, e.pressed != 0 ? "down" : "up");
        break;
      case GRACEUI_EVENT_INPUT_ENDED: std::snprintf(one, sizeof one, "ended %u", e.why); break;
      default: std::snprintf(one, sizeof one, "kind %u", e.kind); break;
    }
    text += text.empty() ? "" : "; ";
    text += one;
  }
  return text.empty() ? "none" : text;
}

bool only_ended(const std::vector<GraceUiEvent>& events, std::uint32_t why) {
  return events.size() == 1 && events[0].kind == GRACEUI_EVENT_INPUT_ENDED && events[0].why == why;
}

// open_page (ABI 1.20, D375), as EldenNet's gear sheet uses it: refusals (a page not the mod's in game, a browser_only
// one, a mod with no such space, a null answer); not now with the holder kept (a provider's game menu); granted, the
// mod's holder handing input to the menu in one step, told GRACEUI_CLOSED_OPEN_PAGE, the menu open on the page; an
// open menu moved to another page; another mod's holder never deposed.
void run_open_page(const std::wstring& dll) {
  Game game(false);
  GraceUi grace;
  if (!grace.load(dll)) {
    fatal("graceui.dll did not load, or lacks the test exports");
  }
  const GraceUiApi1* table = grace.table();
  if (table == nullptr) {
    fatal("no table");
  }
  const Connected demo = connect(table, request_for("demo", GRACEUI_VERSION_PACK(0, 2, 140), "The demo space",
                                                    "panels textures input holder-events pages open-page"));
  const Connected other = connect(table, request_for("other-mod", GRACEUI_VERSION_PACK(0, 2, 140), "Other mod",
                                                     "panels textures input world-state open-page"));
  const grace::pages::BuiltinSpace& space = grace::pages::builtin_spaces()[1];
  GraceUiSpaceDesc desc{};
  desc.size = sizeof desc;
  desc.views = GRACEUI_VIEW_GAME | GRACEUI_VIEW_BROWSER;
  desc.version = GRACEUI_VERSION_PACK(1, 0, 0);
  desc.pages = space.pages.data();
  desc.pages_length = space.pages.size();
  desc.settings = space.settings.data();
  desc.settings_length = space.settings.size();
  desc.increment = "0.2";
  desc.increment_length = 3;
  const GraceUiStatus registered = table->register_pages(demo.answer.consumer, &desc);
  HarnessMod mod{table, demo.answer.consumer, 0};
  HarnessMod rival{table, other.answer.consumer, 0};
  const std::uint32_t white_pixels[16] = {0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu,
                                          0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu,
                                          0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu};
  std::uint64_t box = 0;
  std::uint64_t rival_box = 0;
  const bool made = mod.texture(4, 4, white_pixels, mod.white) == GRACEUI_OK &&
                    mod.panel(GRACEUI_LAYER_PANEL, GRACEUI_ANCHOR_BOTTOM, 0, 0, 400, 120, GRACEUI_PANEL_TAKES_INPUT,
                              box) == GRACEUI_OK &&
                    rival.texture(4, 4, white_pixels, rival.white) == GRACEUI_OK &&
                    rival.panel(GRACEUI_LAYER_PANEL, GRACEUI_ANCHOR_TOP, 0, 0, 300, 80, GRACEUI_PANEL_TAKES_INPUT,
                                rival_box) == GRACEUI_OK;
  mod.quad(box, 400, 120, Colour{20, 18, 14});
  rival.quad(rival_box, 300, 80, Colour{20, 18, 14});
  table->show_panel(mod.me, box);
  table->show_panel(rival.me, rival_box);
  start_host(game, grace);
  frames(game, 30);
  until_atlas(game, grace);
  const bool cap = table->has_cap(GRACEUI_CAP_OPEN_PAGE, std::strlen(GRACEUI_CAP_OPEN_PAGE)) != 0;
  const bool covers = GRACEUI_API1_COVERS(table, open_page) && table->open_page != nullptr;
  check(made && registered == GRACEUI_OK && demo.status == GRACEUI_OK && other.status == GRACEUI_OK && cap && covers &&
            table->abi_minor >= 20u,
        "open page: the capability", "panels made (%s), the space %s; has_cap(\"open-page\") %s; the table %u bytes, "
        "minor %u, %s",
        made ? "yes" : "NO", status_name(registered), cap ? "yes" : "NO", table->size, table->abi_minor,
        covers ? "covering it" : "NOT COVERING");

  const auto open = [&](GraceUiConsumer who, const char* page, GraceUiInputAnswer& answer) {
    answer = GraceUiInputAnswer{};
    answer.size = sizeof answer;
    return table->open_page(who, page, std::strlen(page), &answer);
  };
  const auto take = [&](GraceUiConsumer who, std::uint64_t panel, GraceUiInputAnswer& answer) {
    GraceUiInputRequest request{};
    request.size = sizeof request;
    request.kind = GRACEUI_HOLDER_PANEL;
    request.wants = GRACEUI_WANT_KEYBOARD | GRACEUI_WANT_MOUSE;
    request.panel = panel;
    request.flags = GRACEUI_INPUT_EVENTS;
    answer = GraceUiInputAnswer{};
    answer.size = sizeof answer;
    return table->request_input(who, &request, &answer);
  };
  const auto menu_on = [&](const char* page) {
    return present_until(&game, kInputColour, 3000, [&] {
      const GraceUiTestMenu menu = grace.menu();
      return menu.open == 1 && std::strcmp(menu.page, page) == 0;
    });
  };

  // 1. Refused: a page not among the demo's, a browser_only one, an empty id, a null answer, a mod with no such space.
  GraceUiInputAnswer answer{};
  const GraceUiStatus nowhere = open(mod.me, "demo.nowhere", answer);
  const GraceUiStatus browser_only = open(mod.me, "demo.workbench", answer);
  const GraceUiStatus empty = table->open_page(mod.me, "demo.lamps", 0, &answer);
  const GraceUiStatus null_answer = table->open_page(mod.me, "demo.lamps", 10, nullptr);
  const GraceUiStatus not_its = open(rival.me, "demo.lamps", answer);
  frames(game, 2);
  check(nowhere == GRACEUI_REFUSED && browser_only == GRACEUI_REFUSED && empty == GRACEUI_REFUSED &&
            null_answer == GRACEUI_REFUSED && not_its == GRACEUI_REFUSED && grace.menu().open == 0,
        "open page: refusals", "a page not the demo's %s, browser_only %s, empty %s, a null answer %s, another mod's %s; "
        "the menu open %u",
        status_name(nowhere), status_name(browser_only), status_name(empty), status_name(null_answer),
        status_name(not_its), grace.menu().open);

  // 2. Not now while a provider claims the game's menu: nothing done, the demo's holder kept.
  const GraceUiStatus taken = take(mod.me, box, answer);
  const bool holds = answer.answer == GRACEUI_INPUT_GRANTED;
  frames(game, 2);
  poll_holder(table, mod.me);  // what the grant brought
  const std::uint32_t generation = grace.input().generation;
  rival.world(GRACEUI_WORLD_GAME_MENU);
  frames(game, 2);
  const GraceUiStatus while_menu = open(mod.me, "demo.lamps", answer);
  const GraceUiInputAnswer not_now = answer;
  frames(game, 2);
  const GraceUiTestInput kept = grace.input();
  rival.world(0);
  frames(game, 2);
  check(taken == GRACEUI_OK && holds && while_menu == GRACEUI_OK && not_now.answer == GRACEUI_INPUT_NOT_NOW &&
            not_now.why == GRACEUI_NOT_NOW_GAME_MENU && kept.holder_owner != 0 && kept.generation == generation &&
            grace.menu().open == 0,
        "open page: not now keeps the holder", "the demo's request %s (%s); open_page %s, answer %u, why %u; the holder "
        "%u, generation %u (was %u); the menu open %u",
        status_name(taken), holds ? "granted" : "NOT GRANTED", status_name(while_menu), not_now.answer, not_now.why,
        kept.holder_owner, kept.generation, generation, grace.menu().open);

  // 3. Granted: the demo's holder hands input to the menu in one step, told GRACEUI_CLOSED_OPEN_PAGE; the menu open
  // on the page, its generation the next.
  const GraceUiStatus granted = open(mod.me, "demo.lamps", answer);
  const GraceUiInputAnswer handed = answer;
  const bool on_lamps = menu_on("demo.lamps");
  const GraceUiTestInput after = grace.input();
  const std::vector<GraceUiEvent> ended = poll_holder(table, mod.me);
  check(granted == GRACEUI_OK && handed.answer == GRACEUI_INPUT_GRANTED && on_lamps &&
            after.holder_kind == GRACEUI_HOLDER_MENU && after.generation == generation + 1 &&
            after.last_close_reason == GRACEUI_CLOSED_OPEN_PAGE && only_ended(ended, GRACEUI_CLOSED_OPEN_PAGE),
        "open page: granted, the holder handed over", "open_page %s, answer %u; the menu on \"%s\" (%s); the holder's "
        "kind %u, generation %u (want %u), the last close's reason %u; the demo's events: %s",
        status_name(granted), handed.answer, grace.menu().page, on_lamps ? "yes" : "NO", after.holder_kind,
        after.generation, generation + 1, after.last_close_reason, events_text(ended).c_str());

  // 4. The menu open: open_page moves it to another page, the same holder; another mod's request is refused, naming
  // GraceUI.
  const GraceUiStatus moved = open(mod.me, "demo.keepers", answer);
  const std::uint32_t moved_answer = answer.answer;
  const bool on_keepers = menu_on("demo.keepers");
  const GraceUiStatus rival_ask = take(rival.me, rival_box, answer);
  const GraceUiInputAnswer rival_answer = answer;
  check(moved == GRACEUI_OK && moved_answer == GRACEUI_INPUT_GRANTED && on_keepers &&
            grace.input().generation == generation + 1 && rival_ask == GRACEUI_OK &&
            rival_answer.answer == GRACEUI_INPUT_REFUSED && std::strcmp(rival_answer.holder, "graceui") == 0,
        "open page: the open menu moved", "open_page %s, answer %u; the menu on \"%s\" (%s), generation %u; another "
        "mod's request %s, answer %u naming \"%s\"",
        status_name(moved), moved_answer, grace.menu().page, on_keepers ? "yes" : "NO", grace.input().generation,
        status_name(rival_ask), rival_answer.answer, rival_answer.holder);

  // 5. The menu closed by its key; another mod holds input: open_page refused naming it, and it keeps input.
  inject_key(VK_F5, kScanF5, true);
  settle();
  inject_key(VK_F5, kScanF5, false);
  settle();
  const bool closed = present_until(&game, kInputColour, 3000, [&] { return grace.menu().open == 0; });
  const GraceUiStatus rival_takes = take(rival.me, rival_box, answer);
  const bool rival_holds = answer.answer == GRACEUI_INPUT_GRANTED;
  frames(game, 2);
  const GraceUiStatus refused = open(mod.me, "demo.lamps", answer);
  const GraceUiInputAnswer refused_answer = answer;
  frames(game, 2);
  const GraceUiTestInput still = grace.input();
  check(closed && rival_takes == GRACEUI_OK && rival_holds && refused == GRACEUI_OK &&
            refused_answer.answer == GRACEUI_INPUT_REFUSED && std::strcmp(refused_answer.holder, "other-mod") == 0 &&
            still.holder_kind == GRACEUI_HOLDER_PANEL && grace.menu().open == 0,
        "open page: another holder never deposed", "the menu closed (%s); the other mod's request %s (%s); open_page "
        "%s, answer %u naming \"%s\"; the holder's kind %u, the menu open %u",
        closed ? "yes" : "NO", status_name(rival_takes), rival_holds ? "granted" : "NOT GRANTED", status_name(refused),
        refused_answer.answer, refused_answer.holder, still.holder_kind, grace.menu().open);
  table->release_input(rival.me);
}

// The holder's pointer (ABI 1.19, D374), as EldenNet's chat box uses it: its start in the panel, not where the system
// cursor is; its shapes, in the Grace pointer's gold; the mouse dropped for the camera and taken back, the hold kept and
// the pointer where it was; and what is refused.
void run_pointer(const std::wstring& dll) {
  Game game(false, 1920, 1080);  // the menu pointer's size: its gold edge whole
  const HWND window = game.window();
  cursor_into(window);
  pump_messages();
  GameInput reads;
  reads.open(window);
  GraceUi grace;
  if (!grace.load(dll)) {
    fatal("graceui.dll did not load, or lacks the test exports");
  }
  const GraceUiApi1* table = grace.table();
  if (table == nullptr) {
    fatal("no table");
  }
  const Connected chat = connect(table, request_for("chat-mod", GRACEUI_VERSION_PACK(0, 2, 139), "Chat mod",
                                                    "panels textures input holder-events pointer"));
  const Connected other = connect(table, request_for("other-mod", GRACEUI_VERSION_PACK(0, 2, 139), "Other mod",
                                                     "panels input pointer"));
  HarnessMod mod{table, chat.answer.consumer, 0};
  const std::uint32_t white_pixels[16] = {0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu,
                                          0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu,
                                          0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu};
  // The box: 400 by 120, centred on the bottom edge of the 1920 by 1080 frame, so at 760,960.
  std::uint64_t box = 0;
  const bool made = mod.texture(4, 4, white_pixels, mod.white) == GRACEUI_OK &&
                    mod.panel(GRACEUI_LAYER_PANEL, GRACEUI_ANCHOR_BOTTOM, 0, 0, 400, 120, GRACEUI_PANEL_TAKES_INPUT,
                              box) == GRACEUI_OK;
  mod.quad(box, 400, 120, Colour{20, 18, 14});
  table->show_panel(mod.me, box);
  start_host(game, grace);
  frames(game, 30);
  until_atlas(game, grace);
  const bool cap = table->has_cap(GRACEUI_CAP_POINTER, std::strlen(GRACEUI_CAP_POINTER)) != 0;
  const bool covers = GRACEUI_API1_COVERS(table, set_pointer_shape) && table->set_input_wants != nullptr &&
                      table->set_pointer_shape != nullptr;
  check(made && chat.status == GRACEUI_OK && other.status == GRACEUI_OK && cap && covers &&
            table->abi_minor >= 19u,
        "pointer: the capability", "the box made (%s); has_cap(\"pointer\") %s; the table %u bytes, minor %u, %s",
        made ? "yes" : "NO", cap ? "yes" : "NO", table->size, table->abi_minor, covers ? "covering both" : "NOT COVERING");

  // 1. A start refused: outside the box, without the mouse, or from a request of 1.1's size; nobody holds input.
  const auto ask = [&](std::uint32_t size, std::uint32_t wants, std::uint32_t flags, float x, float y,
                       GraceUiInputAnswer& answer) {
    GraceUiInputRequest request{};
    request.size = size;
    request.kind = GRACEUI_HOLDER_PANEL;
    request.wants = wants;
    request.panel = box;
    request.flags = flags;
    request.pointer_x = x;
    request.pointer_y = y;
    answer = GraceUiInputAnswer{};
    answer.size = sizeof answer;
    return table->request_input(mod.me, &request, &answer);
  };
  constexpr std::uint32_t kKeysAndMouse = GRACEUI_WANT_KEYBOARD | GRACEUI_WANT_MOUSE;
  constexpr std::uint32_t kStart = GRACEUI_INPUT_EVENTS | GRACEUI_INPUT_POINTER_AT;
  GraceUiInputAnswer answer{};
  const GraceUiStatus outside = ask(sizeof(GraceUiInputRequest), kKeysAndMouse, kStart, 401.0f, 60.0f, answer);
  const GraceUiStatus no_mouse = ask(sizeof(GraceUiInputRequest), GRACEUI_WANT_KEYBOARD, kStart, 380.0f, 110.0f, answer);
  const GraceUiStatus short_request = ask(offsetof(GraceUiInputRequest, pointer_x), kKeysAndMouse, kStart, 380.0f, 110.0f,
                                  answer);
  frames(game, 2);
  check(outside == GRACEUI_REFUSED && no_mouse == GRACEUI_REFUSED && short_request == GRACEUI_REFUSED &&
            grace.input().holder_owner == 0,
        "pointer: a start refused", "outside the box %s, without the mouse %s, from 1.1's size %s; holder %u",
        status_name(outside), status_name(no_mouse), status_name(short_request), grace.input().holder_owner);

  // 2. Granted with its start at the input row's right end (380,110 in the box): the pointer there, not at the cursor
  // (the cursor sits at the window's centre), the arrow drawn, the cursor confined.
  const GraceUiStatus granted = ask(sizeof(GraceUiInputRequest), kKeysAndMouse, kStart, 380.0f, 110.0f, answer);
  const bool started = present_until(&game, kInputColour, 2000, [&] {
    const GraceUiTestInput at = grace.input();
    return at.imgui_draws_cursor == 1 && at.cursor_confined == 1 && std::abs(at.imgui_mouse_x - 1140) <= 1 &&
           std::abs(at.imgui_mouse_y - 1070) <= 1;  // within a pixel: client and buffer pixels round trip
  });
  const GraceUiTestInput at_start = grace.input();
  check(granted == GRACEUI_OK && answer.answer == GRACEUI_INPUT_GRANTED && started &&
            at_start.pointer_shape == GRACEUI_POINTER_ARROW,
        "pointer: where it starts", "granted (%s, %u); the pointer at %d,%d (want 1140,1070), drawn %u, shape %u, "
        "confined %u",
        status_name(granted), answer.answer, at_start.imgui_mouse_x, at_start.imgui_mouse_y,
        at_start.imgui_draws_cursor, at_start.pointer_shape, at_start.cursor_confined);

  // 3. Each shape, drawn in the Grace pointer's gold round its hotspot; another mod's shape changes nothing.
  std::string shapes_text;
  bool shapes_ok = true;
  for (const std::uint32_t shape : {GRACEUI_POINTER_TEXT, GRACEUI_POINTER_MOVE, GRACEUI_POINTER_RESIZE_NWSE,
                                    GRACEUI_POINTER_RESIZE_NESW}) {
    const GraceUiStatus set = table->set_pointer_shape(mod.me, shape);
    frames(game, 2);
    const Frame shot = game.frame_and_read(kInputColour, PresentWith::present);
    const GraceUiTestInput now = grace.input();
    const UINT x = static_cast<UINT>(std::clamp(now.imgui_mouse_x, 16, 1900));
    const UINT y = static_cast<UINT>(std::clamp(now.imgui_mouse_y, 16, 1060));
    const int gold = count_near(shot, x - 16, y - 16, x + 16, y + 16, Colour{0xE3, 0xC5, 0x79}, 24);
    shapes_ok = shapes_ok && set == GRACEUI_OK && now.pointer_shape == shape && gold >= 12;
    shapes_text += (shapes_text.empty() ? "" : "; ") + std::to_string(shape) + ": " + status_name(set) + ", drawn " +
                   std::to_string(now.pointer_shape) + ", " + std::to_string(gold) + " gold";
  }
  const GraceUiStatus others = table->set_pointer_shape(other.answer.consumer, GRACEUI_POINTER_ARROW);
  const GraceUiStatus unknown = table->set_pointer_shape(mod.me, 5);
  frames(game, 2);
  check(shapes_ok && others == GRACEUI_OK && unknown == GRACEUI_REFUSED &&
            grace.input().pointer_shape == GRACEUI_POINTER_RESIZE_NESW,
        "pointer: its shapes", "%s; another mod's shape %s and ignored (drawn %u); shape 5 %s", shapes_text.c_str(),
        status_name(others), grace.input().pointer_shape, status_name(unknown));

  // 4. Ctrl held: the mouse dropped. The hold kept with the keyboard; no pointer drawn, the cursor freed; the mouse's
  // motion the game's; a key still the holder's.
  const std::uint32_t generation = grace.input().generation;
  const GraceUiStatus dropped = table->set_input_wants(mod.me, GRACEUI_WANT_KEYBOARD);
  const bool freed = present_until(&game, kInputColour, 2000, [&] {
    const GraceUiTestInput at = grace.input();
    return at.imgui_draws_cursor == 0 && at.cursor_confined == 0;
  });
  reads.mouse();
  inject_mouse(30, 20, MOUSEEVENTF_MOVE);
  settle();
  const DIMOUSESTATE2 camera = reads.mouse();
  g_seen = Seen{};
  inject_key('A', kScanA, true);
  settle();
  inject_key('A', kScanA, false);
  settle();
  frames(game, 2);
  const GraceUiTestInput held = grace.input();
  check(dropped == GRACEUI_OK && freed && held.holder_owner != 0 && held.generation == generation &&
            held.holder_wants == GRACEUI_WANT_KEYBOARD && held.pointer_shape == 0xFFFFFFFFu && camera.lX != 0 &&
            g_seen.key_down['A'] == 0,
        "pointer: the mouse dropped",
        "%s; the pointer %s, the cursor %s; holder %u (generation %u, was %u), wants %u; the mouse moved the game by "
        "%ld,%ld; A's messages reaching the game: %d",
        status_name(dropped), held.imgui_draws_cursor != 0 ? "DRAWN" : "hidden",
        held.cursor_confined != 0 ? "CONFINED" : "free", held.holder_owner, held.generation, generation,
        held.holder_wants, camera.lX, camera.lY, g_seen.key_down['A']);

  // 5. Ctrl let go: the mouse taken back, the pointer where it was hidden and as it was shaped, the cursor confined
  // again, and the mouse's motion no longer the game's.
  const GraceUiStatus taken = table->set_input_wants(mod.me, kKeysAndMouse);
  const bool back = present_until(&game, kInputColour, 2000, [&] {
    const GraceUiTestInput at = grace.input();
    return at.imgui_draws_cursor == 1 && at.cursor_confined == 1;
  });
  const GraceUiTestInput again = grace.input();
  reads.mouse();
  inject_mouse(30, 20, MOUSEEVENTF_MOVE);
  settle();
  const DIMOUSESTATE2 still = reads.mouse();
  check(taken == GRACEUI_OK && back && again.generation == generation && std::abs(again.imgui_mouse_x - 1140) <= 1 &&
            std::abs(again.imgui_mouse_y - 1070) <= 1 && again.pointer_shape == GRACEUI_POINTER_RESIZE_NESW && still.lX == 0 &&
            still.lY == 0,
        "pointer: the mouse taken back",
        "%s; the pointer %s at %d,%d (want 1140,1070), shape %u; generation %u; the game's mouse read %ld,%ld",
        status_name(taken), back ? "back" : "NOT BACK", again.imgui_mouse_x, again.imgui_mouse_y, again.pointer_shape,
        again.generation, still.lX, still.lY);

  // 6. What set_input_wants refuses, and what it does for a mod that holds nothing; then the release.
  const GraceUiStatus none = table->set_input_wants(mod.me, 0);
  const GraceUiStatus strange = table->set_input_wants(mod.me, 8);
  const GraceUiStatus not_holder = table->set_input_wants(other.answer.consumer, GRACEUI_WANT_MOUSE);
  frames(game, 2);
  const std::uint32_t wants_after = grace.input().holder_wants;
  table->release_input(mod.me);
  const bool released = present_until(&game, kInputColour, 2000, [&] {
    const GraceUiTestInput at = grace.input();
    return at.holder_owner == 0 && at.imgui_draws_cursor == 0 && at.cursor_confined == 0;
  });
  const GraceUiStatus after = table->set_input_wants(mod.me, GRACEUI_WANT_MOUSE);
  check(none == GRACEUI_REFUSED && strange == GRACEUI_REFUSED && not_holder == GRACEUI_OK &&
            wants_after == kKeysAndMouse && released && after == GRACEUI_OK && grace.input().holder_owner == 0,
        "pointer: refusals and the release",
        "wants 0 %s, 8 %s; another mod's %s (the holder's wants %u); released %s; then %s and no holder (%u)",
        status_name(none), status_name(strange), status_name(not_holder), wants_after, released ? "yes" : "NO",
        status_name(after), grace.input().holder_owner);
}

void run_holder_events(const std::wstring& dll) {
  Game game(false);
  const HWND window = game.window();
  cursor_into(window);
  pump_messages();
  GraceUi grace;
  if (!grace.load(dll)) {
    fatal("graceui.dll did not load, or lacks the test exports");
  }
  const GraceUiApi1* table = grace.table();
  if (table == nullptr) {
    fatal("no table");
  }
  // Three mods: one that asks for its events, one that asks without the flag, and one built against ABI 1.0's sizes.
  const Connected first = connect(table, request_for("harness-mod", GRACEUI_VERSION_PACK(0, 2, 1), "Harness mod",
                                                     "panels textures input world-state holder-events"));
  const Connected second =
      connect(table, request_for("plain-mod", GRACEUI_VERSION_PACK(0, 1, 0), "Plain mod", "panels textures input"));
  const Connected third =
      connect(table, request_for("older-mod", GRACEUI_VERSION_PACK(0, 1, 0), "Older mod", "panels textures input"));
  HarnessMod mod{table, first.answer.consumer, 0};
  HarnessMod plain{table, second.answer.consumer, 0};
  HarnessMod older{table, third.answer.consumer, 0};
  const std::uint32_t white_pixels[16] = {0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu,
                                          0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu,
                                          0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu};
  std::uint64_t field = 0, plain_field = 0, older_field = 0;
  const bool made = mod.texture(4, 4, white_pixels, mod.white) == GRACEUI_OK &&
                    plain.texture(4, 4, white_pixels, plain.white) == GRACEUI_OK &&
                    older.texture(4, 4, white_pixels, older.white) == GRACEUI_OK &&
                    mod.panel(GRACEUI_LAYER_MODAL, GRACEUI_ANCHOR_TOP_LEFT, 200, 100, 300, 120,
                              GRACEUI_PANEL_TAKES_INPUT, field) == GRACEUI_OK &&
                    plain.panel(GRACEUI_LAYER_MODAL, GRACEUI_ANCHOR_TOP_LEFT, 20, 20, 100, 60,
                                GRACEUI_PANEL_TAKES_INPUT, plain_field) == GRACEUI_OK &&
                    older.panel(GRACEUI_LAYER_MODAL, GRACEUI_ANCHOR_TOP_LEFT, 20, 200, 100, 60,
                                GRACEUI_PANEL_TAKES_INPUT, older_field) == GRACEUI_OK;
  mod.quad(field, 300, 120, Colour{40, 60, 90});
  plain.quad(plain_field, 100, 60, Colour{90, 60, 40});
  older.quad(older_field, 100, 60, Colour{60, 90, 40});
  for (const auto& [owner, id] : {std::pair{mod.me, field}, std::pair{plain.me, plain_field},
                                  std::pair{older.me, older_field}}) {
    table->show_panel(owner, id);
  }
  start_host(game, grace);
  frames(game, 30);
  until_atlas(game, grace);
  const bool cap = table->has_cap(GRACEUI_CAP_HOLDER_EVENTS, std::strlen(GRACEUI_CAP_HOLDER_EVENTS)) != 0;
  const bool covers = GRACEUI_API1_COVERS(table, set_caret) && table->set_caret != nullptr;
  check(made && first.status == GRACEUI_OK && second.status == GRACEUI_OK && third.status == GRACEUI_OK && cap &&
            covers && table->abi_minor == GRACEUI_ABI1_MINOR && GRACEUI_ABI1_MINOR >= 1u,
        "holder events: the capability",
        "three mods connected and their panels made (%s); has_cap(\"%s\") %s; the table %u bytes, minor %u, %s "
        "set_caret",
        made ? "yes" : "NO", GRACEUI_CAP_HOLDER_EVENTS, cap ? "yes" : "NO", table->size, table->abi_minor,
        covers ? "covering" : "NOT COVERING");

  // 1. Keys and characters. Nothing waits before the grant; then a key's press, its auto-repeat and its release, a
  // character, a surrogate pair joined, WM_UNICHAR's and an IME's result, in order, and none of them reaches the game.
  // A key that keeps no character (the left arrow), so that TranslateMessage adds none of its own.
  const std::vector<GraceUiEvent> before = poll_holder(table, mod.me);
  GraceUiStatus status = GRACEUI_FAULT;
  const GraceUiInputAnswer granted = mod.request(field, GRACEUI_HOLDER_MODAL, status,
                                                 GRACEUI_WANT_KEYBOARD | GRACEUI_WANT_MOUSE, GRACEUI_INPUT_EVENTS);
  frames(game, 2);
  g_seen = Seen{};
  post_key(window, VK_LEFT, 0x4B, true, false);
  post_key(window, VK_LEFT, 0x4B, true, true);
  post_key(window, VK_LEFT, 0x4B, false, false);
  PostMessageW(window, WM_CHAR, 'a', 1);
  PostMessageW(window, WM_CHAR, 0xD83D, 1);
  PostMessageW(window, WM_CHAR, 0xDE42, 1);
  PostMessageW(window, WM_UNICHAR, 0x1F600, 0);
  pump_messages();
  SendMessageW(window, WM_IME_CHAR, 0x3044, 1);
  frames(game, 2);
  const std::vector<GraceUiEvent> typed = poll_holder(table, mod.me);
  const auto key_is = [](const GraceUiEvent& e, std::uint32_t vk, bool pressed, bool repeat) {
    return e.kind == GRACEUI_EVENT_KEY && e.key == vk && (e.pressed != 0) == pressed && (e.repeat != 0) == repeat &&
           e.modifiers == 0 && e.dropped == 0;
  };
  const auto char_is = [](const GraceUiEvent& e, std::uint32_t code_point) {
    return e.kind == GRACEUI_EVENT_CHARACTER && e.code_point == code_point;
  };
  const bool typed_ok = typed.size() == 7 && key_is(typed[0], VK_LEFT, true, false) &&
                        key_is(typed[1], VK_LEFT, true, true) && key_is(typed[2], VK_LEFT, false, false) &&
                        char_is(typed[3], 'a') && char_is(typed[4], 0x1F642) && char_is(typed[5], 0x1F600) &&
                        char_is(typed[6], 0x3044);
  check(before.empty() && status == GRACEUI_OK && granted.answer == GRACEUI_INPUT_GRANTED && typed_ok &&
            g_seen.key_down[VK_LEFT] == 0 && g_seen.chars == 0,
        "holder events: keys and characters",
        "before the grant: %s; granted with the flag (%s); then: %s; keys and characters reaching the game: %d, %d",
        events_text(before).c_str(), answer_name(granted.answer), events_text(typed).c_str(), g_seen.key_down[VK_LEFT],
        g_seen.chars);

  // 2. Modifiers, as the keyboard holds them: Ctrl+F2 injected, with Ctrl's own press and release.
  inject_key(VK_CONTROL, 0x1D, true);
  settle();
  inject_key(VK_F2, 0x3C, true);
  settle();
  inject_key(VK_F2, 0x3C, false);
  settle();
  inject_key(VK_CONTROL, 0x1D, false);
  settle();
  frames(game, 2);
  const std::vector<GraceUiEvent> chord = poll_holder(table, mod.me);
  bool f2_with_ctrl = false;
  bool ctrl_up_plain = false;
  for (const GraceUiEvent& e : chord) {
    f2_with_ctrl = f2_with_ctrl || (e.kind == GRACEUI_EVENT_KEY && e.key == VK_F2 && e.pressed != 0 &&
                                    e.modifiers == GRACEUI_MOD_CTRL);
    ctrl_up_plain = ctrl_up_plain || (e.kind == GRACEUI_EVENT_KEY && e.key == VK_CONTROL && e.pressed == 0 &&
                                      e.modifiers == 0);
  }
  check(f2_with_ctrl && ctrl_up_plain && g_seen.key_down[VK_F2] == 0, "holder events: modifiers",
        "Ctrl+F2 injected: %s; F2 reaching the game: %d", events_text(chord).c_str(), g_seen.key_down[VK_F2]);

  // 3. The pointer, in the panel's own pixels (the panel at 200,100): three moves coalesced to the newest, a click
  // where it rests, the wheel both ways, and a move outside the panel, which comes as a position outside it.
  PostMessageW(window, WM_MOUSEMOVE, 0, MAKELPARAM(210, 110));
  PostMessageW(window, WM_MOUSEMOVE, 0, MAKELPARAM(230, 120));
  PostMessageW(window, WM_MOUSEMOVE, 0, MAKELPARAM(250, 130));
  PostMessageW(window, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(250, 130));
  PostMessageW(window, WM_LBUTTONUP, 0, MAKELPARAM(250, 130));
  PostMessageW(window, WM_MOUSEWHEEL, MAKEWPARAM(0, 120), 0);
  PostMessageW(window, WM_MOUSEHWHEEL, MAKEWPARAM(0, static_cast<WORD>(-240)), 0);
  PostMessageW(window, WM_MOUSEMOVE, 0, MAKELPARAM(100, 50));
  pump_messages();
  frames(game, 2);
  const std::vector<GraceUiEvent> pointed = poll_holder(table, mod.me);
  const auto at = [](const GraceUiEvent& e, float x, float y) { return e.x == x && e.y == y; };
  const bool pointer_ok =
      pointed.size() == 6 && pointed[0].kind == GRACEUI_EVENT_POINTER && pointed[0].button_event == 0 &&
      at(pointed[0], 50, 30) && pointed[1].button_event == 1 && pointed[1].button == GRACEUI_BUTTON_LEFT &&
      pointed[1].pressed == 1 && at(pointed[1], 50, 30) && pointed[2].button_event == 1 && pointed[2].pressed == 0 &&
      pointed[3].wheel_y == 1.0f && pointed[3].wheel_x == 0.0f && pointed[4].wheel_x == -2.0f &&
      pointed[4].wheel_y == 0.0f && pointed[5].button_event == 0 && at(pointed[5], -100, -50);
  check(pointer_ok, "holder events: the pointer", "%s", events_text(pointed).c_str());

  // 4. Only the holder's mod, and only an event of ABI 1.1's size: the other two mods find nothing, and a poll of ABI
  // 1.0's size leaves the holder's events waiting for the next poll of 1.1's size.
  post_key(window, VK_HOME, 0x47, true, false);
  pump_messages();
  const std::vector<GraceUiEvent> to_plain = poll_holder(table, plain.me);
  const std::vector<GraceUiEvent> to_older = poll_holder(table, older.me, 48);
  const std::vector<GraceUiEvent> small_poll = poll_holder(table, mod.me, 48);
  const std::vector<GraceUiEvent> full_poll = poll_holder(table, mod.me);
  post_key(window, VK_HOME, 0x47, false, false);
  pump_messages();
  poll_holder(table, mod.me);
  check(to_plain.empty() && to_older.empty() && small_poll.empty() && full_poll.size() == 1 &&
            key_is(full_poll[0], VK_HOME, true, false),
        "holder events: only the holder's, at 1.1's size",
        "another mod polled: %s; a mod at 1.0's size: %s; the holder at 1.0's size: %s, then at 1.1's: %s",
        events_text(to_plain).c_str(), events_text(to_older).c_str(), events_text(small_poll).c_str(),
        events_text(full_poll).c_str());

  // 5. Each way out ends with INPUT_ENDED and its reason, after the events not yet taken are discarded: released,
  // the panel hidden, the player's exit (the menu key twice), danger and focus lost. A key waits before each.
  const auto hold = [&] {
    GraceUiStatus asked = GRACEUI_FAULT;
    const GraceUiInputAnswer answer = mod.request(field, GRACEUI_HOLDER_MODAL, asked,
                                                  GRACEUI_WANT_KEYBOARD | GRACEUI_WANT_MOUSE, GRACEUI_INPUT_EVENTS);
    frames(game, 2);
    post_key(window, VK_LEFT, 0x4B, true, false);
    post_key(window, VK_LEFT, 0x4B, false, false);
    pump_messages();
    return asked == GRACEUI_OK && answer.answer == GRACEUI_INPUT_GRANTED;
  };
  bool held_each = hold();
  table->release_input(mod.me);
  const std::vector<GraceUiEvent> released = poll_holder(table, mod.me);
  held_each = hold() && held_each;
  table->hide_panel(mod.me, field);
  const std::vector<GraceUiEvent> hidden = poll_holder(table, mod.me);
  table->show_panel(mod.me, field);
  frames(game, 2);
  held_each = hold() && held_each;
  post_key(window, VK_F5, kScanF5, true, false);
  post_key(window, VK_F5, kScanF5, false, false);
  pump_messages();
  frames(game, 2);
  post_key(window, VK_F5, kScanF5, true, false);
  post_key(window, VK_F5, kScanF5, false, false);
  pump_messages();
  frames(game, 2);
  const std::vector<GraceUiEvent> exited = poll_holder(table, mod.me);
  held_each = hold() && held_each;
  mod.world(GRACEUI_WORLD_DANGER);
  frames(game, 2);
  const std::vector<GraceUiEvent> danger = poll_holder(table, mod.me);
  mod.world(0);
  frames(game, 2);
  held_each = hold() && held_each;
  const HWND other = CreateWindowExW(0, L"GraceHarness", L"other", WS_OVERLAPPEDWINDOW, 700, 400, 200, 120, nullptr,
                                     nullptr, GetModuleHandleW(nullptr), nullptr);
  ShowWindow(other, SW_SHOW);
  SetForegroundWindow(other);
  SetFocus(other);
  pump_messages();
  frames(game, 3);
  const std::vector<GraceUiEvent> unfocused = poll_holder(table, mod.me);
  if (other != nullptr) {
    DestroyWindow(other);
  }
  cursor_into(window);
  pump_messages();
  frames(game, 3);
  const std::vector<GraceUiEvent> after_end = poll_holder(table, mod.me);
  check(held_each && only_ended(released, GRACEUI_CLOSED_RELEASED) && only_ended(hidden, GRACEUI_CLOSED_RELEASED) &&
            only_ended(exited, GRACEUI_CLOSED_PLAYER) && only_ended(danger, GRACEUI_CLOSED_DANGER) &&
            only_ended(unfocused, GRACEUI_CLOSED_FOCUS_LOST) && after_end.empty(),
        "holder events: each way out",
        "each grant %s; released: %s; hidden: %s; the player's exit: %s; danger: %s; focus lost: %s; after: %s",
        held_each ? "granted" : "NOT ALWAYS GRANTED", events_text(released).c_str(), events_text(hidden).c_str(),
        events_text(exited).c_str(), events_text(danger).c_str(), events_text(unfocused).c_str(),
        events_text(after_end).c_str());

  // 6. Without the flag, and with a request of ABI 1.0's size (whose flags GraceUI never reads, whatever follows it in
  // memory), a holder's mod gets none of them; a holder of the menu's is unchanged.
  GraceUiStatus plain_status = GRACEUI_FAULT;
  const GraceUiInputAnswer plain_granted = plain.request(plain_field, GRACEUI_HOLDER_MODAL, plain_status);
  frames(game, 2);
  post_key(window, VK_LEFT, 0x4B, true, false);
  PostMessageW(window, WM_CHAR, 'b', 1);
  post_key(window, VK_LEFT, 0x4B, false, false);
  pump_messages();
  const std::vector<GraceUiEvent> plain_got = poll_holder(table, plain.me);
  table->release_input(plain.me);
  const std::vector<GraceUiEvent> plain_end = poll_holder(table, plain.me);
  GraceUiInputRequest old_request{};
  old_request.size = 24;  // ABI 1.0's GraceUiInputRequest
  old_request.kind = GRACEUI_HOLDER_MODAL;
  old_request.wants = GRACEUI_WANT_KEYBOARD | GRACEUI_WANT_MOUSE;
  old_request.panel = older_field;
  old_request.flags = GRACEUI_INPUT_EVENTS;  // past its size: not read
  GraceUiInputAnswer old_answer{};
  old_answer.size = sizeof old_answer;
  const GraceUiStatus old_status = table->request_input(older.me, &old_request, &old_answer);
  frames(game, 2);
  PostMessageW(window, WM_CHAR, 'c', 1);
  pump_messages();
  const std::vector<GraceUiEvent> older_got = poll_holder(table, older.me);
  table->release_input(older.me);
  const std::vector<GraceUiEvent> older_end = poll_holder(table, older.me);
  check(plain_status == GRACEUI_OK && plain_granted.answer == GRACEUI_INPUT_GRANTED && plain_got.empty() &&
            plain_end.empty() && old_status == GRACEUI_OK && old_answer.answer == GRACEUI_INPUT_GRANTED &&
            older_got.empty() && older_end.empty(),
        "holder events: none without the flag",
        "a mod granted without the flag (%s) got %s, and at its end %s; a request of 1.0's size (%s) got %s, and at its "
        "end %s",
        answer_name(plain_granted.answer), events_text(plain_got).c_str(), events_text(plain_end).c_str(),
        answer_name(old_answer.answer), events_text(older_got).c_str(), events_text(older_end).c_str());

  // 7. A pad's buttons: none while the holder does not take the pad; one event a change while it does, by pad.
  bool pad_held = hold();
  poll_holder(table, mod.me);  // the key hold() leaves
  grace.pad(0, XINPUT_GAMEPAD_A);
  grace.pad(0, 0);
  const std::vector<GraceUiEvent> pad_unwanted = poll_holder(table, mod.me);
  table->release_input(mod.me);
  poll_holder(table, mod.me);
  GraceUiStatus pad_status = GRACEUI_FAULT;
  pad_held = mod.request(field, GRACEUI_HOLDER_MODAL, pad_status,
                         GRACEUI_WANT_KEYBOARD | GRACEUI_WANT_MOUSE | GRACEUI_WANT_PAD, GRACEUI_INPUT_EVENTS)
                     .answer == GRACEUI_INPUT_GRANTED &&
             pad_held;
  frames(game, 2);
  grace.pad(0, XINPUT_GAMEPAD_A);
  grace.pad(0, XINPUT_GAMEPAD_A | XINPUT_GAMEPAD_B);
  grace.pad(1, XINPUT_GAMEPAD_Y);
  grace.pad(0, 0);
  grace.pad(1, 0);
  const std::vector<GraceUiEvent> pads = poll_holder(table, mod.me);
  const auto pad_is = [](const GraceUiEvent& e, std::uint32_t pad, std::uint32_t button, bool pressed) {
    return e.kind == GRACEUI_EVENT_PAD && e.pad == pad && e.button == button && (e.pressed != 0) == pressed;
  };
  const bool pads_ok = pads.size() == 6 && pad_is(pads[0], 0, XINPUT_GAMEPAD_A, true) &&
                       pad_is(pads[1], 0, XINPUT_GAMEPAD_B, true) && pad_is(pads[2], 1, XINPUT_GAMEPAD_Y, true) &&
                       pad_is(pads[3], 0, XINPUT_GAMEPAD_A, false) && pad_is(pads[4], 0, XINPUT_GAMEPAD_B, false) &&
                       pad_is(pads[5], 1, XINPUT_GAMEPAD_Y, false);
  table->release_input(mod.me);
  poll_holder(table, mod.me);
  check(pad_held && pad_unwanted.empty() && pads_ok, "holder events: a pad's buttons",
        "a holder that does not take the pad: %s; one that does: %s", events_text(pad_unwanted).c_str(),
        events_text(pads).c_str());

  // 8. The caret: the holder's places the IME's composition window in the game window's pixels; another mod's, or one
  // on a panel not its own, or one not finite, counts for nothing.
  hold();
  poll_holder(table, mod.me);
  GraceUiCaret caret{};
  caret.size = sizeof caret;
  caret.panel = field;
  caret.x = 10;
  caret.y = 20;
  caret.height = 18;
  const GraceUiStatus caret_status = table->set_caret(mod.me, &caret);
  const auto composition_at = [&](POINT& where) {
    SendMessageW(window, WM_IME_STARTCOMPOSITION, 0, 0);
    COMPOSITIONFORM composition{};
    const HIMC context = ImmGetContext(window);
    const bool read = context != nullptr && ImmGetCompositionWindow(context, &composition) != FALSE;
    if (context != nullptr) {
      ImmReleaseContext(window, context);
    }
    SendMessageW(window, WM_IME_ENDCOMPOSITION, 0, 0);
    where = composition.ptCurrentPos;
    return read;
  };
  POINT placed{};
  const bool read_placed = composition_at(placed);
  GraceUiCaret others = caret;
  others.panel = plain_field;
  others.x = 5;
  others.y = 5;
  const GraceUiStatus others_status = table->set_caret(plain.me, &others);  // not the holder: ignored
  POINT after_others{};
  const bool read_after = composition_at(after_others);
  const GraceUiStatus not_its_panel = table->set_caret(plain.me, &caret);
  GraceUiCaret bad = caret;
  bad.x = std::numeric_limits<float>::quiet_NaN();
  const GraceUiStatus not_finite = table->set_caret(mod.me, &bad);
  table->release_input(mod.me);
  poll_holder(table, mod.me);
  check(caret_status == GRACEUI_OK && read_placed && placed.x == 210 && placed.y == 120 &&
            others_status == GRACEUI_OK && read_after && after_others.x == 210 && after_others.y == 120 &&
            not_its_panel == GRACEUI_REFUSED && not_finite == GRACEUI_REFUSED,
        "holder events: the caret",
        "the holder's caret at 10,20 in its panel (%s): the composition window at %ld,%ld; another mod's (%s): still at "
        "%ld,%ld; on a panel not its own %s; not finite %s",
        status_name(caret_status), placed.x, placed.y, status_name(others_status), after_others.x, after_others.y,
        status_name(not_its_panel), status_name(not_finite));

  // 8b. Steam's floating keyboard for the holder's field (ABI 1.10, D276): with no Steam library, unavailable; with the
  // harness's stand-in (as Steam's, D275), shown beside the field in the window's pixels, as the caret is placed; not
  // for a mod that does not hold input, a mode not of the four, or a field of no size; a null keyboard closes it; and
  // the holder's end closes it too, on GraceUI's thread.
  const HMODULE steam = LoadLibraryW(L"grace-harness-steam.dll");
  using SteamCalls = void (*)(LONG*);
  // SAFETY: the stand-in's own export, of this type (steam.c).
  const auto steam_calls = steam != nullptr ? reinterpret_cast<SteamCalls>(reinterpret_cast<void*>(
                                                  GetProcAddress(steam, "GraceHarnessSteam_Calls")))
                                            : nullptr;
  if (steam_calls == nullptr) {
    fatal("grace-harness-steam.dll did not load");
  }
  const auto calls = [&] {
    std::array<LONG, 8> out{};
    steam_calls(out.data());
    return out;
  };
  hold();
  poll_holder(table, mod.me);
  GraceUiPadKeyboard keyboard{};
  keyboard.size = sizeof keyboard;
  keyboard.mode = GRACEUI_PAD_KEYBOARD_LINE;
  keyboard.panel = field;
  keyboard.x = 10;
  keyboard.y = 20;
  keyboard.width = 200;
  keyboard.height = 24;
  grace.set_steam_module(L"grace-harness-no-steam.dll");  // a name nothing has: no Steam library loaded
  const GraceUiStatus no_steam = table->pad_keyboard(mod.me, &keyboard);
  grace.set_steam_module(L"grace-harness-steam.dll");
  const GraceUiStatus shown = table->pad_keyboard(mod.me, &keyboard);
  const std::array<LONG, 8> at_show = calls();
  GraceUiPadKeyboard other_mod = keyboard;
  other_mod.panel = plain_field;
  const GraceUiStatus not_holder = table->pad_keyboard(plain.me, &other_mod);
  GraceUiPadKeyboard odd_mode = keyboard;
  odd_mode.mode = 9;
  const GraceUiStatus bad_mode = table->pad_keyboard(mod.me, &odd_mode);
  GraceUiPadKeyboard no_size = keyboard;
  no_size.width = 0;
  const GraceUiStatus bad_size = table->pad_keyboard(mod.me, &no_size);
  const GraceUiStatus closed = table->pad_keyboard(mod.me, nullptr);
  const std::array<LONG, 8> at_close = calls();
  keyboard.mode = GRACEUI_PAD_KEYBOARD_LINES;
  const GraceUiStatus again = table->pad_keyboard(mod.me, &keyboard);
  table->release_input(mod.me);
  poll_holder(table, mod.me);
  std::array<LONG, 8> at_end = calls();
  for (int i = 0; i < 100 && at_end[1] < 2; ++i) {
    Sleep(20);  // GraceUI's thread closes it, woken by the holder's end
    at_end = calls();
  }
  const GraceUiStatus keyboard_after_end = table->pad_keyboard(mod.me, &keyboard);  // no longer the holder
  // Danger ends the holder: the keyboard goes with it. A holder that takes only the pad and the mouse may not open it,
  // since Steam's keys would reach the game.
  const auto closes_reach = [&](LONG wanted) {
    std::array<LONG, 8> now = calls();
    for (int i = 0; i < 100 && now[1] < wanted; ++i) {
      Sleep(20);
      now = calls();
    }
    return now;
  };
  hold();
  poll_holder(table, mod.me);
  const GraceUiStatus before_danger = table->pad_keyboard(mod.me, &keyboard);
  mod.world(GRACEUI_WORLD_DANGER);
  frames(game, 2);
  poll_holder(table, mod.me);
  const std::array<LONG, 8> at_danger = closes_reach(3);
  mod.world(0);
  frames(game, 2);
  GraceUiStatus pad_asked = GRACEUI_FAULT;
  const GraceUiInputAnswer pad_only = mod.request(field, GRACEUI_HOLDER_MODAL, pad_asked,
                                                  GRACEUI_WANT_PAD | GRACEUI_WANT_MOUSE, GRACEUI_INPUT_EVENTS);
  frames(game, 2);
  const GraceUiStatus without_keyboard = table->pad_keyboard(mod.me, &keyboard);
  table->release_input(mod.me);
  poll_holder(table, mod.me);
  check(no_steam == GRACEUI_UNAVAILABLE && shown == GRACEUI_OK && at_show[0] == 1 && at_show[2] == 0 &&
            at_show[3] == 210 && at_show[4] == 120 && at_show[5] == 200 && at_show[6] == 24 && at_show[7] == 1 &&
            not_holder == GRACEUI_REFUSED && bad_mode == GRACEUI_REFUSED && bad_size == GRACEUI_REFUSED &&
            closed == GRACEUI_OK && at_close[1] == 1 && again == GRACEUI_OK && at_end[0] == 2 && at_end[2] == 1 &&
            at_end[1] == 2 && keyboard_after_end == GRACEUI_REFUSED && before_danger == GRACEUI_OK &&
            at_danger[0] == 3 && at_danger[1] == 3 && pad_asked == GRACEUI_OK &&
            pad_only.answer == GRACEUI_INPUT_GRANTED && without_keyboard == GRACEUI_REFUSED &&
            table->has_cap(GRACEUI_CAP_PAD_KEYBOARD, std::strlen(GRACEUI_CAP_PAD_KEYBOARD)) != 0,
        "holder events: Steam's floating keyboard",
        "no Steam library: %s; the stand-in's: %s, shown %ld, mode %ld, at %ld,%ld %ldx%ld, newest accessor %s; "
        "another mod's %s, mode 9 %s, no width %s; closed (%s): closed %ld; again, several lines (%s), then the "
        "holder's end: shown %ld, mode %ld, closed %ld; after it %s; held again (%s), then danger: shown %ld, closed "
        "%ld; a holder of the pad and mouse (%s, %s): %s",
        status_name(no_steam), status_name(shown), at_show[0], at_show[2], at_show[3], at_show[4], at_show[5],
        at_show[6], at_show[7] != 0 ? "yes" : "NO", status_name(not_holder), status_name(bad_mode),
        status_name(bad_size), status_name(closed), at_close[1], status_name(again), at_end[0], at_end[2], at_end[1],
        status_name(keyboard_after_end), status_name(before_danger), at_danger[0], at_danger[1],
        status_name(pad_asked), pad_only.answer == GRACEUI_INPUT_GRANTED ? "granted" : "NOT GRANTED",
        status_name(without_keyboard));

  // 9. A mod that polls too slowly: 300 characters, 256 kept and the rest counted on the first event it takes.
  hold();
  poll_holder(table, mod.me);
  for (int i = 0; i < 300; ++i) {
    PostMessageW(window, WM_CHAR, 'a' + i % 26, 1);
  }
  pump_messages();
  const std::vector<GraceUiEvent> flood = poll_holder(table, mod.me);
  std::uint32_t dropped = 0;
  for (const GraceUiEvent& e : flood) {
    dropped += e.dropped;
  }
  table->release_input(mod.me);
  const std::vector<GraceUiEvent> flood_end = poll_holder(table, mod.me);
  check(flood.size() == kHolderEventsKept && !flood.empty() && flood[0].dropped == 300 - flood.size() &&
            dropped == flood[0].dropped && only_ended(flood_end, GRACEUI_CLOSED_RELEASED),
        "holder events: a slow mod",
        "300 characters waiting: %zu taken, %u dropped (counted on the first: %u); then %s", flood.size(), dropped,
        flood.empty() ? 0u : flood[0].dropped, events_text(flood_end).c_str());
  grace.print_log();
}

// ---- GraceUI's settings kept between sessions (D84, D179): one process changes them in the menu, which writes
// user\settings.json; the next starts from what it kept, its menu's faces baked at the kept scale, and a reset writes the
// defaults back (nothing kept); a third finds a file that is not GraceUI's and keeps the defaults.

// A scenario in a process of its own (both defined with the scenario dispatch below).
std::wstring this_program();
int run_child(const std::wstring& dll, const wchar_t* scenario, std::wstring program = this_program());

grace::protocol::Json kept_settings(const std::wstring& dll) {
  const std::vector<unsigned char> bytes = read_file(settings_file_of(dll));
  return grace::protocol::Json::parse(bytes.begin(), bytes.end(), nullptr, false);
}

bool no_settings_file(const std::wstring& dll) {
  return GetFileAttributesW(settings_file_of(dll).c_str()) == INVALID_FILE_ATTRIBUTES;
}

grace::protocol::Json wait_for_kept(Game& game, const std::wstring& dll, const grace::protocol::Json& want) {
  grace::protocol::Json kept;
  for (int i = 0; i < 150; ++i) {
    kept = kept_settings(dll);
    if (!kept.is_discarded() && kept.is_object() && kept.value("values", grace::protocol::Json()) == want) {
      break;
    }
    frames(game, 1);
    Sleep(20);
  }
  return kept;
}

void run_settings_write(const std::wstring& dll) {
  using grace::protocol::Json;
  Game game(false, 1920, 1080);
  const HWND window = game.window();
  cursor_into(window);
  GraceUi grace;
  if (!grace.load(dll)) {
    fatal("graceui.dll did not load, or lacks the test exports");
  }
  start_host(game, grace);
  until_atlas(game, grace);
  const bool none_at_start = no_settings_file(dll);
  press(window, VK_F5, kScanF5);
  GraceUiTestMenu menu = menu_after(game, grace, 0);
  const bool none_when_opened = no_settings_file(dll);  // nothing changed: nothing written
  press(window, VK_RIGHT, 0x4D);  // Menu size 1.25 -> 1.30
  menu = menu_after(game, grace, menu.lists);
  press(window, VK_DOWN, 0x50);
  press(window, VK_RIGHT, 0x4D);  // the theme: Grace Clear
  menu = menu_after(game, grace, menu.lists);
  // Plain text (D267), down the page and Enter: the page's serif and display roles drawn in Noto Sans at once, from the
  // nearest sans bakes, scaled, since Plain text was off at this session's bake.
  for (int i = 0; i < 8 && std::strcmp(menu.focused, "setting:ui.menu.plain_text") != 0; ++i) {
    press(window, VK_DOWN, 0x50);
    menu = menu_after(game, grace, menu.lists);
  }
  const bool on_plain = std::strcmp(menu.focused, "setting:ui.menu.plain_text") == 0;
  const Frame serif_shot = game.frame_and_read(kInputColour, PresentWith::present);
  press(window, VK_RETURN, 0x1C);
  for (int i = 0; i < 150 && grace.setting("ui.menu.plain_text") != "true"; ++i) {
    frames(game, 1);
    Sleep(20);
  }
  menu = menu_after(game, grace, grace.menu().lists);
  const Frame plain_shot = game.frame_and_read(kInputColour, PresentWith::present);
  // Only the rail's left part is counted: every word there is in a serif role (the wordmark, the category, the pages),
  // and nothing else on it changes with the switch, which the page's focused row, its lozenge and toggle would.
  int redrawn = 0;
  if (plain_shot.width == serif_shot.width && plain_shot.height == serif_shot.height) {
    for (UINT y = 0; y < plain_shot.height; ++y) {
      for (UINT x = 0; x < 260 && x < plain_shot.width; ++x) {
        redrawn += plain_shot.at(x, y) != serif_shot.at(x, y) ? 1 : 0;
      }
    }
  }
  save_shot(plain_shot, "menu-plain-text-1920x1080.bmp");
  check(on_plain && grace.setting("ui.menu.plain_text") == "true" && menu.plain_text == 1 && menu.plain_baked == 0 &&
            redrawn > 800,
        "settings: Plain text in game at once",
        "Enter on Plain text (%s): ui.menu.plain_text %s; the menu draws in Noto Sans %s, from the nearest sans bakes "
        "(its own %s); %d pixels of the rail's words redrawn",
        on_plain ? "found" : "NOT FOUND", grace.setting("ui.menu.plain_text").c_str(),
        menu.plain_text == 1 ? "yes" : "NO", menu.plain_baked == 0 ? "not baked, as expected" : "BAKED", redrawn);
  press(window, VK_F5, kScanF5);
  frames(game, 2);
  const Json want = Json::object({{"ui.scale", 1.3}, {"ui.menu.theme", "clear"}, {"ui.menu.plain_text", true}});
  const Json kept = wait_for_kept(game, dll, want);
  check(none_at_start && none_when_opened && !kept.is_discarded() && kept.value("graceui_settings", 0) == 1 &&
            kept.value("values", Json()) == want,
        "settings: kept for the next session",
        "no file at the start (%s) or when the menu opened (%s); after → on Menu size, Grace Clear and Plain text: %s",
        none_at_start ? "yes" : "NO", none_when_opened ? "yes" : "NO", kept.is_discarded() ? "NO FILE" : kept.dump().c_str());
}

void run_settings_read(const std::wstring& dll) {
  using grace::protocol::Json;
  g_keep_settings = true;
  Game game(false, 1920, 1080);
  const HWND window = game.window();
  cursor_into(window);
  GraceUi grace;
  if (!grace.load(dll)) {
    fatal("graceui.dll did not load, or lacks the test exports");
  }
  const GraceUiApi1* table = start_host(game, grace);
  until_atlas(game, grace);
  // A mod that connects now hears of Plain text as the last session kept it (D268), from GraceUI's load on.
  const Connected reader = connect(table, request_for("kept-reader", GRACEUI_VERSION_PACK(0, 2, 61), "Kept reader",
                                                      "display plain-text"));
  const GraceUiTestMenu closed = grace.menu();  // the menu not yet opened this session (D273)
  check(reader.status == GRACEUI_OK && reader.answer.plain_text == 1 &&
            std::fabs(reader.answer.ui_scale - 1.3f) < 0.002f && closed.open == 0 && closed.plain_text == 1,
        "settings: Plain text kept, at a mod's connect", "its answer: Plain text %u, ui.scale %.2f; the test build's "
        "field before the menu first opens: %u",
        reader.answer.plain_text, reader.answer.ui_scale, closed.plain_text);
  press(window, VK_F5, kScanF5);
  GraceUiTestMenu menu = menu_after(game, grace, 0);
  const std::string scale = grace.setting("ui.scale");
  const std::string theme = grace.setting("ui.menu.theme");
  const bool said = grace.logged("GraceUI's settings: 3 kept from an earlier session, 0 left out");
  check(scale == "1.3" && theme == "\"clear\"" && std::fabs(menu.baked_scale - 1.3f) < 0.001f &&
            std::fabs(menu.scale - 1.3f) < 0.001f && said,
        "settings: the next session starts from them",
        "ui.scale %s, the theme %s; the menu's faces baked at %.2f and laid out at %.2f; the log %s",
        scale.c_str(), theme.c_str(), menu.baked_scale, menu.scale, said ? "says so" : "DOES NOT SAY SO");
  const bool plain_said = grace.logged("the menu's Plain text faces were baked too (Noto Sans for its serif roles)");
  const GraceUiTestState baked = grace.state();
  check(grace.setting("ui.menu.plain_text") == "true" && menu.plain_text == 1 && menu.plain_baked == 1 && plain_said,
        "settings: Plain text's faces baked at the next launch",
        "ui.menu.plain_text %s; the menu draws in Noto Sans %s, from its own bakes %s; the log %s; the atlas %ux%u",
        grace.setting("ui.menu.plain_text").c_str(), menu.plain_text == 1 ? "yes" : "NO",
        menu.plain_baked == 1 ? "yes" : "NO", plain_said ? "says so" : "DOES NOT SAY SO", baked.atlas_width,
        baked.atlas_height);
  // R on each resets it: nothing differs from its default, so nothing is kept.
  press(window, 'R', 0x13);
  menu = menu_after(game, grace, menu.lists);
  press(window, VK_DOWN, 0x50);
  press(window, 'R', 0x13);
  menu = menu_after(game, grace, menu.lists);
  for (int i = 0; i < 8 && std::strcmp(menu.focused, "setting:ui.menu.plain_text") != 0; ++i) {
    press(window, VK_DOWN, 0x50);
    menu = menu_after(game, grace, menu.lists);
  }
  press(window, 'R', 0x13);
  for (int i = 0; i < 150 && grace.setting("ui.menu.plain_text") != "false"; ++i) {
    frames(game, 1);
    Sleep(20);
  }
  menu = menu_after(game, grace, grace.menu().lists);
  const bool serif_again = menu.plain_text == 0;
  press(window, VK_F5, kScanF5);
  frames(game, 2);
  const Json kept = wait_for_kept(game, dll, Json::object());
  check(!kept.is_discarded() && kept.value("values", Json(nullptr)) == Json::object() &&
            grace.setting("ui.scale") == "1.25" && serif_again,
        "settings: a reset keeps nothing",
        "after R on all three: %s, ui.scale %s; the serif faces again %s", kept.is_discarded() ? "NO FILE" : kept.dump().c_str(),
        grace.setting("ui.scale").c_str(), serif_again ? "yes" : "NO");
}

void run_settings_bad(const std::wstring& dll) {
  g_keep_settings = true;
  const std::wstring file = settings_file_of(dll);
  CreateDirectoryW(file.substr(0, file.find_last_of(L'\\')).c_str(), nullptr);
  const HANDLE out = CreateFileW(file.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  const char garbage[] = "{\"values\": {\"ui.scale\": 1.3";  // cut short
  DWORD written = 0;
  if (out != INVALID_HANDLE_VALUE) {
    WriteFile(out, garbage, sizeof garbage - 1, &written, nullptr);
    CloseHandle(out);
  }
  Game game(false);
  GraceUi grace;
  if (!grace.load(dll)) {
    fatal("graceui.dll did not load, or lacks the test exports");
  }
  start_host(game, grace);
  until_atlas(game, grace);
  frames(game, 5);
  const bool said = grace.logged("GraceUI's settings were not read: the file is not GraceUI's settings");
  check(written > 0 && grace.setting("ui.scale") == "1.25" && said, "settings: a file that is not GraceUI's",
        "a file cut short: ui.scale %s (the default), the log %s", grace.setting("ui.scale").c_str(),
        said ? "says it was not read" : "DOES NOT SAY SO");
  DeleteFileW(file.c_str());
}

// ---- The HDR path (D321; DESIGN §3.14, D26). GraceUI starts with ui.hdr on and a paper white of 160 nits kept, on an
// 8-bit swap chain, drawn directly; the game then turns its buffers into 16-bit float ones (scRGB), and 10-bit ones
// (HDR10, on: no HDR display under Wine), and back to 8 bits. At pixels that hold the page's ground and the backdrop
// beside the menu in the first frame, each later frame holds what the composite makes of them, by this harness's own
// arithmetic: linear light at 160 / 80, then BT.2020 in PQ at 160 nits; the backdrop opaque in HDR, dimmed in SDR.

float half_to_float(std::uint16_t h) {
  const std::uint32_t exponent = (h >> 10) & 0x1Fu;
  const std::uint32_t mantissa = h & 0x3FFu;
  float value = 0.0f;
  if (exponent == 0) {
    value = std::ldexp(static_cast<float>(mantissa), -24);
  } else if (exponent == 31) {
    value = mantissa != 0 ? NAN : INFINITY;
  } else {
    value = std::ldexp(static_cast<float>(mantissa | 0x400u), static_cast<int>(exponent) - 25);
  }
  return (h & 0x8000u) != 0 ? -value : value;
}

float linear_of(std::uint8_t c) {
  const float v = static_cast<float>(c) / 255.0f;
  return v <= 0.04045f ? v / 12.92f : std::pow((v + 0.055f) / 1.055f, 2.4f);
}

float pq_of(float nits) {
  const float y = std::clamp(nits / 10000.0f, 0.0f, 1.0f);
  const float p = std::pow(y, 0.1593017578125f);
  return std::pow((0.8359375f + 18.8515625f * p) / (1.0f + 18.6875f * p), 78.84375f);
}

struct Light {
  float r, g, b;
};

Light scrgb_of(Colour c, float paper) {
  const float k = paper / 80.0f;
  return {linear_of(c.r) * k, linear_of(c.g) * k, linear_of(c.b) * k};
}

Light hdr10_of(Colour c, float paper) {
  const float r = linear_of(c.r);
  const float g = linear_of(c.g);
  const float b = linear_of(c.b);
  return {pq_of((0.6274039f * r + 0.3292830f * g + 0.0433131f * b) * paper),
          pq_of((0.0690973f * r + 0.9195404f * g + 0.0113623f * b) * paper),
          pq_of((0.0163914f * r + 0.0880133f * g + 0.8955953f * b) * paper)};
}

Light scrgb_at(const Frame& frame, UINT x, UINT y) {
  const std::size_t i = (static_cast<std::size_t>(y) * frame.width + x) * 4;
  return {half_to_float(frame.halves[i]), half_to_float(frame.halves[i + 1]), half_to_float(frame.halves[i + 2])};
}

Light hdr10_at(const Frame& frame, UINT x, UINT y) {
  const std::uint32_t p = frame.at(x, y);
  return {static_cast<float>(p & 0x3FFu) / 1023.0f, static_cast<float>((p >> 10) & 0x3FFu) / 1023.0f,
          static_cast<float>((p >> 20) & 0x3FFu) / 1023.0f};
}

bool near_light(Light a, Light b, float relative, float absolute) {
  const auto within = [&](float x, float y) { return std::fabs(x - y) <= std::fabs(y) * relative + absolute; };
  return within(a.r, b.r) && within(a.g, b.g) && within(a.b, b.b);
}

std::string describe_light(Light l) {
  char text[64];
  std::snprintf(text, sizeof text, "%.4f,%.4f,%.4f", l.r, l.g, l.b);
  return text;
}

struct Spot {
  UINT x;
  UINT y;
};

// Of `spots`, how many hold `expected` in `frame` by `at`, within the tolerance.
template <typename At>
int matching(const Frame& frame, const std::vector<Spot>& spots, At at, Light expected, float relative, float absolute,
             std::string& first_miss) {
  int n = 0;
  for (const Spot& spot : spots) {
    const Light seen = at(frame, spot.x, spot.y);
    if (near_light(seen, expected, relative, absolute)) {
      ++n;
    } else if (first_miss.empty()) {
      first_miss = std::to_string(spot.x) + "," + std::to_string(spot.y) + " " + describe_light(seen);
    }
  }
  return n;
}

// `automatic`: ui.hdr "auto", and the scenario ends after its float buffers, drawn at 80 nits unless the display is
// in HDR (D324), since an SDR display clips scRGB above 1.0.
void run_hdr(const std::wstring& dll, bool automatic) {
  g_keep_settings = true;
  const std::wstring file = settings_file_of(dll);
  CreateDirectoryW(file.substr(0, file.find_last_of(L'\\')).c_str(), nullptr);
  const HANDLE out =
      CreateFileW(file.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  const std::string kept = std::string("{\"values\": {\"ui.hdr\": \"") + (automatic ? "auto" : "on") +
                           "\", \"ui.paper_white_nits\": 160}}";
  DWORD written = 0;
  if (out != INVALID_HANDLE_VALUE) {
    WriteFile(out, kept.data(), static_cast<DWORD>(kept.size()), &written, nullptr);
    CloseHandle(out);
  }
  // 1600 by 600: the menu 1140 wide at its height's 1.9, the game's image beside it on either side.
  const std::unique_ptr<Game> made = layers::on ? std::make_unique<Game>(Game::WindowFirst{}, 1600, 600)
                                                : std::make_unique<Game>(false, 1600, 600);
  Game& game = *made;
  const HWND window = game.window();
  GraceUi grace;
  if (layers::on) {
    lay_layers();
  }
  if (!grace.load(dll)) {
    fatal("graceui.dll did not load, or lacks the test exports");
  }
  if (layers::on) {
    wait_beside(grace);
    game.start_graphics(false);
    layers::generating = true;
  }
  start_host(game, grace);
  until_atlas(game, grace);
  frames(game, 5);
  const GraceUiTestState sdr = grace.state();
  check(written > 0 && sdr.hdr_path == GRACEUI_TEST_HDR_DIRECT && sdr.paper_white_nits == 80 &&
            sdr.hdr_composites == 0 && grace.setting("ui.hdr") == (automatic ? "\"auto\"" : "\"on\"") &&
            grace.setting("ui.paper_white_nits") == "160",
        "hdr: 8 bits, drawn directly",
        "ui.hdr %s, ui.paper_white_nits %s kept; on an 8-bit buffer the path is %u (0: direct), at %u nits, %llu "
        "composites; the display %u",
        grace.setting("ui.hdr").c_str(), grace.setting("ui.paper_white_nits").c_str(), sdr.hdr_path,
        sdr.paper_white_nits, static_cast<unsigned long long>(sdr.hdr_composites), sdr.display_space);

  press(window, VK_F5, kScanF5);
  const GraceUiTestMenu opened = menu_after(game, grace, 0);
  const Frame first = game.frame_and_read(kInputColour, PresentWith::present);
  const grace::tokens::Palette& palette = grace::tokens::kGrace.colour;
  const grace::tokens::Rgba ground_1 = grace::tokens::colour(palette, grace::tokens::Colour::ground_1);
  const grace::tokens::Rgba ground_0 = grace::tokens::colour(palette, grace::tokens::Colour::ground_0);
  const Colour page{ground_1.r, ground_1.g, ground_1.b};
  const Colour rail{ground_0.r, ground_0.g, ground_0.b};
  // The page's ground, on a grid over the menu; the backdrop, on a grid beside it, as dimmed in this first frame.
  std::vector<Spot> page_spots;
  std::vector<Spot> backdrop_spots;
  const UINT menu_x = (1600 - 1140) / 2;
  std::uint32_t dimmed = 0;
  for (UINT y = 20; y < 580; y += 16) {
    for (UINT x = 4; x < 1596; x += 16) {
      const std::uint32_t p = first.at(x, y);
      if (x >= menu_x + 8 && x < menu_x + 1132 && channel(p, 0) == page.r && channel(p, 8) == page.g &&
          channel(p, 16) == page.b) {
        page_spots.push_back({x, y});
      } else if (x < menu_x - 8 || x >= menu_x + 1148) {
        if (dimmed == 0) {
          dimmed = p;
        }
        if (p == dimmed) {
          backdrop_spots.push_back({x, y});
        }
      }
    }
  }
  const bool backdrop_dimmed = !backdrop_spots.empty() && !close_to(dimmed, rail, 1) &&
                               !close_to(dimmed, Colour{kInputColour.r, kInputColour.g, kInputColour.b}, 1);
  check(opened.open == 1 && page_spots.size() >= 200 && backdrop_spots.size() >= 400 && backdrop_dimmed,
        "hdr: the first frame, in SDR",
        "the menu %s; %zu of the grid's spots hold the page's ground, %zu beside the menu the backdrop, %s (dimmed, "
        "neither ground.0 nor the game's colour)",
        opened.open != 0 ? "open" : "NOT OPEN", page_spots.size(), backdrop_spots.size(), describe(dimmed).c_str());
  save_shot(first, "hdr-sdr-1600x600.bmp");

  // 2. scRGB: the game's buffers turned into 16-bit float ones; at paper white, or on auto at sRGB's 80 nits unless the
  // display is in HDR.
  const HRESULT to_float = game.reformat(DXGI_FORMAT_R16G16B16A16_FLOAT);
  GraceUiTestState state = grace.state();
  for (int i = 0;
       i < 100 && SUCCEEDED(to_float) && (state.hdr_path != GRACEUI_TEST_HDR_SCRGB || state.hdr_composites == 0); ++i) {
    game.frame(kInputColour, PresentWith::present);
    Sleep(10);
    state = grace.state();
  }
  frames(game, 3);  // the menu laid out again with its backdrop for HDR
  const Frame wide = game.frame_and_read(kInputColour, PresentWith::present);
  state = grace.state();
  std::string page_miss;
  std::string backdrop_miss;
  const std::uint32_t float_nits = automatic && state.display_space != GRACEUI_TEST_DISPLAY_HDR10 ? 80 : 160;
  const Light page_scrgb = scrgb_of(page, static_cast<float>(float_nits));
  // On auto on an SDR display the backdrop is auto's dimming scrim, blended in light over the game's float pixel.
  const grace::tokens::Rgba scrim = grace::tokens::colour(palette, grace::tokens::Colour::scrim);
  const Light scrim_light = scrgb_of(Colour{scrim.r, scrim.g, scrim.b}, static_cast<float>(float_nits));
  const float scrim_alpha = scrim.a / 255.0f;
  const auto over_game = [&](float scrim_channel, std::uint8_t game_channel) {
    return scrim_channel * scrim_alpha + game_channel / 255.0f * (1.0f - scrim_alpha);
  };
  const bool scrim_backdrop = automatic && float_nits == 80;
  const Light rail_scrgb = scrim_backdrop ? Light{over_game(scrim_light.r, kInputColour.r),
                                                  over_game(scrim_light.g, kInputColour.g),
                                                  over_game(scrim_light.b, kInputColour.b)}
                                          : scrgb_of(rail, static_cast<float>(float_nits));
  const int page_scrgb_n =
      SUCCEEDED(to_float) ? matching(wide, page_spots, scrgb_at, page_scrgb, 0.03f, 0.0005f, page_miss) : 0;
  const int backdrop_scrgb_n =
      SUCCEEDED(to_float) ? matching(wide, backdrop_spots, scrgb_at, rail_scrgb, 0.03f, 0.0005f, backdrop_miss) : 0;
  check(SUCCEEDED(to_float) && state.hdr_path == GRACEUI_TEST_HDR_SCRGB && state.paper_white_nits == float_nits &&
            state.hdr_composites > 0 && page_scrgb_n * 100 >= static_cast<int>(page_spots.size()) * 95 &&
            backdrop_scrgb_n * 100 >= static_cast<int>(backdrop_spots.size()) * 95,
        automatic ? "hdr: scRGB on auto, as on its display" : "hdr: scRGB, at paper white",
        "ResizeBuffers to 16-bit float 0x%08lX; the display %u (0: SDR, 1: HDR10, 2: unknown); the path %u (1: scRGB) "
        "at %u nits, %llu composites; the page's ground %s expected at %d of %zu spots, the backdrop %s %s at %d of "
        "%zu (first miss: %s; %s)",
        static_cast<unsigned long>(to_float), state.display_space, state.hdr_path, state.paper_white_nits,
        static_cast<unsigned long long>(state.hdr_composites), describe_light(page_scrgb).c_str(), page_scrgb_n,
        page_spots.size(), scrim_backdrop ? "dimmed" : "opaque", describe_light(rail_scrgb).c_str(), backdrop_scrgb_n,
        backdrop_spots.size(),
        page_miss.empty() ? "none" : page_miss.c_str(), backdrop_miss.empty() ? "none" : backdrop_miss.c_str());
  if (automatic) {
    press(window, VK_ESCAPE, 0x01);
    faded_out(game, grace);
    DeleteFileW(file.c_str());
    return;
  }

  // 3. HDR10: 10-bit buffers, ui.hdr on.
  const HRESULT to_ten = game.reformat(DXGI_FORMAT_R10G10B10A2_UNORM);
  const std::uint64_t composites_before = state.hdr_composites;
  for (int i = 0; i < 100 && SUCCEEDED(to_ten) &&
                  (state.hdr_path != GRACEUI_TEST_HDR_HDR10 || state.hdr_composites == composites_before);
       ++i) {
    game.frame(kInputColour, PresentWith::present);
    Sleep(10);
    state = grace.state();
  }
  frames(game, 3);
  const Frame ten = game.frame_and_read(kInputColour, PresentWith::present);
  state = grace.state();
  page_miss.clear();
  backdrop_miss.clear();
  const Light page_pq = hdr10_of(page, 160.0f);
  const Light rail_pq = hdr10_of(rail, 160.0f);
  const int page_pq_n =
      SUCCEEDED(to_ten) ? matching(ten, page_spots, hdr10_at, page_pq, 0.0f, 2.5f / 1023, page_miss) : 0;
  const int backdrop_pq_n =
      SUCCEEDED(to_ten) ? matching(ten, backdrop_spots, hdr10_at, rail_pq, 0.0f, 2.5f / 1023, backdrop_miss) : 0;
  check(SUCCEEDED(to_ten) && state.hdr_path == GRACEUI_TEST_HDR_HDR10 && state.paper_white_nits == 160 &&
            page_pq_n * 100 >= static_cast<int>(page_spots.size()) * 95 &&
            backdrop_pq_n * 100 >= static_cast<int>(backdrop_spots.size()) * 95,
        "hdr: HDR10, BT.2020 in PQ",
        "ResizeBuffers to 10 bits 0x%08lX; the path %u (2: HDR10) at %u nits; the page's ground %s expected at %d of "
        "%zu spots, the backdrop %s at %d of %zu (first miss: %s; %s)",
        static_cast<unsigned long>(to_ten), state.hdr_path, state.paper_white_nits, describe_light(page_pq).c_str(),
        page_pq_n, page_spots.size(), describe_light(rail_pq).c_str(), backdrop_pq_n, backdrop_spots.size(),
        page_miss.empty() ? "none" : page_miss.c_str(), backdrop_miss.empty() ? "none" : backdrop_miss.c_str());

  // 4. Back to 8 bits: drawn directly again, the backdrop dimmed, nothing composited.
  const HRESULT to_eight = game.reformat(DXGI_FORMAT_R8G8B8A8_UNORM);
  for (int i = 0; i < 100 && SUCCEEDED(to_eight) && state.hdr_path != GRACEUI_TEST_HDR_DIRECT; ++i) {
    game.frame(kInputColour, PresentWith::present);
    Sleep(10);
    state = grace.state();
  }
  frames(game, 3);
  const std::uint64_t composites_then = grace.state().hdr_composites;
  const Frame last = game.frame_and_read(kInputColour, PresentWith::present);
  state = grace.state();
  int page_again = 0;
  int backdrop_again = 0;
  for (const Spot& spot : page_spots) {
    page_again += close_to(last.at(spot.x, spot.y), page, 0) ? 1 : 0;
  }
  for (const Spot& spot : backdrop_spots) {
    backdrop_again += last.at(spot.x, spot.y) == dimmed ? 1 : 0;
  }
  check(SUCCEEDED(to_eight) && state.hdr_path == GRACEUI_TEST_HDR_DIRECT && state.hdr_composites == composites_then &&
            page_again * 100 >= static_cast<int>(page_spots.size()) * 95 &&
            backdrop_again * 100 >= static_cast<int>(backdrop_spots.size()) * 95 && grace.state().render_off == 0,
        "hdr: back to 8 bits",
        "ResizeBuffers to 8 bits 0x%08lX; the path %u, no composite since (%llu); the page's ground as before at %d of "
        "%zu spots, the backdrop dimmed again at %d of %zu; the render path %s",
        static_cast<unsigned long>(to_eight), state.hdr_path, static_cast<unsigned long long>(state.hdr_composites),
        page_again, page_spots.size(), backdrop_again, backdrop_spots.size(),
        grace.state().render_off != 0 ? "TURNED OFF" : "on");
  press(window, VK_ESCAPE, 0x01);
  faded_out(game, grace);
  DeleteFileW(file.c_str());
}

// ---- How the game's own picture is encoded (G51, D463; the owner's picture of 2026-12-25: GraceUI drawn for HDR in a
// game in SDR, on a display in HDR). The display says HDR throughout, and ui.hdr is on Automatic.
using GetDesc1Fn = HRESULT STDMETHODCALLTYPE(IDXGIOutput6*, DXGI_OUTPUT_DESC1*);
GetDesc1Fn* g_output_desc = nullptr;

HRESULT STDMETHODCALLTYPE hdr_output_desc(IDXGIOutput6* output, DXGI_OUTPUT_DESC1* desc) {
  const HRESULT got = g_output_desc(output, desc);
  desc->ColorSpace = DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020;
  return got;
}

std::atomic<int> g_spaces_named{0};

// With a body long enough for a hook: one that only answers S_OK is three bytes, and MinHook refuses it where the
// compiler leaves no room after it (MinGW's).
HRESULT STDMETHODCALLTYPE take_any_space(IDXGISwapChain3* chain, DXGI_COLOR_SPACE_TYPE space) {
  g_spaces_named.fetch_add(1);
  return chain != nullptr && space != DXGI_COLOR_SPACE_CUSTOM ? S_OK : E_INVALIDARG;
}

// Every swap chain of this process taking any colour space, as Windows' do on a display in HDR: DXGI's entry for it
// written over, through a swap chain made for this alone, before GraceUI reads it, so that its hook goes on ours.
void chains_take_any_space() {
  const HWND window = CreateWindowExW(0, L"STATIC", L"", WS_OVERLAPPED, 0, 0, 64, 64, nullptr, nullptr, nullptr, nullptr);
  IDXGIFactory2* factory = nullptr;
  ID3D12Device* device = nullptr;
  ID3D12CommandQueue* queue = nullptr;
  IDXGISwapChain1* chain = nullptr;
  D3D12_COMMAND_QUEUE_DESC direct{};
  direct.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
  DXGI_SWAP_CHAIN_DESC1 desc{};
  desc.Width = desc.Height = 64;
  desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
  desc.SampleDesc.Count = 1;
  desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
  desc.BufferCount = 2;
  desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
  if (FAILED(CreateDXGIFactory2(0, IID_PPV_ARGS(&factory))) ||
      FAILED(D3D12CreateDevice(nullptr, D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&device))) ||
      FAILED(device->CreateCommandQueue(&direct, IID_PPV_ARGS(&queue))) ||
      FAILED(factory->CreateSwapChainForHwnd(queue, window, &desc, nullptr, nullptr, &chain))) {
    fatal("no swap chain to write over");
  }
  layers::write_over(chain, kVtablePlaces.chain_set_color_space1, &take_any_space);
  chain->Release();
  queue->Release();
  device->Release();
  factory->Release();
  DestroyWindow(window);
}

// Every display of this process in HDR.
void display_in_hdr() {
  IDXGIFactory1* factory = nullptr;
  IDXGIAdapter1* adapter = nullptr;
  IDXGIOutput* output = nullptr;
  IDXGIOutput6* output6 = nullptr;
  if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))) || FAILED(factory->EnumAdapters1(0, &adapter)) ||
      FAILED(adapter->EnumOutputs(0, &output)) || FAILED(output->QueryInterface(IID_PPV_ARGS(&output6)))) {
    fatal("no IDXGIOutput6 to stand in for");
  }
  g_output_desc = layers::write_over(output6, kVtablePlaces.output_get_desc1, &hdr_output_desc);
  output6->Release();
  output->Release();
  adapter->Release();
  factory->Release();
}

grace::protocol::Json own_topic(Game& game, const GraceUi& grace, const char* topic,
                                const std::function<bool(const grace::protocol::Json&)>& until);

// What GraceUI › Compatibility says beside `label` (D472), "state: words", once it says `wanted` or 2 s have passed.
std::string compatibility_says(Game& game, const GraceUi& grace, const char* label, const char* wanted) {
  using grace::protocol::Json;
  std::string out;
  own_topic(game, grace, "graceui.compatibility", [&](const Json& body) {
    out.clear();
    if (body.is_object() && body.contains("checks") && body["checks"].is_array()) {
      for (const Json& line : body["checks"]) {
        if (line.value("label", "") == label) {
          out = line.value("state", "") + ": " + line.value("detail", "");
        }
      }
    }
    return out.rfind(wanted, 0) == 0;
  });
  return out;
}

// The test panel's pixels on the last frame in `expected`, of its 10240.
int panel_in(const Frame& frame, Light expected) {
  int n = 0;
  for (UINT y = 0; y < frame.height; ++y) {
    for (UINT x = 0; x < frame.width; ++x) {
      n += near_light(hdr10_at(frame, x, y), expected, 0.0f, 2.5f / 1023) ? 1 : 0;
    }
  }
  return n;
}

void run_game_space(const std::wstring& dll) {
  const std::wstring file = settings_file_of(dll);
  DeleteFileW(file.c_str());
  display_in_hdr();
  chains_take_any_space();
  const bool beside = layers::on;
  const std::unique_ptr<Game> made = beside ? std::make_unique<Game>(Game::WindowFirst{}) : std::make_unique<Game>(false);
  Game& game = *made;
  GraceUi grace;
  if (beside) {
    lay_layers();
  } else {
    game.reformat(DXGI_FORMAT_R10G10B10A2_UNORM);
    frames(game, 5);
  }
  if (!grace.load(dll)) {
    fatal("graceui.dll did not load, or lacks the test exports");
  }
  if (beside) {
    wait_beside(grace);
    game.start_graphics(false);
  }
  start_host(game, grace);
  grace.set_panel(1);
  until_atlas(game, grace);
  const Light direct{kPanel.r / 255.0f, kPanel.g / 255.0f, kPanel.b / 255.0f};
  const Light in_pq = hdr10_of(kPanel, 203.0f);
  // Frames until the path is `path`, and the panel's pixels in its colour on the last.
  const auto settles = [&](std::uint32_t path, Light expected, int& pixels) {
    GraceUiTestState state = grace.state();
    for (int i = 0; i < 100 && (state.hdr_path != path || state.buffer_format != DXGI_FORMAT_R10G10B10A2_UNORM); ++i) {
      game.frame(kPresent, PresentWith::present);
      Sleep(10);
      state = grace.state();
    }
    frames(game, 3);
    pixels = panel_in(game.frame_and_read(kPresent, PresentWith::present), expected);
    return grace.state().hdr_path == path && pixels > 9000;
  };
  int pixels = 0;
  if (!beside) {
    const bool by_display = settles(GRACEUI_TEST_HDR_HDR10, in_pq, pixels);
    const std::string doubt = compatibility_says(game, grace, "The menu's colours", "warn: GraceUI could not hear");
    check(by_display && grace.times_logged("display in HDR; the game's picture: not known") == 1 &&
              doubt.rfind("warn: GraceUI could not hear", 0) == 0,
          "game space: a swap chain older than GraceUI, with no word",
          "by the display, HDR10; the panel in PQ on %d pixels; Compatibility says \"%s\"", pixels, doubt.c_str());
    const HRESULT said = game.name_space(DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709);
    const bool sdr = settles(GRACEUI_TEST_HDR_DIRECT, direct, pixels);
    const std::string shown = compatibility_says(game, grace, "The menu in the game", "pass: ");
    const std::string sure = compatibility_says(game, grace, "The menu's colours", "pass: The game's picture is in SDR");
    check(SUCCEEDED(said) && sdr && grace.times_logged("the game's picture is SDR now, by its own word") == 1 &&
              shown.rfind("pass: ", 0) == 0 && sure.rfind("pass: The game's picture is in SDR", 0) == 0,
          "game space: the game says SDR",
          "drawn directly; the panel in its own colour on %d pixels; Compatibility says \"%s\", \"%s\"", pixels,
          shown.c_str(), sure.c_str());
    game.name_space(DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020);
    const bool hdr = settles(GRACEUI_TEST_HDR_HDR10, in_pq, pixels);
    check(hdr && grace.times_logged("the game's picture is HDR10 now, by its own word") == 1,
          "game space: the game says HDR10", "composited; the panel in PQ on %d pixels", pixels);
  }
  // A swap chain made while GraceUI listens, of which nothing is said: SDR, by DXGI's rule. (Without another mod, once the
  // hook is older than any swap chain it could have missed.)
  const ULONGLONG until = GetTickCount64() + (beside ? 200 : 3500);
  while (GetTickCount64() < until) {
    game.frame(kPresent, PresentWith::present);
    Sleep(10);
  }
  game.destroy_swap_chain();
  game.create_swap_chain();
  game.reformat(DXGI_FORMAT_R10G10B10A2_UNORM);
  const bool silent = settles(GRACEUI_TEST_HDR_DIRECT, direct, pixels);
  check(silent && (!beside || grace.state().hdr_composites == 0),
        "game space: a new swap chain, with no word", "drawn directly, for SDR; the panel in its own colour on %d pixels",
        pixels);
  game.name_space(DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020);
  const bool hdr = settles(GRACEUI_TEST_HDR_HDR10, in_pq, pixels);
  check(hdr && grace.state().render_off == 0 && g_spaces_named == (beside ? 1 : 3) &&
            grace.times_logged("MinHook refused") == 0,
        "game space: and then HDR10", "composited; the panel in PQ on %d pixels",
        pixels);
  grace.print_log();
  DeleteFileW(file.c_str());
}

// The owner's start of 2026-12-25 (G52, D468): the game makes its swap chain in the very tenths of a second in which
// GraceUI reads its functions and hooks them, and shows its first frame soon after, long before any time could tell a
// swap chain that GraceUI watched from its making from an older one. `Made::reading`: while GraceUI makes its own device
// and swap chain to read them from; `Made::hooked`: just after its hooks. The game says nothing (SDR, on a display in
// HDR), or `in_hdr`, names HDR10 the moment its swap chain is there (on a display not in HDR, so that only the game's
// word can say it). `by_mod`: the game says nothing, and a mod that made the swap chain for it has named HDR10 before
// the game had it (D475).
enum class MadeWhile { reading, hooked };

void run_game_space_start(const std::wstring& dll, MadeWhile when, bool in_hdr, bool by_mod = false) {
  const std::wstring file = settings_file_of(dll);
  DeleteFileW(file.c_str());
  if (!in_hdr) {
    display_in_hdr();
  }
  chains_take_any_space();
  if (by_mod) {
    layers::write_naming_factory();
  }
  Game game(Game::WindowFirst{});
  game.start_graphics(false, false);  // its device and all but its swap chain
  GraceUi grace;
  if (!grace.load(dll) || grace.table() == nullptr) {  // the first request starts GraceUI
    fatal("graceui.dll did not load, or lacks the test exports");
  }
  const std::uint32_t wanted = when == MadeWhile::reading ? 4 : 7;
  const ULONGLONG give_up = GetTickCount64() + 30000;
  while (grace.init_step() < wanted && GetTickCount64() < give_up) {
    SwitchToThread();
  }
  const std::uint32_t before = grace.init_step();
  const ULONGLONG called = GetTickCount64();
  game.create_swap_chain();
  const ULONGLONG held = GetTickCount64() - called;
  const std::uint32_t factory_hooks = grace.input().factory_hooks;
  if (in_hdr && !by_mod) {
    game.name_space(DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020);
  }
  game.reformat(DXGI_FORMAT_R10G10B10A2_UNORM);
  start_host(game, grace);
  grace.set_panel(1);
  until_atlas(game, grace);
  const Light direct{kPanel.r / 255.0f, kPanel.g / 255.0f, kPanel.b / 255.0f};
  const std::uint32_t path = in_hdr ? GRACEUI_TEST_HDR_HDR10 : GRACEUI_TEST_HDR_DIRECT;
  frames(game, 5);
  const int pixels = panel_in(game.frame_and_read(kPresent, PresentWith::present), in_hdr ? hdr10_of(kPanel, 203.0f) : direct);
  const bool said = grace.times_logged(in_hdr ? "the game's picture: HDR10" : "the game's picture: SDR") == 1;
  check(before == wanted && factory_hooks >= 2 && grace.state().hdr_path == path && pixels > 9000 && said &&
            grace.state().buffer_format == DXGI_FORMAT_R10G10B10A2_UNORM && grace.state().render_off == 0 &&
            grace.times_logged("its colour space is followed from there") == 1,
        by_mod                       ? "game space at the start: a mod's word, inside the call that makes it"
        : when == MadeWhile::reading ? "game space at the start: made while GraceUI reads its functions"
                                   : "game space at the start: made just after GraceUI's hooks",
        "%s: %s; the panel in its colour on %d pixels; at step %u, the factory's hooks %u, the call held %llu ms",
        by_mod ? "HDR10 named by the mod" : in_hdr ? "HDR10 named at once" : "with no word",
        grace.state().hdr_path == GRACEUI_TEST_HDR_DIRECT ? "drawn for SDR" : "drawn for HDR10", pixels, before,
        factory_hooks, static_cast<unsigned long long>(held));
  grace.print_log();
  DeleteFileW(file.c_str());
}

// The same start beside a mod that stands in D3D12CreateDevice (D471), as the owner's beside ERSS: GraceUI reads its
// functions from the first swap chain made on the game's window, so that one was there before SetColorSpace1 was
// hooked, and the one shown is made within a tenth of a second of it. `generator`: the game holds stand-ins, and the
// swap chain shown is the generator's.
void run_game_space_beside(const std::wstring& dll, bool generator, bool in_hdr) {
  const std::wstring file = settings_file_of(dll);
  DeleteFileW(file.c_str());
  if (!in_hdr) {
    display_in_hdr();
  }
  chains_take_any_space();
  layers::on = generator;
  Game game(Game::WindowFirst{});
  if (generator) {
    lay_layers();
  } else if (!lay_device_layer()) {
    fatal("no jump could be laid over D3D12CreateDevice");
  }
  GraceUi grace;
  if (!grace.load(dll)) {
    fatal("graceui.dll did not load, or lacks the test exports");
  }
  wait_beside(grace);
  const std::uint32_t before = grace.init_step();
  game.start_graphics(false, false);
  const ULONGLONG called = GetTickCount64();
  game.create_swap_chain();
  const ULONGLONG held = GetTickCount64() - called;
  if (in_hdr) {
    game.name_space(DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020);
  }
  game.reformat(DXGI_FORMAT_R10G10B10A2_UNORM);
  start_host(game, grace);
  grace.set_panel(1);
  until_atlas(game, grace);
  const Light direct{kPanel.r / 255.0f, kPanel.g / 255.0f, kPanel.b / 255.0f};
  const std::uint32_t path = in_hdr ? GRACEUI_TEST_HDR_HDR10 : GRACEUI_TEST_HDR_DIRECT;
  frames(game, 5);
  const Light expected = in_hdr ? hdr10_of(kPanel, 203.0f) : direct;
  const int pixels = panel_in(game.frame_and_read(kPresent, PresentWith::present), expected);
  const GraceUiTestState state = grace.state();
  const bool said = grace.times_logged(in_hdr ? "the game's picture: HDR10" : "the game's picture: SDR") >= 1 &&
                    grace.times_logged("the game's picture: not known") == 0;
  check(before == 8 && state.hdr_path == path && pixels > 9000 && said &&
            state.buffer_format == DXGI_FORMAT_R10G10B10A2_UNORM && state.render_off == 0 && held < 1000,
        generator ? "game space at the start: beside a frame generator" : "game space at the start: beside a mod",
        "%s: %s; the panel in its colour on %d pixels; at step %u, the call took %llu ms",
        in_hdr ? "HDR10 named at once" : "with no word",
        state.hdr_path == GRACEUI_TEST_HDR_DIRECT ? "drawn for SDR" : "drawn for HDR10", pixels, before,
        static_cast<unsigned long long>(held));
  grace.print_log();
  DeleteFileW(file.c_str());
}

// ---- A mod's pictures (ABI 1.17, D369; proposal 0021 §3): captures of the game's frame, kept in GraceUI's store. On a
// 1600 by 600 frame of one colour: the whole frame, then a crop holding a patch of another colour; with the menu open,
// a picture without it; the busy and refused answers; forget by prefix; a hook laid over Present after GraceUI's,
// which makes a capture `overlaid`; the Pictures switch on the Mods page, from the menu; and the float and 10-bit
// buffers of the HDR path, whose pictures are what grace-pictures' arithmetic makes of the frame's texels.

std::wstring pictures_folder_of(const std::wstring& dll, const char* id) {
  const std::size_t slash = dll.find_last_of(L"\\/");
  std::wstring out = (slash == std::wstring::npos ? std::wstring() : dll.substr(0, slash + 1)) + L"user\\pictures\\";
  for (const char* c = id; *c != '\0'; ++c) {
    out.push_back(static_cast<wchar_t>(*c));
  }
  return out;
}

std::wstring picture_file(const std::wstring& folder, const char* key, const wchar_t* ending) {
  std::wstring out = folder + L"\\";
  for (const char* c = key; *c != '\0'; ++c) {
    out.push_back(static_cast<wchar_t>(*c));
  }
  return out + ending;
}

bool file_there(const std::wstring& path) { return GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES; }

GraceUiStatus ask_capture(const GraceUiApi1* table, GraceUiConsumer me, const char* key,
                          const grace::pictures::Crop* crop, std::uint64_t& ticket) {
  GraceUiCaptureRequest request{};
  request.size = sizeof request;
  request.key = key;
  request.key_length = std::strlen(key);
  if (crop != nullptr) {
    request.flags = GRACEUI_CAPTURE_CROP;
    request.crop_x = crop->x;
    request.crop_y = crop->y;
    request.crop_w = crop->w;
    request.crop_h = crop->h;
  }
  ticket = 0;
  return table->capture(me, &request, &ticket);
}

// The mod's captures' ends, polled while the game presents `clear` (and `patch`), until `count` have come or 600
// frames have passed; with `present` false, the game presents nothing meanwhile (a hook is laid over Present).
std::vector<GraceUiEvent> capture_ends(Game& game, const GraceUiApi1* table, GraceUiConsumer me, std::size_t count,
                                       Colour clear, const Patch* patch = nullptr, bool present = true) {
  std::vector<GraceUiEvent> ends;
  char buffer[4096];
  for (int i = 0; i < 600 && ends.size() < count; ++i) {
    for (int polls = 0; polls < 64; ++polls) {
      GraceUiEvent event{};
      event.size = sizeof event;
      event.frame = buffer;
      event.frame_capacity = sizeof buffer;
      if (table->poll(me, &event) != GRACEUI_OK || event.kind == GRACEUI_EVENT_NONE) {
        break;
      }
      if (event.kind == GRACEUI_EVENT_CAPTURED) {
        ends.push_back(event);
      }
    }
    if (present) {
      game.frame(clear, PresentWith::present, patch);
    } else {
      pump_messages();
    }
    Sleep(5);
  }
  return ends;
}

// The thumbnail of `key` read back; how many of its pixels are not within `tolerance` of `want`, in `misses` (all of
// them when it cannot be read).
bool thumb_of(const std::wstring& folder, const char* key, Colour want, int tolerance, std::size_t& misses,
              std::string& seen) {
  const std::vector<unsigned char> bytes = read_file(picture_file(folder, key, L".thumb"));
  grace::pictures::Image thumb;
  misses = grace::pictures::kThumbSide * grace::pictures::kThumbSide;
  if (!grace::pictures::decode_thumb(bytes.data(), bytes.size(), thumb)) {
    seen = "NOT READ";
    return false;
  }
  misses = 0;
  for (std::size_t i = 0; i < thumb.rgb.size(); i += 3) {
    const bool close = std::abs(thumb.rgb[i] - want.r) <= tolerance && std::abs(thumb.rgb[i + 1] - want.g) <= tolerance &&
                      std::abs(thumb.rgb[i + 2] - want.b) <= tolerance;
    misses += close ? 0 : 1;
  }
  const std::size_t middle = (static_cast<std::size_t>(48) * grace::pictures::kThumbSide + 48) * 3;
  char text[48];
  std::snprintf(text, sizeof text, "%u,%u,%u", thumb.rgb[middle], thumb.rgb[middle + 1], thumb.rgb[middle + 2]);
  seen = text;
  return true;
}

bool jpeg_there(const std::wstring& folder, const char* key) {
  const std::vector<unsigned char> bytes = read_file(picture_file(folder, key, L".jpg"));
  return bytes.size() > 100 && bytes[0] == 0xFF && bytes[1] == 0xD8 && bytes[bytes.size() - 2] == 0xFF &&
         bytes[bytes.size() - 1] == 0xD9;
}

// A JPEG's size, from its frame header (SOF0 to SOF2), once its start and end markers are where they should be; false
// for bytes that are not one.
bool jpeg_size(const std::vector<std::uint8_t>& bytes, std::uint32_t& width, std::uint32_t& height) {
  width = 0;
  height = 0;
  if (bytes.size() < 100 || bytes[0] != 0xFF || bytes[1] != 0xD8 || bytes[bytes.size() - 2] != 0xFF ||
      bytes[bytes.size() - 1] != 0xD9) {
    return false;
  }
  std::size_t at = 2;
  while (at + 9 < bytes.size() && bytes[at] == 0xFF) {
    const std::uint8_t marker = bytes[at + 1];
    const std::size_t length = (static_cast<std::size_t>(bytes[at + 2]) << 8) | bytes[at + 3];
    if (marker >= 0xC0 && marker <= 0xC2) {
      height = (static_cast<std::uint32_t>(bytes[at + 5]) << 8) | bytes[at + 6];
      width = (static_cast<std::uint32_t>(bytes[at + 7]) << 8) | bytes[at + 8];
      return width != 0 && height != 0;
    }
    at += 2 + length;
  }
  return false;
}

std::size_t files_in(const std::wstring& folder) {
  std::error_code ignored;
  std::size_t count = 0;
  for (std::filesystem::directory_iterator it(folder, ignored), end; !ignored && it != end; it.increment(ignored)) {
    ++count;
  }
  return count;
}

// What the capture pass makes of a frame cleared to `c` (as the harness clears: c / 255 per channel, a 10-bit buffer
// holding the nearest of 1023 steps), by grace-pictures' own arithmetic.
Colour expected_picture(Colour c, grace::pictures::Source source, float paper_white, bool ten_bits) {
  const auto stored = [&](std::uint8_t v) {
    const float f = static_cast<float>(v) / 255.0f;
    return ten_bits ? std::round(f * 1023.0f) / 1023.0f : f;
  };
  const grace::pictures::Rgb out = grace::pictures::picture_of(grace::pictures::decoded(
      {stored(c.r), stored(c.g), stored(c.b)}, source, grace::pictures::source_factor(source, paper_white)));
  const auto byte = [](float v) { return static_cast<std::uint8_t>(std::lround(std::clamp(v, 0.0f, 1.0f) * 255.0f)); };
  return {byte(out.r), byte(out.g), byte(out.b)};
}

// The Pictures table's row for mod `id`: its switch's word, or "" without a row.
std::string pictures_word(const grace::protocol::Json& body, const char* id, std::string* kept = nullptr,
                          std::string* read = nullptr) {
  if (!body.is_object() || !body.contains("rows") || !body["rows"].is_array()) {
    return {};
  }
  for (const grace::protocol::Json& row : body["rows"]) {
    if (row.value("id", std::string()) == id) {
      if (kept != nullptr) {
        *kept = row.value("kept", std::string());
      }
      if (read != nullptr) {
        *read = row.value("read", std::string());
      }
      return row.value("pictures", std::string());
    }
  }
  return {};
}

// ---- A kept picture in the mod's own panels (ABI 1.23, D434; proposal 0022).

GraceUiStatus ask_shown(const GraceUiApi1* table, GraceUiConsumer me, const char* key, std::uint32_t side,
                        std::uint64_t& texture) {
  GraceUiPictureRequest request{};
  request.size = sizeof request;
  request.longest_side = side;
  request.key = key;
  request.key_length = std::strlen(key);
  texture = 0;
  return table->show_picture(me, &request, &texture);
}

GraceUiStatus ask_kept(const GraceUiApi1* table, GraceUiConsumer me, const char* key, std::uint32_t flags,
                       std::uint64_t& ticket) {
  GraceUiCaptureRequest request{};
  request.size = sizeof request;
  request.flags = flags;
  request.key = key;
  request.key_length = std::strlen(key);
  ticket = 0;
  return table->capture(me, &request, &ticket);
}

// What the mod is told of its picture, polled while the game presents `clear`, for at most `most` frames.
std::vector<GraceUiEvent> shown_words(Game& game, const GraceUiApi1* table, GraceUiConsumer me, Colour clear,
                                      std::size_t count = 1, int most = 400) {
  std::vector<GraceUiEvent> words;
  char buffer[4096];
  for (int i = 0; i < most && words.size() < count; ++i) {
    for (int polls = 0; polls < 64; ++polls) {
      GraceUiEvent event{};
      event.size = sizeof event;
      event.frame = buffer;
      event.frame_capacity = sizeof buffer;
      if (table->poll(me, &event) != GRACEUI_OK || event.kind == GRACEUI_EVENT_NONE) {
        break;
      }
      if (event.kind == GRACEUI_EVENT_PICTURE) {
        words.push_back(event);
      }
    }
    game.frame(clear, PresentWith::present);
    Sleep(5);
  }
  return words;
}

// The mod's panel, 400 by 150 pixels, filled with its picture whole.
GraceUiStatus picture_quad(const GraceUiApi1* table, GraceUiConsumer me, std::uint64_t panel, std::uint64_t texture) {
  const GraceUiDrawVert vertices[4] = {{0.0f, 0.0f, 0.0f, 0.0f, 0xFFFFFFFFu},
                                       {400.0f, 0.0f, 1.0f, 0.0f, 0xFFFFFFFFu},
                                       {400.0f, 150.0f, 1.0f, 1.0f, 0xFFFFFFFFu},
                                       {0.0f, 150.0f, 0.0f, 1.0f, 0xFFFFFFFFu}};
  const std::uint16_t indices[6] = {0, 1, 2, 0, 2, 3};
  GraceUiDrawCommand command{};
  command.clip_x1 = 400.0f;
  command.clip_y1 = 150.0f;
  command.texture = texture;
  command.vertex_count = 4;
  command.index_count = 6;
  GraceUiDrawList list{};
  list.size = sizeof list;
  list.vertex_count = 4;
  list.index_count = 6;
  list.command_count = 1;
  list.command_size = sizeof command;
  list.vertices = vertices;
  list.indices = indices;
  list.commands = &command;
  return table->submit(me, panel, &list);
}

void run_panel_picture(const std::wstring& dll) {
  const std::wstring folder = pictures_folder_of(dll, "portrait-mod");
  std::error_code ignored;
  std::filesystem::remove_all(folder, ignored);
  constexpr Colour kA{200, 90, 40};
  constexpr Colour kB{40, 160, 120};
  constexpr Colour kGround{30, 30, 34};
  // What an earlier session left: a picture whole; one with a damaged panel's file; a panel's file with no JPEG, as one
  // that could not be deleted when its picture was forgotten; and a part of a process that ended as it wrote.
  std::filesystem::create_directories(folder, ignored);
  const auto leave = [&](const char* name, const wchar_t* ending, const std::vector<std::uint8_t>& bytes) {
    std::ofstream(std::filesystem::path(picture_file(folder, name, ending)), std::ios::binary)
        .write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
  };
  grace::pictures::Image earlier;
  earlier.width = 512;
  earlier.height = 192;
  for (int y = 0; y < 192; ++y) {
    for (int x = 0; x < 512; ++x) {
      const Colour c = x < 256 ? kB : kA;
      earlier.rgb.insert(earlier.rgb.end(), {static_cast<std::uint8_t>(c.r), static_cast<std::uint8_t>(c.g),
                                             static_cast<std::uint8_t>(c.b)});
    }
  }
  const std::vector<std::uint8_t> earlier_jpeg = grace::pictures::encode_jpeg(earlier);
  const std::vector<std::uint8_t> earlier_panel = grace::pictures::encode_panel(earlier);
  std::vector<std::uint8_t> damaged = earlier_panel;
  damaged[5000] ^= 1;
  leave("p.old", L".jpg", earlier_jpeg);
  leave("p.old", L".panel", earlier_panel);
  leave("p.bad", L".jpg", earlier_jpeg);
  leave("p.bad", L".panel", damaged);
  leave("p.stray", L".panel", earlier_panel);
  leave("p.cut", L".panel.part", damaged);
  Game game(false, 1600, 600);
  GraceUi grace;
  if (!grace.load(dll)) {
    fatal("graceui.dll did not load, or lacks the test exports");
  }
  const GraceUiApi1* table = grace.table();
  if (table == nullptr || !GRACEUI_API1_COVERS(table, show_picture)) {
    fatal("no table, or one without ABI 1.23's slot");
  }
  const Connected portrait = connect(
      table, request_for("portrait-mod", GRACEUI_VERSION_PACK(0, 2, 161), "Portrait mod", "panels panel-picture"));
  GraceUiConnectRequest older_request = request_for("older-mod", GRACEUI_VERSION_PACK(0, 2, 152), "Older Mod", "");
  older_request.abi_minor = 22;
  const Connected older = connect(table, older_request);
  const GraceUiConsumer me = portrait.answer.consumer;
  const HarnessMod mod{table, me, 0};
  std::uint64_t panel = 0;
  const GraceUiStatus made = mod.panel(GRACEUI_LAYER_HUD, GRACEUI_ANCHOR_TOP_LEFT, 100, 100, 400, 150, 0, panel);
  const GraceUiStatus seen = table->show_panel(me, panel);
  start_host(game, grace);
  until_atlas(game, grace);
  frames(game, 5);
  // The panel's two halves' middles, and whether the panel draws nothing there.
  const auto halves = [&](Colour left, Colour right, std::string& why) {
    const Frame frame = game.frame_and_read(kGround, PresentWith::present);
    why = describe(frame.at(200, 175)) + " and " + describe(frame.at(400, 175));
    return close_to(frame.at(200, 175), left, 4) && close_to(frame.at(400, 175), right, 4);
  };

  // 1. Kept for a panel, and shown: the texture's id at once, a list with it taken at once and drawing nothing, then
  // ready with the size asked; copied to the GPU once, however long it is drawn.
  const Patch half{{800, 0, 1600, 600}, kB};
  std::uint64_t ticket = 0;
  const GraceUiStatus asked = ask_kept(table, me, "p.one", GRACEUI_CAPTURE_PANEL, ticket);
  const std::vector<GraceUiEvent> taken = capture_ends(game, table, me, 1, kA, &half);
  const std::uint32_t before = grace.state().panel_picture_uploads;
  std::uint64_t texture = 0;
  const GraceUiStatus shown = ask_shown(table, me, "p.one", 256, texture);
  const GraceUiStatus listed = picture_quad(table, me, panel, texture);
  const std::vector<GraceUiEvent> ready = shown_words(game, table, me, kGround);
  std::string why;
  const bool drawn = halves(kA, kB, why);
  frames(game, 90);
  const std::uint32_t uploads = grace.state().panel_picture_uploads - before;
  check(portrait.status == GRACEUI_OK && made == GRACEUI_OK && seen == GRACEUI_OK && asked == GRACEUI_OK &&
            taken.size() == 1 && taken[0].capture_status == GRACEUI_CAPTURE_OK &&
            file_there(picture_file(folder, "p.one", L".panel")) && jpeg_there(folder, "p.one") &&
            shown == GRACEUI_OK && texture != 0 && listed == GRACEUI_OK && ready.size() == 1 &&
            ready[0].picture_status == GRACEUI_PICTURE_READY && ready[0].picture_width == 256 &&
            ready[0].picture_height == 96 && drawn && uploads == 1 && grace.state().panel_pictures_drawn == 1,
        "panel picture: kept, asked, drawn",
        "captured %u, %zu ends (status %u), its pixels %s; asked %u, its list %u; %zu words (status %u, %ux%u); drawn "
        "%s; %u uploads after 90 frames more",
        asked, taken.size(), taken.empty() ? 0u : taken[0].capture_status,
        file_there(picture_file(folder, "p.one", L".panel")) ? "kept" : "MISSING", shown, listed, ready.size(),
        ready.empty() ? 0u : ready[0].picture_status, ready.empty() ? 0u : ready[0].picture_width,
        ready.empty() ? 0u : ready[0].picture_height, why.c_str(), uploads);

  // 2. Another asked: the same id, the first gone at once, the second drawn by the list submitted before; one upload
  // more. The key captured again while it is shown changes nothing until the next ask.
  std::uint64_t second_ticket = 0;
  ask_kept(table, me, "p.two", GRACEUI_CAPTURE_PANEL, second_ticket);
  const std::vector<GraceUiEvent> second_end = capture_ends(game, table, me, 1, kB);
  std::uint64_t second_texture = 0;
  const GraceUiStatus second = ask_shown(table, me, "p.two", 0, second_texture);
  const std::vector<GraceUiEvent> second_ready = shown_words(game, table, me, kGround);
  const bool second_drawn = halves(kB, kB, why);
  ask_kept(table, me, "p.two", GRACEUI_CAPTURE_PANEL, second_ticket);
  const std::vector<GraceUiEvent> replaced = capture_ends(game, table, me, 1, kA);
  frames(game, 30);
  std::string why_same;
  const bool same = halves(kB, kB, why_same);
  const std::uint32_t second_uploads = grace.state().panel_picture_uploads - before;
  ask_shown(table, me, "p.two", 0, second_texture);
  const std::vector<GraceUiEvent> newest = shown_words(game, table, me, kGround);
  std::string why_newest;
  const bool newest_drawn = halves(kA, kA, why_newest);
  check(second == GRACEUI_OK && second_texture == texture && second_end.size() == 1 && second_ready.size() == 1 &&
            second_ready[0].picture_status == GRACEUI_PICTURE_READY && second_ready[0].picture_width == 512 &&
            second_ready[0].picture_height == 192 && second_drawn && replaced.size() == 1 && same &&
            second_uploads == 2 && newest.size() == 1 && newest_drawn &&
            grace.state().panel_picture_uploads - before == 3 && grace.state().panel_pictures_drawn == 1,
        "panel picture: another, and a key taken again",
        "asked %u, the same id %s; %zu words (status %u, %ux%u), drawn %s; taken again, still %s; %u uploads, then "
        "asked again %s",
        second, second_texture == texture ? "yes" : "NO", second_ready.size(),
        second_ready.empty() ? 0u : second_ready[0].picture_status,
        second_ready.empty() ? 0u : second_ready[0].picture_width,
        second_ready.empty() ? 0u : second_ready[0].picture_height, why.c_str(), why_same.c_str(), second_uploads,
        why_newest.c_str());

  // 3. Not there: no such key, one kept without the flag, a key captured again without it, a damaged file, a file with no
  // picture, which is deleted with the part. One of an earlier session is there.
  std::uint64_t other = 0;
  std::vector<std::uint32_t> words;
  const auto word_of = [&](const char* key) {
    std::uint64_t id = 0;
    if (ask_shown(table, me, key, 0, id) != GRACEUI_OK || id != texture) {
      return 100u;
    }
    const std::vector<GraceUiEvent> said = shown_words(game, table, me, kGround);
    return said.size() == 1 ? said[0].picture_status : 200u;
  };
  words.push_back(word_of("p.none"));
  ask_kept(table, me, "p.plain", 0, other);
  capture_ends(game, table, me, 1, kA);
  words.push_back(word_of("p.plain"));
  std::string why_none;
  const bool none_drawn = halves(kGround, kGround, why_none);
  words.push_back(word_of("p.old"));
  std::string why_old;
  const bool old_drawn = halves(kB, kA, why_old);
  words.push_back(word_of("p.bad"));
  ask_kept(table, me, "p.two", 0, other);
  capture_ends(game, table, me, 1, kA);
  const bool two_gone = !file_there(picture_file(folder, "p.two", L".panel"));
  words.push_back(word_of("p.two"));
  words.push_back(word_of("p.stray"));
  const bool swept = !file_there(picture_file(folder, "p.stray", L".panel")) &&
                     !file_there(picture_file(folder, "p.cut", L".panel.part")) && jpeg_there(folder, "p.old");
  check(words == std::vector<std::uint32_t>{GRACEUI_PICTURE_NOT_THERE, GRACEUI_PICTURE_NOT_THERE,
                                            GRACEUI_PICTURE_READY, GRACEUI_PICTURE_NOT_THERE,
                                            GRACEUI_PICTURE_NOT_THERE, GRACEUI_PICTURE_NOT_THERE} &&
            none_drawn && old_drawn && two_gone && swept,
        "panel picture: not there, and one of an earlier session",
        "no such key %u, kept without the flag %u (the panel %s), an earlier session's %u (%s), damaged %u, taken "
        "again without the flag %u (its pixels gone %s), a file with no picture %u (it and a part deleted %s)",
        words[0], words[1], why_none.c_str(), words[2], why_old.c_str(), words[3], words[4], two_gone ? "yes" : "NO",
        words[5], swept ? "yes" : "NO");

  // 4. Forgotten while shown: gone, its file with it, and nothing drawn; let go: nothing drawn and nothing told.
  word_of("p.one");
  const GraceUiStatus forgot = table->forget_pictures(me, "p.on", 4);
  const std::vector<GraceUiEvent> gone = shown_words(game, table, me, kGround);
  const bool forgot_drawn = halves(kGround, kGround, why);
  const bool forgot_files = !file_there(picture_file(folder, "p.one", L".panel")) &&
                            !file_there(picture_file(folder, "p.one", L".jpg"));
  leave("p.one", L".panel", earlier_panel);  // as if it could not have been deleted
  const std::uint32_t still = word_of("p.one");
  word_of("p.old");
  std::uint64_t let = 0;
  const GraceUiStatus let_go = ask_shown(table, me, "", 0, let);
  const std::vector<GraceUiEvent> untold = shown_words(game, table, me, kGround, 1, 40);
  std::string why_let;
  const bool let_drawn = halves(kGround, kGround, why_let);
  check(forgot == GRACEUI_OK && gone.size() == 1 && gone[0].picture_status == GRACEUI_PICTURE_GONE && forgot_drawn &&
            forgot_files && still == GRACEUI_PICTURE_NOT_THERE && let_go == GRACEUI_OK && let == texture &&
            untold.empty() && let_drawn && grace.state().panel_pictures_drawn == 0,
        "panel picture: forgotten, and let go",
        "forget %u, %zu words (status %u), the panel %s; a file left of it %u; let go %u, %zu words, the panel %s; %u "
        "drawn",
        forgot, gone.size(), gone.empty() ? 0u : gone[0].picture_status, why.c_str(), still, let_go, untold.size(), why_let.c_str(),
        grace.state().panel_pictures_drawn);

  // 5. Refused: a key or a side that is not valid, null arguments, a mod built before ABI 1.23, and a list of another
  // mod's with this one's picture. A disconnect lets the picture go, and another mod is given its place.
  std::uint64_t unused = 0;
  const GraceUiStatus upper = ask_shown(table, me, "Bad", 0, unused);
  const GraceUiStatus slight = ask_shown(table, me, "p.old", 15, unused);
  const GraceUiStatus nothing = table->show_picture(me, nullptr, &unused);
  const GraceUiStatus old_ask = ask_shown(table, older.answer.consumer, "p.old", 0, unused);
  const GraceUiStatus old_capture = ask_kept(table, older.answer.consumer, "o", GRACEUI_CAPTURE_PANEL, unused);
  const HarnessMod other_mod{table, older.answer.consumer, 0};
  std::uint64_t other_panel = 0;
  other_mod.panel(GRACEUI_LAYER_HUD, GRACEUI_ANCHOR_TOP_LEFT, 0, 0, 400, 150, 0, other_panel);
  const GraceUiStatus not_its = picture_quad(table, older.answer.consumer, other_panel, texture);
  word_of("p.old");
  const std::uint32_t with = grace.state().panel_pictures_drawn;
  const GraceUiStatus left = table->disconnect(me);
  frames(game, 60);
  const std::uint32_t without = grace.state().panel_pictures_drawn;
  const Connected next = connect(
      table, request_for("next-mod", GRACEUI_VERSION_PACK(0, 2, 161), "Next mod", "panels panel-picture"));
  std::uint64_t next_texture = 0;
  const GraceUiStatus next_ask = ask_shown(table, next.answer.consumer, "p.old", 0, next_texture);
  const std::vector<GraceUiEvent> next_word = shown_words(game, table, next.answer.consumer, kGround);
  check(upper == GRACEUI_REFUSED && slight == GRACEUI_REFUSED && nothing == GRACEUI_REFUSED &&
            old_ask == GRACEUI_REFUSED && old_capture == GRACEUI_REFUSED && not_its == GRACEUI_REFUSED && with == 1 &&
            left == GRACEUI_OK && without == 0 && next_ask == GRACEUI_OK && next_texture == texture &&
            next_word.size() == 1 && next_word[0].picture_status == GRACEUI_PICTURE_NOT_THERE,
        "panel picture: refused, and a mod that goes",
        "a capital %u, a side of 15 %u, no request %u, a mod of ABI 1.22 %u and its capture %u, another mod's list %u; "
        "drawn %u, then %u after its mod went (%u); the next mod's ask %u, in the same place %s, told %u",
        upper, slight, nothing, old_ask, old_capture, not_its, with, without, left, next_ask,
        next_texture == texture ? "yes" : "NO", next_word.empty() ? 0u : next_word[0].picture_status);
}

void run_pictures(const std::wstring& dll) {
  using grace::protocol::Json;
  namespace pic = grace::pictures;
  g_keep_settings = true;
  const std::wstring file = settings_file_of(dll);
  CreateDirectoryW(file.substr(0, file.find_last_of(L'\\')).c_str(), nullptr);
  const HANDLE out =
      CreateFileW(file.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  const std::string kept_text = "{\"values\": {\"ui.hdr\": \"on\", \"ui.paper_white_nits\": 160}}";
  DWORD written = 0;
  if (out != INVALID_HANDLE_VALUE) {
    WriteFile(out, kept_text.data(), static_cast<DWORD>(kept_text.size()), &written, nullptr);
    CloseHandle(out);
  }
  const std::wstring folder = pictures_folder_of(dll, "picture-taker");
  std::error_code ignored;
  std::filesystem::remove_all(folder, ignored);

  constexpr Colour kA{200, 90, 40};
  constexpr Colour kB{40, 160, 120};
  Game game(false, 1600, 600);
  const HWND window = game.window();
  cursor_into(window);
  GraceUi grace;
  if (!grace.load(dll)) {
    fatal("graceui.dll did not load, or lacks the test exports");
  }
  const GraceUiApi1* table = grace.table();
  if (table == nullptr || !GRACEUI_API1_COVERS(table, forget_pictures)) {
    fatal("no table, or one without ABI 1.17's slots");
  }
  const Connected taker =
      connect(table, request_for("picture-taker", GRACEUI_VERSION_PACK(0, 2, 136), "Picture Taker", "pictures"));
  GraceUiConnectRequest older_request = request_for("older-mod", GRACEUI_VERSION_PACK(0, 2, 129), "Older Mod", "");
  older_request.abi_minor = 16;
  const Connected older = connect(table, older_request);
  const GraceUiConsumer me = taker.answer.consumer;
  start_host(game, grace);
  until_atlas(game, grace);
  for (int i = 0; i < 5; ++i) {
    game.frame(kA, PresentWith::present);
  }

  // 1. The whole frame: 512 by 192, its JPEG and its thumbnail in the store, every thumbnail pixel the frame's colour.
  std::uint64_t whole = 0;
  const GraceUiStatus asked = ask_capture(table, me, "s1.whole", nullptr, whole);
  const std::vector<GraceUiEvent> first = capture_ends(game, table, me, 1, kA);
  std::size_t misses = 0;
  std::string seen;
  const bool read_whole = thumb_of(folder, "s1.whole", kA, 2, misses, seen);
  const Json shown = own_topic(game, grace, "graceui.pictures",
                               [](const Json& b) { return pictures_word(b, "picture-taker") == "On"; });
  std::string kept;
  const std::string word = pictures_word(shown, "picture-taker", &kept);
  check(taker.status == GRACEUI_OK && asked == GRACEUI_OK && whole != 0 && first.size() == 1 &&
            first[0].ticket == whole && first[0].capture_status == GRACEUI_CAPTURE_OK &&
            first[0].picture_width == 512 && first[0].picture_height == 192 && jpeg_there(folder, "s1.whole") &&
            read_whole && misses == 0 && word == "On" && kept.rfind("1 · ", 0) == 0,
        "pictures: the whole frame",
        "asked %u (ticket %llu); %zu ends (status %u, %ux%u); JPEG %s; thumbnail %s, %zu pixels off %u,%u,%u; the "
        "Pictures row %s, kept %s",
        asked, static_cast<unsigned long long>(whole), first.size(),
        first.empty() ? 0u : first[0].capture_status, first.empty() ? 0u : first[0].picture_width,
        first.empty() ? 0u : first[0].picture_height, jpeg_there(folder, "s1.whole") ? "written" : "MISSING",
        seen.c_str(), misses, kA.r, kA.g, kA.b, word.c_str(), kept.c_str());

  // 2. A crop holding a patch of another colour: the right half, 800 by 600, is a picture of 512 by 384, all of it B.
  const Patch half{{800, 0, 1600, 600}, kB};
  const pic::Crop right{0.5f, 0.0f, 0.5f, 1.0f};
  std::uint64_t cropped = 0;
  const GraceUiStatus asked_crop = ask_capture(table, me, "s1.crop", &right, cropped);
  const std::vector<GraceUiEvent> second = capture_ends(game, table, me, 1, kA, &half);
  const bool read_crop = thumb_of(folder, "s1.crop", kB, 2, misses, seen);
  check(asked_crop == GRACEUI_OK && second.size() == 1 && second[0].capture_status == GRACEUI_CAPTURE_OK &&
            second[0].picture_width == 512 && second[0].picture_height == 384 && read_crop && misses == 0,
        "pictures: a crop", "asked %u; %zu ends (status %u, %ux%u); thumbnail %s, %zu pixels off %u,%u,%u",
        asked_crop, second.size(), second.empty() ? 0u : second[0].capture_status,
        second.empty() ? 0u : second[0].picture_width, second.empty() ? 0u : second[0].picture_height, seen.c_str(),
        misses, kB.r, kB.g, kB.b);

  // 2b. For its bytes (ABI 1.18, D373): the whole frame at a longer side of 1,280, its JPEG handed to the mod and never
  // kept; a buffer too small answers full and keeps it, a second take is refused; the Pictures row counts it read.
  {
    const std::size_t files_before = files_in(folder);
    GraceUiCaptureRequest for_bytes{};
    for_bytes.size = sizeof for_bytes;
    for_bytes.flags = GRACEUI_CAPTURE_BYTES;
    for_bytes.longest_side = 1280;
    std::uint64_t ticket = 0;
    const GraceUiStatus asked_bytes = table->capture(me, &for_bytes, &ticket);
    const std::vector<GraceUiEvent> ends = capture_ends(game, table, me, 1, kA);
    const std::uint64_t length = ends.empty() ? 0 : ends[0].picture_bytes;
    std::uint8_t scrap[16] = {};
    std::uint64_t short_length = 0;
    const GraceUiStatus too_small = table->take_capture(me, ticket, scrap, sizeof scrap, &short_length);
    std::vector<std::uint8_t> jpeg(static_cast<std::size_t>(length));
    std::uint64_t taken_length = 0;
    const GraceUiStatus taken = table->take_capture(me, ticket, jpeg.data(), jpeg.size(), &taken_length);
    std::uint64_t twice_length = 0;
    const GraceUiStatus twice = table->take_capture(me, ticket, jpeg.data(), jpeg.size(), &twice_length);
    std::uint32_t jpeg_w = 0;
    std::uint32_t jpeg_h = 0;
    const bool is_jpeg = jpeg_size(jpeg, jpeg_w, jpeg_h);
    const std::size_t files_after = files_in(folder);
    const Json read_body = own_topic(game, grace, "graceui.pictures", [](const Json& b) {
      std::string read;
      pictures_word(b, "picture-taker", nullptr, &read);
      return read == "1";
    });
    std::string kept_now;
    std::string read_now;
    pictures_word(read_body, "picture-taker", &kept_now, &read_now);
    check(asked_bytes == GRACEUI_OK && ticket != 0 && ends.size() == 1 && ends[0].ticket == ticket &&
              ends[0].capture_status == GRACEUI_CAPTURE_OK && ends[0].picture_width == 1280 &&
              ends[0].picture_height == 480 && length > 100 && too_small == GRACEUI_FULL && short_length == length &&
              taken == GRACEUI_OK && taken_length == length && is_jpeg && jpeg_w == 1280 && jpeg_h == 480 &&
              twice == GRACEUI_REFUSED && files_after == files_before && read_now == "1" &&
              kept_now.rfind("2 · ", 0) == 0,
          "pictures: for its bytes",
          "asked %u (ticket %llu); %zu ends (status %u, %ux%u, %llu bytes); a 16-byte buffer %u (%llu); taken %u "
          "(%llu), a JPEG %s of %ux%u; again %u; files %zu then %zu; read %s, kept %s",
          asked_bytes, static_cast<unsigned long long>(ticket), ends.size(), ends.empty() ? 0u : ends[0].capture_status,
          ends.empty() ? 0u : ends[0].picture_width, ends.empty() ? 0u : ends[0].picture_height,
          static_cast<unsigned long long>(length), too_small, static_cast<unsigned long long>(short_length), taken,
          static_cast<unsigned long long>(taken_length), is_jpeg ? "yes" : "NO", jpeg_w, jpeg_h, twice, files_before,
          files_after, read_now.c_str(), kept_now.c_str());

    // No side given asks 1,280, never more than the crop's own (800 by 600 here); a side past 2,048 and a mod built
    // before ABI 1.18 are refused; bytes not taken are let go after 10 s.
    GraceUiCaptureRequest cropped_bytes{};
    cropped_bytes.size = sizeof cropped_bytes;
    cropped_bytes.flags = GRACEUI_CAPTURE_BYTES | GRACEUI_CAPTURE_CROP;
    cropped_bytes.crop_x = 0.5f;
    cropped_bytes.crop_w = 0.5f;
    cropped_bytes.crop_h = 1.0f;
    std::uint64_t crop_ticket = 0;
    const GraceUiStatus asked_crop_bytes = table->capture(me, &cropped_bytes, &crop_ticket);
    GraceUiCaptureRequest too_wide = for_bytes;
    too_wide.longest_side = 4096;
    std::uint64_t unused = 0;
    const GraceUiStatus wide = table->capture(me, &too_wide, &unused);
    const GraceUiStatus old_bytes = table->capture(older.answer.consumer, &for_bytes, &unused);
    std::uint64_t old_length = 0;
    const GraceUiStatus old_take = table->take_capture(older.answer.consumer, 1, scrap, sizeof scrap, &old_length);
    const std::vector<GraceUiEvent> crop_ends = capture_ends(game, table, me, 1, kA, &half);
    const ULONGLONG ended_at = GetTickCount64();
    while (GetTickCount64() - ended_at < 10600) {
      game.frame(kA, PresentWith::present);
      Sleep(20);
    }
    std::uint64_t late_length = 0;
    const GraceUiStatus late = table->take_capture(me, crop_ticket, jpeg.data(), jpeg.size(), &late_length);
    check(asked_crop_bytes == GRACEUI_OK && crop_ends.size() == 1 &&
              crop_ends[0].capture_status == GRACEUI_CAPTURE_OK && crop_ends[0].picture_width == 800 &&
              crop_ends[0].picture_height == 600 && crop_ends[0].picture_bytes > 100 && wide == GRACEUI_REFUSED &&
              old_bytes == GRACEUI_REFUSED && old_take == GRACEUI_REFUSED && late == GRACEUI_REFUSED &&
              files_in(folder) == files_before,
          "pictures: bytes, their side and their 10 s",
          "a crop with no side %u, %zu ends (status %u, %ux%u, %llu bytes); a side of 4,096 %u; a mod of ABI 1.16 "
          "%u, its take %u; after 10 s %u",
          asked_crop_bytes, crop_ends.size(), crop_ends.empty() ? 0u : crop_ends[0].capture_status,
          crop_ends.empty() ? 0u : crop_ends[0].picture_width, crop_ends.empty() ? 0u : crop_ends[0].picture_height,
          static_cast<unsigned long long>(crop_ends.empty() ? 0 : crop_ends[0].picture_bytes), wide, old_bytes,
          old_take, late);
  }

  // 3. With the menu open over the middle of the frame, the picture is the game's alone: taken before GraceUI draws.
  press(window, VK_F5, kScanF5);
  const GraceUiTestMenu opened = menu_after(game, grace, 0);
  const Frame drawn = game.frame_and_read(kA, PresentWith::present);
  const bool menu_drawn = !close_to(drawn.at(800, 300), kA, 4);
  std::uint64_t under = 0;
  const GraceUiStatus asked_under = ask_capture(table, me, "s1.menu", nullptr, under);
  const std::vector<GraceUiEvent> third = capture_ends(game, table, me, 1, kA);
  const bool read_under = thumb_of(folder, "s1.menu", kA, 2, misses, seen);
  check(opened.open == 1 && menu_drawn && asked_under == GRACEUI_OK && third.size() == 1 &&
            third[0].capture_status == GRACEUI_CAPTURE_OK && read_under && misses == 0,
        "pictures: before GraceUI's frame",
        "menu open %u, drawn over the frame's middle %s; asked %u; %zu ends (status %u); thumbnail %s, %zu pixels "
        "off the frame's colour",
        opened.open, menu_drawn ? "yes" : "NO", asked_under, third.size(),
        third.empty() ? 0u : third[0].capture_status, seen.c_str(), misses);
  press(window, VK_F5, kScanF5);
  menu_after(game, grace, opened.lists);

  // 4. Answered at once: three of the mod's at a time, then busy; a bad key, a thin crop, a null ticket refused; a mod
  // built before ABI 1.17 refused.
  std::uint64_t t1 = 0;
  std::uint64_t t2 = 0;
  std::uint64_t t3 = 0;
  std::uint64_t t4 = 0;
  std::uint64_t bad = 0;
  const GraceUiStatus a1 = ask_capture(table, me, "s2.a", nullptr, t1);
  const GraceUiStatus a2 = ask_capture(table, me, "s2.b", nullptr, t2);
  const GraceUiStatus a3 = ask_capture(table, me, "s2.c", nullptr, t3);
  const GraceUiStatus a4 = ask_capture(table, me, "s2.d", nullptr, t4);
  const GraceUiStatus upper = ask_capture(table, me, "Bad", nullptr, bad);
  const GraceUiStatus device = ask_capture(table, me, "nul.x", nullptr, bad);
  const pic::Crop thin{0.0f, 0.0f, 0.01f, 1.0f};
  const GraceUiStatus slim = ask_capture(table, me, "s2.thin", &thin, bad);
  GraceUiCaptureRequest no_ticket{};
  no_ticket.size = sizeof no_ticket;
  no_ticket.key = "s2.e";
  no_ticket.key_length = 4;
  const GraceUiStatus nothing = table->capture(me, &no_ticket, nullptr);
  const GraceUiStatus old_mod = ask_capture(table, older.answer.consumer, "o.a", nullptr, bad);
  const std::vector<GraceUiEvent> three = capture_ends(game, table, me, 3, kA);
  const bool three_ok = three.size() == 3 && std::all_of(three.begin(), three.end(), [](const GraceUiEvent& e) {
                          return e.capture_status == GRACEUI_CAPTURE_OK;
                        });
  check(a1 == GRACEUI_OK && a2 == GRACEUI_OK && a3 == GRACEUI_OK && a4 == GRACEUI_BUSY && t4 == 0 &&
            upper == GRACEUI_REFUSED && device == GRACEUI_REFUSED && slim == GRACEUI_REFUSED &&
            nothing == GRACEUI_REFUSED && older.status == GRACEUI_OK && old_mod == GRACEUI_REFUSED && three_ok,
        "pictures: answered at once",
        "three asked %u %u %u, the fourth %u; a capital %u, a device's name %u, a thin crop %u, no ticket %u, a mod "
        "of ABI 1.16 %u; %zu ends, all taken %s",
        a1, a2, a3, a4, upper, device, slim, nothing, old_mod, three.size(), three_ok ? "yes" : "NO");

  // 5. Forget by prefix: s1.'s three pictures go at once, s2.'s stay; a prefix of a capital is refused.
  const GraceUiStatus forgot = table->forget_pictures(me, "s1.", 3);
  const GraceUiStatus forgot_bad = table->forget_pictures(me, "S", 1);
  const bool s1_gone = !file_there(picture_file(folder, "s1.whole", L".jpg")) &&
                       !file_there(picture_file(folder, "s1.crop", L".thumb")) &&
                       !file_there(picture_file(folder, "s1.menu", L".jpg"));
  const bool s2_stay = jpeg_there(folder, "s2.a") && jpeg_there(folder, "s2.c") &&
                       file_there(picture_file(folder, "s2.b", L".thumb"));
  const Json after_forget = own_topic(game, grace, "graceui.pictures", [](const Json& b) {
    std::string k;
    pictures_word(b, "picture-taker", &k);
    return k.rfind("3 · ", 0) == 0;
  });
  std::string kept_after;
  pictures_word(after_forget, "picture-taker", &kept_after);
  check(forgot == GRACEUI_OK && forgot_bad == GRACEUI_REFUSED && s1_gone && s2_stay && kept_after.rfind("3 · ", 0) == 0,
        "pictures: forget by prefix", "forget s1. %u, S %u; s1.'s files gone %s, s2.'s kept %s; kept %s", forgot,
        forgot_bad, s1_gone ? "yes" : "NO", s2_stay ? "yes" : "NO", kept_after.c_str());

  // 6. A hook laid over Present after GraceUI's, as an overlay installed later would be: the capture is overlaid and
  // nothing is kept; taken off, the next capture is taken. Nothing presents while the jump is laid.
  {
    void** vtable = *reinterpret_cast<void***>(game.swap_chain());
    void* const present = vtable[8];  // IDXGISwapChain::Present
    std::uint8_t jump[12] = {0x48, 0xB8, 0, 0, 0, 0, 0, 0, 0, 0, 0xFF, 0xE0};  // mov rax, imm64; jmp rax
    const auto detour = reinterpret_cast<std::uintptr_t>(&layered_get_state);  // never called: nothing presents
    std::memcpy(jump + 2, &detour, sizeof detour);
    std::uint8_t saved[12] = {};
    const bool laid = write_code(present, jump, sizeof jump, saved);
    std::uint64_t over = 0;
    const GraceUiStatus asked_over = ask_capture(table, me, "s3.over", nullptr, over);
    const std::vector<GraceUiEvent> overlaid = capture_ends(game, table, me, 1, kA, nullptr, false);
    const bool restored = laid && write_code(present, saved, sizeof saved, nullptr);
    std::uint64_t again = 0;
    const GraceUiStatus asked_again = ask_capture(table, me, "s3.again", nullptr, again);
    const std::vector<GraceUiEvent> taken = capture_ends(game, table, me, 1, kA);
    check(laid && restored && asked_over == GRACEUI_OK && overlaid.size() == 1 &&
              overlaid[0].capture_status == GRACEUI_CAPTURE_OVERLAID &&
              !file_there(picture_file(folder, "s3.over", L".jpg")) && asked_again == GRACEUI_OK &&
              taken.size() == 1 && taken[0].capture_status == GRACEUI_CAPTURE_OK && jpeg_there(folder, "s3.again"),
          "pictures: a hook over Present",
          "a jump laid over Present %s; asked %u, %zu ends (status %u), nothing kept %s; taken off %s, the next %u, "
          "status %u",
          laid ? "yes" : "NO", asked_over, overlaid.size(), overlaid.empty() ? 0u : overlaid[0].capture_status,
          file_there(picture_file(folder, "s3.over", L".jpg")) ? "NO" : "yes", restored ? "yes" : "NO", asked_again,
          taken.empty() ? 0u : taken[0].capture_status);
  }

  // 7. The Pictures switch, from the menu: off, the mod's captures are told off and nothing is taken; the picture it
  // shows in its own panels goes (D434); kept between sessions; on again from the menu.
  std::uint64_t for_panel = 0;
  ask_kept(table, me, "s4.panel", GRACEUI_CAPTURE_PANEL, for_panel);
  capture_ends(game, table, me, 1, kA);
  std::uint64_t shown_texture = 0;
  ask_shown(table, me, "s4.panel", 0, shown_texture);
  const std::vector<GraceUiEvent> shown_first = shown_words(game, table, me, kA);
  press(window, VK_F5, kScanF5);
  GraceUiTestMenu menu = menu_after(game, grace, 0);
  for (int i = 0; i < 4 && std::string_view(menu.page) != "graceui.mods"; ++i) {
    press(window, VK_NEXT, 0x51);
    menu = menu_after(game, grace, menu.lists);
  }
  const std::string want = "cell:graceui.pictures/picture-taker";
  for (int i = 0; i < 12 && menu.focused != want; ++i) {
    press(window, VK_DOWN, 0x50);
    menu = menu_after(game, grace, menu.lists);
  }
  const std::string focused_on = menu.focused;
  press(window, VK_RETURN, 0x1C);
  menu = menu_after(game, grace, menu.lists);
  const Json off_body = own_topic(game, grace, "graceui.pictures",
                                  [](const Json& b) { return pictures_word(b, "picture-taker") == "Off"; });
  Json kept_file;
  for (int i = 0; i < 150; ++i) {
    kept_file = kept_settings(dll);
    if (kept_file.is_object() && kept_file.value("pictures_off", Json()) == Json::array({"picture-taker"})) {
      break;
    }
    frames(game, 1);
    Sleep(20);
  }
  press(window, VK_F5, kScanF5);
  menu = menu_after(game, grace, menu.lists);
  const std::vector<GraceUiEvent> shown_gone = shown_words(game, table, me, kA);
  ask_shown(table, me, "s4.panel", 0, shown_texture);
  const std::vector<GraceUiEvent> shown_off = shown_words(game, table, me, kA);
  const auto shown_word = [](const std::vector<GraceUiEvent>& w) { return w.size() == 1 ? w[0].picture_status : 0u; };
  check(shown_word(shown_first) == GRACEUI_PICTURE_READY && shown_word(shown_gone) == GRACEUI_PICTURE_GONE &&
            shown_word(shown_off) == GRACEUI_PICTURE_OFF,
        "pictures: the switch and a picture in a panel", "shown %u; switched off %u; asked while off %u",
        shown_word(shown_first), shown_word(shown_gone), shown_word(shown_off));
  std::uint64_t refused_off = 0;
  const GraceUiStatus asked_off = ask_capture(table, me, "s4.off", nullptr, refused_off);
  const std::vector<GraceUiEvent> off_end = capture_ends(game, table, me, 1, kA);
  check(focused_on == want && pictures_word(off_body, "picture-taker") == "Off" &&
            kept_file.value("pictures_off", Json()) == Json::array({"picture-taker"}) && asked_off == GRACEUI_OK &&
            off_end.size() == 1 && off_end[0].capture_status == GRACEUI_CAPTURE_OFF &&
            !file_there(picture_file(folder, "s4.off", L".jpg")) && grace.logged("picture-taker's pictures are off"),
        "pictures: the switch, from the menu",
        "focus on %s; the row %s; kept %s; asked %u, %zu ends (status %u)", focused_on.c_str(),
        pictures_word(off_body, "picture-taker").c_str(), kept_file.value("pictures_off", Json()).dump().c_str(),
        asked_off, off_end.size(), off_end.empty() ? 0u : off_end[0].capture_status);
  press(window, VK_F5, kScanF5);
  menu = menu_after(game, grace, menu.lists);
  for (int i = 0; i < 4 && std::string_view(menu.page) != "graceui.mods"; ++i) {
    press(window, VK_NEXT, 0x51);
    menu = menu_after(game, grace, menu.lists);
  }
  for (int i = 0; i < 12 && menu.focused != want; ++i) {
    press(window, VK_DOWN, 0x50);
    menu = menu_after(game, grace, menu.lists);
  }
  press(window, VK_RETURN, 0x1C);
  menu = menu_after(game, grace, menu.lists);
  const Json on_body = own_topic(game, grace, "graceui.pictures",
                                 [](const Json& b) { return pictures_word(b, "picture-taker") == "On"; });
  press(window, VK_F5, kScanF5);
  menu = menu_after(game, grace, menu.lists);
  check(pictures_word(on_body, "picture-taker") == "On", "pictures: the switch on again", "the row %s",
        pictures_word(on_body, "picture-taker").c_str());

  // 8. The HDR path's buffers (ui.hdr on, paper white 160): a float buffer's linear light and a 10-bit buffer's PQ,
  // each mapped to the picture's sRGB as grace-pictures' arithmetic says.
  struct Wide {
    DXGI_FORMAT format;
    std::uint32_t path;
    pic::Source source;
    bool ten_bits;
    const char* name;
    const char* key;
  };
  constexpr Colour kLight{140, 128, 110};
  for (const Wide& wide : {Wide{DXGI_FORMAT_R16G16B16A16_FLOAT, GRACEUI_TEST_HDR_SCRGB, pic::Source::scrgb, false,
                                "pictures: a float buffer (scRGB)", "s5.float"},
                           Wide{DXGI_FORMAT_R10G10B10A2_UNORM, GRACEUI_TEST_HDR_HDR10, pic::Source::hdr10, true,
                                "pictures: a 10-bit buffer (HDR10)", "s5.ten"}}) {
    const HRESULT reformatted = game.reformat(wide.format);
    std::uint32_t path = 0;
    for (int i = 0; i < 100 && path != wide.path; ++i) {
      game.frame(kLight, PresentWith::present);
      path = grace.state().hdr_path;
      Sleep(10);
    }
    std::uint64_t ticket = 0;
    const GraceUiStatus asked_wide = ask_capture(table, me, wide.key, nullptr, ticket);
    const std::vector<GraceUiEvent> ends = capture_ends(game, table, me, 1, kLight);
    const Colour want_colour = expected_picture(kLight, wide.source, 160.0f, wide.ten_bits);
    const bool read_wide = thumb_of(folder, wide.key, want_colour, 3, misses, seen);
    check(SUCCEEDED(reformatted) && path == wide.path && asked_wide == GRACEUI_OK && ends.size() == 1 &&
              ends[0].capture_status == GRACEUI_CAPTURE_OK && read_wide && misses == 0,
          wide.name, "reformatted %s, path %u; asked %u, %zu ends (status %u); thumbnail %s, %zu pixels off %u,%u,%u",
          SUCCEEDED(reformatted) ? "yes" : "NO", path, asked_wide, ends.size(),
          ends.empty() ? 0u : ends[0].capture_status, seen.c_str(), misses, want_colour.r, want_colour.g,
          want_colour.b);
  }
  game.reformat(DXGI_FORMAT_R8G8B8A8_UNORM);
  frames(game, 3);
  std::filesystem::remove_all(folder, ignored);
}

// ---- A first run on a Steam Deck (G6, D289): with no settings file, GraceUI asks the Steam library the game loaded whether
// this is a Deck, at each wake until Steam is started, and on one sets the Menu size to 1.35, kept for the next session;
// where the library is not there, Steam's SteamDeck=1 in the environment says so; a run that found a settings file asks
// nothing. Each in a process of its own, so that each is GraceUI's first start in it.

using SteamSwitch = void (*)(LONG);

struct SteamStandIn {
  SteamSwitch set_deck = nullptr;
  SteamSwitch set_started = nullptr;
};

SteamStandIn steam_stand_in() {
  SteamStandIn out;
  if (const HMODULE steam = LoadLibraryW(L"grace-harness-steam.dll"); steam != nullptr) {
    // SAFETY: the stand-in's own exports, of this type (steam.c).
    out.set_deck = reinterpret_cast<SteamSwitch>(reinterpret_cast<void*>(GetProcAddress(steam, "GraceHarnessSteam_SetDeck")));
    // SAFETY: as above.
    out.set_started =
        reinterpret_cast<SteamSwitch>(reinterpret_cast<void*>(GetProcAddress(steam, "GraceHarnessSteam_SetStarted")));
  }
  if (out.set_deck == nullptr || out.set_started == nullptr) {
    fatal("grace-harness-steam.dll did not load, or lacks the deck scenario's switches");
  }
  return out;
}

void wait_frames(Game& game, int count) {
  for (int i = 0; i < count; ++i) {
    frames(game, 1);
    Sleep(20);
  }
}

void run_deck_steam(const std::wstring& dll) {
  using grace::protocol::Json;
  const SteamStandIn steam = steam_stand_in();
  steam.set_deck(1);
  steam.set_started(0);  // the library loaded, Steam not yet started in the game
  Game game(false);
  GraceUi grace;
  if (!grace.load(dll)) {
    fatal("graceui.dll did not load, or lacks the test exports");
  }
  start_host(game, grace);
  until_atlas(game, grace);
  grace.set_steam_module(L"grace-harness-steam.dll");  // and a first run asks it again
  wait_frames(game, 25);
  const std::string waiting = grace.setting("ui.scale");
  const bool none_waiting = no_settings_file(dll);
  steam.set_started(1);
  for (int i = 0; i < 150 && grace.setting("ui.scale") != "1.35"; ++i) {
    wait_frames(game, 1);
  }
  const Json kept = wait_for_kept(game, dll, Json::object({{"ui.scale", 1.35}}));
  const bool said = grace.logged("a first run on a Steam Deck (Steam says so), so the Menu size starts at 1.35");
  check(waiting == "1.25" && none_waiting && grace.setting("ui.scale") == "1.35" && !kept.is_discarded() &&
            kept.value("values", Json()) == Json::object({{"ui.scale", 1.35}}) && said,
        "deck: Steam's word, once Steam is started",
        "while Steam was not started: ui.scale %s, %s; once started: %s, kept %s; the log %s", waiting.c_str(),
        none_waiting ? "nothing written" : "A FILE WRITTEN", grace.setting("ui.scale").c_str(),
        kept.is_discarded() ? "NO FILE" : kept.dump().c_str(), said ? "says why" : "DOES NOT SAY WHY");
  DeleteFileW(settings_file_of(dll).c_str());
}

void run_deck_variable(const std::wstring& dll) {
  SetEnvironmentVariableW(L"SteamDeck", L"1");  // no library of Steam's in this process: the environment's word
  Game game(false);
  GraceUi grace;
  if (!grace.load(dll)) {
    fatal("graceui.dll did not load, or lacks the test exports");
  }
  start_host(game, grace);
  until_atlas(game, grace);
  for (int i = 0; i < 150 && grace.setting("ui.scale") != "1.35"; ++i) {
    wait_frames(game, 1);
  }
  const bool said = grace.logged("a first run on a Steam Deck (Steam's SteamDeck variable says so)");
  check(grace.setting("ui.scale") == "1.35" && said, "deck: Steam's SteamDeck variable, with no library",
        "ui.scale %s; the log %s", grace.setting("ui.scale").c_str(), said ? "says why" : "DOES NOT SAY WHY");
  SetEnvironmentVariableW(L"SteamDeck", nullptr);
  DeleteFileW(settings_file_of(dll).c_str());
}

void run_deck_kept(const std::wstring& dll) {
  g_keep_settings = true;
  const std::wstring file = settings_file_of(dll);
  CreateDirectoryW(file.substr(0, file.find_last_of(L'\\')).c_str(), nullptr);
  const HANDLE out = CreateFileW(file.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  const char kept[] = "{\"graceui_settings\": 1, \"values\": {}}";  // an earlier session's: no first run
  DWORD written = 0;
  if (out != INVALID_HANDLE_VALUE) {
    WriteFile(out, kept, sizeof kept - 1, &written, nullptr);
    CloseHandle(out);
  }
  const SteamStandIn steam = steam_stand_in();
  steam.set_deck(1);
  Game game(false);
  GraceUi grace;
  if (!grace.load(dll)) {
    fatal("graceui.dll did not load, or lacks the test exports");
  }
  start_host(game, grace);
  until_atlas(game, grace);
  grace.set_steam_module(L"grace-harness-steam.dll");
  wait_frames(game, 40);
  const bool asked = grace.logged("a first run");
  check(written > 0 && grace.setting("ui.scale") == "1.25" && !asked, "deck: a run that kept settings asks nothing",
        "on a Deck with a kept file: ui.scale %s; the log %s", grace.setting("ui.scale").c_str(),
        asked ? "SPEAKS OF A FIRST RUN" : "says nothing of a first run");
  DeleteFileW(file.c_str());
}

void run_deck(const std::wstring& dll) {
  DeleteFileW(settings_file_of(dll).c_str());
  for (const wchar_t* child : {L"deck-steam", L"deck-variable", L"deck-kept"}) {
    std::fflush(stdout);
    const int status = run_child(dll, child);
    char name[64];
    std::snprintf(name, sizeof name, "%ls scenario", child);
    check(status == 0, name, "its process ended with %d", status);
  }
  DeleteFileW(settings_file_of(dll).c_str());
}

void run_settings(const std::wstring& dll) {
  DeleteFileW(settings_file_of(dll).c_str());
  for (const wchar_t* child : {L"settings-write", L"settings-read", L"settings-bad"}) {
    std::fflush(stdout);
    const int status = run_child(dll, child);
    char name[64];
    std::snprintf(name, sizeof name, "%ls scenario", child);
    check(status == 0, name, "its process ended with %d", status);
  }
  DeleteFileW(settings_file_of(dll).c_str());
}

// ---- An anti-cheat found after the first request (§7.2 item 1, D81): a world-state provider's flag, or GraceUI's own
// module re-check while the server runs, closes the browser view's server for the rest of the session, whatever a space
// asks; the menu stays. Run from the build's GraceUI folder, as pages is, so that the server can start.

enum class Later { flag, recheck, recheck_refused };

void run_anti_cheat_later(const std::wstring& dll, Later later_hit) {
  const bool recheck = later_hit != Later::flag;
  const bool refused = later_hit == Later::recheck_refused;
  using grace::protocol::Json;
  Game game(false);
  GraceUi grace;
  if (!grace.load(dll)) {
    fatal("graceui.dll did not load, or lacks the test exports");
  }
  const GraceUiApi1* table = start_host(game, grace);
  until_atlas(game, grace);
  const grace::pages::BuiltinSpace& space = grace::pages::builtin_spaces()[1];
  const auto describe = [&](std::uint32_t views) {
    GraceUiSpaceDesc desc{};
    desc.size = sizeof desc;
    desc.views = views;
    desc.version = GRACEUI_VERSION_PACK(1, 0, 0);
    desc.pages = space.pages.data();
    desc.pages_length = space.pages.size();
    desc.settings = space.settings.data();
    desc.settings_length = space.settings.size();
    desc.increment = "0.2";
    desc.increment_length = 3;
    return desc;
  };
  const Connected demo = connect(table, request_for("demo", GRACEUI_VERSION_PACK(0, 1, 0), "The demo space",
                                                    "notices pages world-state"));
  if (recheck) {
    grace.set_anti_cheat_recheck(200);  // before the server starts, which schedules its first re-check
  }
  const GraceUiSpaceDesc browser = describe(GRACEUI_VIEW_GAME | GRACEUI_VIEW_BROWSER);
  const GraceUiStatus registered = table->register_pages(demo.answer.consumer, &browser);
  const auto wait_server = [&](std::uint32_t running) {
    GraceUiTestServer server = grace.server();
    for (int i = 0; i < 150 && server.running != running; ++i) {
      frames(game, 1);
      Sleep(20);
      server = grace.server();
    }
    return server;
  };
  const GraceUiTestServer started = wait_server(1);
  const char* said = nullptr;
  GraceUiStatus flagged = GRACEUI_OK;
  if (refused) {
    grace.refuse_module_lists(UINT32_MAX);  // Windows gives no list, now or in 200 ms (D401)
    said = "GraceUI's module re-check could not rule out an anti-cheat: the browser view is closed for the rest of the "
           "session";
  } else if (recheck) {
    grace.set_anti_cheat_names(L"grace-harness", nullptr);  // this program's own module: the re-check finds it
    said = "GraceUI's module re-check found an anti-cheat: the browser view is closed for the rest of the session";
  } else {
    GraceUiWorldState state{};
    state.size = sizeof state;
    state.flags = GRACEUI_WORLD_ANTI_CHEAT;
    flagged = table->set_world_state(demo.answer.consumer, &state);
    said = "a world-state provider reports an anti-cheat: the browser view is closed for the rest of the session";
  }
  const GraceUiTestServer stopped = wait_server(0);
  // Closed for the session: the flag cleared, another browser space, and time pass, and it stays closed.
  GraceUiWorldState clear{};
  clear.size = sizeof clear;
  const GraceUiStatus cleared = table->set_world_state(demo.answer.consumer, &clear);
  const Connected later = connect(table, request_for("lantern", GRACEUI_VERSION_PACK(0, 1, 0), "Lantern", "pages"));
  GraceUiSpaceDesc again = browser;
  std::string pages_text(space.pages);
  const std::string from = "\"space\":\"demo\"";
  const std::size_t at = pages_text.find(from);
  if (at != std::string::npos) {
    pages_text.replace(at, from.size(), "\"space\":\"lantern\"");
  }
  again.pages = pages_text.data();
  again.pages_length = pages_text.size();
  const GraceUiStatus later_registered = table->register_pages(later.answer.consumer, &again);
  frames(game, 60);
  const GraceUiTestServer after = grace.server();
  press(game.window(), VK_F5, kScanF5);
  const GraceUiTestMenu menu = menu_after(game, grace, 0);
  check(registered == GRACEUI_OK && started.running == 1 && flagged == GRACEUI_OK && stopped.running == 0 &&
            grace.logged(said) && cleared == GRACEUI_OK && after.running == 0 && menu.open == 1 && menu.off == 0,
        refused   ? "anti-cheat later: a re-check with no answer"
        : recheck ? "anti-cheat later: the module re-check"
                  : "anti-cheat later: a provider's flag",
        "the server ran (%u), then %s: running %u; the log %s; the flag cleared (%s), a second browser space (%s), "
        "60 frames: running %u; the menu still opens (%u)",
        started.running,
        refused   ? "a re-check of 200 ms got no list of the modules"
        : recheck ? "a re-check of 200 ms found this program's module"
                  : "the provider's flag",
        stopped.running, grace.logged(said) ? "says so" : "DOES NOT SAY SO", status_name(cleared),
        status_name(later_registered), after.running, menu.open);
  press(game.window(), VK_F5, kScanF5);
  frames(game, 2);
}

// ---- A space's pages in game, for a look review (not a check of the full run): GRACE_SPACE_DIR names a folder holding
// pages.json, settings.json and topics.json (a space as grace-dev takes it, with invented fixtures), GRACE_SHOTS the
// folder the frames go to. A mod registers the space for the game's view, answers each watch with its topic's fixture
// (a state topic's body; streams are the browser's in game, D184) and its settings with values.json's values if the
// folder has one, opens the menu on it and saves a frame of every page and tab, by Page Down and E, at 1920 by 1080 and
// the default Menu size. GRACE_SPACE_INCREMENT names the increment it registers (0.2 without it). GRACE_SHOTS_OWN=1
// walks on into GraceUI's own pages; GRACE_SHOTS_ONLY names the one page to save; GRACE_SHOTS_POINTER ("x,y", client
// pixels) leaves the pointer there instead of at the corner; GRACE_SHOTS_THEME (clear) starts GraceUI with that theme, as
// a kept setting (D179), and removes the file after; GRACE_SHOTS_END=1 saves each page's end too, focus moved down to
// it; GRACE_SHOTS_WHOLE=1 saves all of each page, the wheel turned until the frame stays as it was (page-2.bmp and on, at
// most 12); GRACE_SHOTS_SIZE ("1280x800") is the window's size in place of 1920 by 1080; GRACE_SHOTS_PRESS ("DDDE") the
// keys pressed on each page before its picture, D and U for down and up, L and R for left and right, E for Enter, such
// as to open a table's row; GRACE_SHOTS_SCALE ("1.35") the ui.scale it starts with, a Steam Deck's; GRACE_SHOTS_PAD=1
// walks by an XInput pad instead of the keyboard, its hints and taller rows with it. Run by name only.

std::string env_text(const char* name) {
  char value[1024];
  const DWORD length = GetEnvironmentVariableA(name, value, sizeof value);
  return length == 0 || length >= sizeof value ? std::string() : std::string(value, length);
}

void run_page_shots(const std::wstring& dll) {
  using grace::protocol::Json;
  const std::string dir = env_text("GRACE_SPACE_DIR");
  const auto text_of = [&](const char* name) {
    const std::string path = dir + "\\" + name;
    const std::vector<unsigned char> bytes = read_file(std::wstring(path.begin(), path.end()));
    return std::string(bytes.begin(), bytes.end());
  };
  const std::string pages_text = text_of("pages.json");
  const std::string settings_text = text_of("settings.json");
  const Json pages = Json::parse(pages_text, nullptr, false);
  const Json topics = Json::parse(text_of("topics.json"), nullptr, false);
  // values.json, if any: the settings' values the mod publishes (a secret's as its status, "set" or ""); else defaults.
  const std::string values_text = text_of("values.json");
  const Json values = values_text.empty() ? Json::object() : Json::parse(values_text, nullptr, false);
  if (dir.empty() || pages.is_discarded() || !pages.is_object() || settings_text.empty() || !topics.is_object()) {
    fatal("page-shots: GRACE_SPACE_DIR does not name a space's folder");
  }
  const std::string id = pages.value("space", std::string());
  const std::string name = pages.value("name", std::string("A space"));
  std::string increment = env_text("GRACE_SPACE_INCREMENT");
  if (increment.empty()) {
    increment = "0.2";
  }
  const std::string theme = env_text("GRACE_SHOTS_THEME");
  const std::string scale = env_text("GRACE_SHOTS_SCALE");
  const bool pad = env_text("GRACE_SHOTS_PAD") == "1";
  const std::wstring kept_file = settings_file_of(dll);
  const bool kept = !theme.empty() || !scale.empty();
  if (kept) {
    Json start = Json::object();
    if (!theme.empty()) {
      start["ui.menu.theme"] = theme;
    }
    if (!scale.empty()) {
      start["ui.scale"] = std::atof(scale.c_str());
    }
    const std::wstring folder = kept_file.substr(0, kept_file.find_last_of(L"\\/"));
    CreateDirectoryW(folder.c_str(), nullptr);
    const std::string text = Json{{"graceui_settings", 1}, {"values", start}}.dump();
    const HANDLE file = CreateFileW(kept_file.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL,
                                    nullptr);
    DWORD written = 0;
    if (file == INVALID_HANDLE_VALUE ||
        !WriteFile(file, text.data(), static_cast<DWORD>(text.size()), &written, nullptr)) {
      fatal("page-shots: the theme or the scale could not be kept for GraceUI to read");
    }
    CloseHandle(file);
    g_keep_settings = true;
  }
  const std::string size = env_text("GRACE_SHOTS_SIZE");
  const std::size_t by = size.find('x');
  const int wide = by != std::string::npos ? std::atoi(size.c_str()) : 1920;
  const int high = by != std::string::npos ? std::atoi(size.c_str() + by + 1) : 1080;
  if (wide < 320 || wide > 7680 || high < 240 || high > 4320) {
    fatal("page-shots: GRACE_SHOTS_SIZE is a width and a height, such as 1280x800");
  }
  Game game(false, static_cast<UINT>(wide), static_cast<UINT>(high));
  const HWND window = game.window();
  cursor_into(window);
  GraceUi grace;
  if (!grace.load(dll)) {
    fatal("graceui.dll did not load, or lacks the test exports");
  }
  const GraceUiApi1* table = start_host(game, grace);
  until_atlas(game, grace);
  const Connected mod = connect(table, request_for(id.c_str(), GRACEUI_VERSION_PACK(0, 2, 0), name.c_str(), "notices"));
  GraceUiSpaceDesc desc = game_space(pages_text, settings_text);
  desc.increment = increment.data();
  desc.increment_length = increment.size();
  const GraceUiStatus registered = table->register_pages(mod.answer.consumer, &desc);
  frames(game, 5);
  // The pointer out of the way, at the window's corner, or where GRACE_SHOTS_POINTER puts it.
  RECT client{};
  GetClientRect(window, &client);
  POINT corner{client.right - 2, client.bottom - 2};
  if (const std::string at = env_text("GRACE_SHOTS_POINTER"); !at.empty()) {
    corner.x = std::atoi(at.c_str());
    corner.y = at.find(',') != std::string::npos ? std::atoi(at.c_str() + at.find(',') + 1) : corner.y;
  }
  ClientToScreen(window, &corner);
  SetCursorPos(corner.x, corner.y);
  const bool own_too = env_text("GRACE_SHOTS_OWN") == "1";
  const std::string only = env_text("GRACE_SHOTS_ONLY");
  const Json own_pages = Json::parse(grace::pages::builtin_spaces()[0].pages, nullptr, false);
  std::uint64_t rev = 1;
  const auto serve_mod = [&] {
    for (int i = 0; i < 64; ++i) {
      const SpaceEvent event = poll_space(table, mod.answer.consumer, 65536);
      if (event.status != GRACEUI_OK || event.kind == GRACEUI_EVENT_NONE) {
        return;
      }
      if (event.kind != GRACEUI_EVENT_WATCHED) {
        continue;
      }
      const Json sub = Json::parse(event.frame, nullptr, false);
      const std::string topic = sub.is_object() ? sub.value("topic", std::string()) : std::string();
      Json body;
      if (topic == "settings") {
        body = Json{{"values", values.is_object() ? values : Json::object()}};
      } else if (topics.contains(topic) && topics[topic].is_object()) {
        body = topics[topic];
      } else {
        continue;
      }
      const std::string frame =
          Json{{"v", 1}, {"t", "state"}, {"space", id}, {"topic", topic}, {"rev", ++rev}, {"body", body}}.dump();
      table->publish(mod.answer.consumer, frame.data(), frame.size());
    }
  };
  const auto settle = [&] {
    for (int i = 0; i < 12; ++i) {
      serve_mod();
      game.frame(kInputColour, PresentWith::present);
      Sleep(25);
    }
    frames(game, 3);
  };
  const auto pad_press = [&](std::uint32_t buttons, std::uint32_t right_trigger = 0, std::int32_t right_y = 0,
                             int for_frames = 2) {
    grace.pad_state(0, buttons, 0, right_trigger, 0, 0, 0, right_y);
    frames(game, for_frames);
    grace.pad_state(0, 0, 0, 0, 0, 0, 0, 0);
    frames(game, 2);
  };
  // A key as the walk names it, by the keyboard or by the pad's own button for it.
  const auto step_key = [&](char key) {
    switch (key) {
      case 'D': pad ? pad_press(XINPUT_GAMEPAD_DPAD_DOWN) : press(window, VK_DOWN, 0x50); break;
      case 'U': pad ? pad_press(XINPUT_GAMEPAD_DPAD_UP) : press(window, VK_UP, 0x48); break;
      case 'L': pad ? pad_press(XINPUT_GAMEPAD_DPAD_LEFT) : press(window, VK_LEFT, 0x4B); break;
      case 'R': pad ? pad_press(XINPUT_GAMEPAD_DPAD_RIGHT) : press(window, VK_RIGHT, 0x4D); break;
      case 'E': pad ? pad_press(XINPUT_GAMEPAD_A) : press(window, VK_RETURN, 0x1C); break;
      case '>': pad ? pad_press(0, 255) : press(window, VK_NEXT, 0x51); break;            // the next page
      case ']': pad ? pad_press(XINPUT_GAMEPAD_RIGHT_SHOULDER) : press(window, 'E', 0x12); break;  // the next tab
      default: fatal("page-shots: GRACE_SHOTS_PRESS takes D, U, L, R and E alone");
    }
  };
  press(window, VK_F5, kScanF5);
  GraceUiTestMenu menu = menu_after(game, grace, 0);
  if (pad) {
    grace.pad_state(0, 0, 0, 0, 0, 0, 0, 0);  // its first look takes what is held, and does nothing (§5.2)
    frames(game, 2);
    step_key('D');
    step_key('U');
  }
  std::vector<std::string> seen;
  std::string shots;
  for (int step = 0; step < 64; ++step) {
    settle();
    menu = grace.menu();
    const std::string page = menu.page;
    if (page.empty() || std::find(seen.begin(), seen.end(), page) != seen.end() ||
        (!own_too && page.rfind("graceui.", 0) == 0)) {
      if (!own_too || page.rfind("graceui.", 0) == 0 || page.empty()) {
        break;
      }
      // The mod's pages are done: GraceUI's own, by the rail's foot link (Esc to the rail, down to its end, Enter).
      press(window, VK_ESCAPE, kScanEscape);
      for (int i = 0; i < 40; ++i) {
        press(window, VK_DOWN, 0x50);
      }
      press(window, VK_RETURN, 0x1C);
      settle();
      continue;
    }
    seen.push_back(page);
    std::size_t tabs = 0;
    for (const Json* data : {&pages, &own_pages}) {
      if (!data->is_object() || !data->contains("pages")) {
        continue;
      }
      for (const Json& p : (*data)["pages"]) {
        if (p.value("id", std::string()) == page && p.contains("tabs") && p["tabs"].is_array()) {
          tabs = p["tabs"].size();
        }
      }
    }
    for (std::size_t t = 0; t < std::max<std::size_t>(tabs, 1); ++t) {
      if (t > 0) {
        step_key(']');
        settle();
      }
      if (!only.empty() && page != only) {
        continue;
      }
      const std::string file = page + (tabs > 1 ? "-tab" + std::to_string(t + 1) : std::string()) + ".bmp";
      for (const char key : env_text("GRACE_SHOTS_PRESS")) {
        step_key(std::strchr("DULRE", key) != nullptr ? key : '?');
        settle();
      }
      Frame shot = game.frame_and_read(kInputColour, PresentWith::present);
      save_shot(shot, file.c_str());
      shots += (shots.empty() ? "" : ", ") + file;
      for (int part = 2; part <= 12 && env_text("GRACE_SHOTS_WHOLE") == "1"; ++part) {
        if (pad) {
          pad_press(0, 0, -32768, 20);  // the right stick reads on, as the wheel does
        } else {
          for (int i = 0; i < 6; ++i) {
            PostMessageW(window, WM_MOUSEWHEEL, MAKEWPARAM(0, static_cast<WORD>(-WHEEL_DELTA)),
                         MAKELPARAM(corner.x, corner.y));
          }
        }
        pump_messages();
        settle();
        Frame next = game.frame_and_read(kInputColour, PresentWith::present);
        if (next.pixels == shot.pixels) {
          break;
        }
        shot = std::move(next);
        const std::string more = file.substr(0, file.size() - 4) + "-" + std::to_string(part) + ".bmp";
        save_shot(shot, more.c_str());
        shots += ", " + more;
      }
      if (env_text("GRACE_SHOTS_END") == "1") {
        for (int i = 0; i < 40; ++i) {
          press(window, VK_DOWN, 0x50);
        }
        settle();
        const std::string end = file.substr(0, file.size() - 4) + "-end.bmp";
        save_shot(game.frame_and_read(kInputColour, PresentWith::present), end.c_str());
        shots += ", " + end;
      }
    }
    step_key('>');
    frames(game, 3);
  }
  check(registered == GRACEUI_OK && !seen.empty() && menu.off == 0, "page shots",
        "space %s registered %s at increment %s; frames: %s", id.c_str(), status_name(registered), increment.c_str(),
        shots.empty() ? "NONE" : shots.c_str());
  press(window, VK_F5, kScanF5);
  frames(game, 2);
  if (kept) {
    DeleteFileW(kept_file.c_str());  // the next scenario starts from GraceUI's defaults again
  }
}

// ---- The in-game text field (G38 (a), D57): GraceUI's own field for a text setting, a secret, a form's fields, a
// table's row secret and search, typed through the window procedure's characters; the clipboard both ways; the IME at
// the caret; and the close routine, which keeps a form's text for the next open.

void post_text(HWND window, std::wstring_view text) {
  for (const wchar_t unit : text) {
    PostMessageW(window, WM_CHAR, static_cast<WPARAM>(unit), 1);
  }
}

// Frames until the menu's last layout draws `text` (or no longer does, with `gone`), at most 3 s.
// Whether the menu's last layout draws `text`, or its footer says it: the key hints are drawn as key caps and labels
// since D246, so a whole hints line ("Enter  Save    Esc  Cancel") is read from the footer's words.
bool menu_says(const GraceUi& grace, const char* text) {
  return grace.menu_shows(text) != 0 || std::strstr(grace.menu().footer, text) != nullptr;
}

bool until_shows(Game& game, const GraceUi& grace, const char* text, bool gone = false) {
  for (int i = 0; i < 150; ++i) {
    if (menu_says(grace, text) != gone) {
      return true;
    }
    game.frame(kInputColour, PresentWith::present);
    Sleep(20);
  }
  return false;
}

bool until_focused(Game& game, const GraceUi& grace, const char* name) {
  for (int i = 0; i < 150; ++i) {
    if (std::strcmp(grace.menu().focused, name) == 0) {
      return true;
    }
    game.frame(kInputColour, PresentWith::present);
    Sleep(20);
  }
  return false;
}

// ↓ until the menu's focus is on `name`, at most `steps` presses.
bool down_to(Game& game, const GraceUi& grace, HWND window, const char* name, int steps = 16) {
  for (int i = 0; i < steps && std::strcmp(grace.menu().focused, name) != 0; ++i) {
    const std::uint64_t lists = grace.menu().lists;
    press(window, VK_DOWN, 0x50);
    menu_after(game, grace, lists);
  }
  return std::strcmp(grace.menu().focused, name) == 0;
}

std::wstring clipboard_text(HWND window) {
  std::wstring out;
  for (int i = 0; i < 20 && !OpenClipboard(window); ++i) {
    Sleep(10);
  }
  if (HANDLE data = GetClipboardData(CF_UNICODETEXT); data != nullptr) {
    if (const auto* text = static_cast<const wchar_t*>(GlobalLock(data)); text != nullptr) {
      out = text;
      GlobalUnlock(data);
    }
  }
  CloseClipboard();
  return out;
}

void set_clipboard(HWND window, std::wstring_view text) {
  for (int i = 0; i < 20 && !OpenClipboard(window); ++i) {
    Sleep(10);
  }
  EmptyClipboard();
  if (HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE, (text.size() + 1) * sizeof(wchar_t)); memory != nullptr) {
    auto* units = static_cast<wchar_t*>(GlobalLock(memory));
    std::copy(text.begin(), text.end(), units);
    units[text.size()] = L'\0';
    GlobalUnlock(memory);
    SetClipboardData(CF_UNICODETEXT, memory);
  }
  CloseClipboard();
}

// A key pressed with Ctrl held, as the player's keyboard sends them, so that the window's key state has Ctrl down.
void ctrl_press(UINT vk, UINT scan) {
  inject_key(VK_CONTROL, 0x1D, true);
  settle();
  inject_key(vk, scan, true);
  settle();
  inject_key(vk, scan, false);
  settle();
  inject_key(VK_CONTROL, 0x1D, false);
  settle();
}

// The mod's next command, answered ok; its frame as JSON (null if none came).
grace::protocol::Json take_command(Game& game, const GraceUiApi1* table, GraceUiConsumer mod) {
  const SpaceEvent command = wait_kind(game, table, mod, GRACEUI_EVENT_COMMAND);
  if (command.kind != GRACEUI_EVENT_COMMAND) {
    return grace::protocol::Json();
  }
  const std::string ok = R"({"v":1,"t":"result","space":"demo","id":0,"ok":true})";
  table->answer(mod, command.reply, ok.data(), ok.size());
  return grace::protocol::Json::parse(command.frame, nullptr, false);
}

void run_typing(const std::wstring& dll) {
  using grace::protocol::Json;
  Game game(false, 1920, 1080);
  const HWND window = game.window();
  cursor_into(window);
  GraceUi grace;
  if (!grace.load(dll)) {
    fatal("graceui.dll did not load, or lacks the test exports");
  }
  const GraceUiApi1* table = start_host(game, grace);
  until_atlas(game, grace);
  const Connected demo = connect(table, request_for("demo", GRACEUI_VERSION_PACK(0, 1, 0), "The demo space", "notices"));
  const grace::pages::BuiltinSpace& space = grace::pages::builtin_spaces()[1];
  const GraceUiSpaceDesc desc = game_space(space.pages, space.settings);
  const GraceUiConsumer mod = demo.answer.consumer;
  check(table->register_pages(mod, &desc) == GRACEUI_OK, "typing: register", "the demo space for the game's view");
  press(window, VK_F5, kScanF5);
  GraceUiTestMenu menu = menu_after(game, grace, 0);
  wait_kind(game, table, mod, GRACEUI_EVENT_WATCHED);
  const std::string values =
      R"({"v":1,"t":"state","space":"demo","topic":"settings","rev":2,"body":{"values":{"lantern.keeper":"The north keeper","lantern.oil_token":""}}})";
  table->publish(mod, values.data(), values.size());

  // 1. A text setting: Behaviour's Keeper tab, the keeper's name. Enter edits it; characters type at the caret; Q, a
  // menu key, types a letter while it edits; Backspace takes it again; Enter sends the text.
  press(window, VK_NEXT, 0x51);
  menu = menu_after(game, grace, menu.lists);
  press(window, 'E', 0x12);
  menu = menu_after(game, grace, menu.lists);
  press(window, 'E', 0x12);
  menu = menu_after(game, grace, menu.lists);
  const bool on_keeper = down_to(game, grace, window, "setting:lantern.keeper");
  press(window, VK_RETURN, 0x1C);
  const bool editing = until_shows(game, grace, "Enter  Save    Esc  Cancel");
  post_text(window, L" Orla");
  until_shows(game, grace, "The north keeper Orla");
  inject_key('Q', 0x10, true);  // a real press: its character comes before its release, as a keyboard's does
  settle();
  inject_key('Q', 0x10, false);
  settle();
  const bool typed_q = until_shows(game, grace, "The north keeper Orlaq");
  press(window, VK_BACK, 0x0E);
  const bool took_q = until_shows(game, grace, "Orlaq", true) && grace.menu_shows("The north keeper Orla") != 0;
  const std::string tab_after = grace.menu().focused;
  press(window, VK_RETURN, 0x1C);
  const Json sent = take_command(game, table, mod);
  check(on_keeper && editing && typed_q && took_q && tab_after == "setting:lantern.keeper" && sent.is_object() &&
            sent["name"] == "settings.set" && sent["args"]["key"] == "lantern.keeper" &&
            sent["args"]["value"] == "The north keeper Orla",
        "typing: a text setting", "on the row %s; Enter edited it %s; typed, Q typed %s, Backspace took it %s; focus %s; "
        "Enter sent %s",
        on_keeper ? "yes" : "NO", editing ? "yes" : "NO", typed_q ? "yes" : "NO", took_q ? "yes" : "NO",
        tab_after.c_str(), sent.is_object() ? sent.dump().c_str() : "NOTHING");
  const std::string taken =
      R"({"v":1,"t":"state","space":"demo","topic":"settings","rev":3,"body":{"values":{"lantern.keeper":"The north keeper Orla","lantern.oil_token":""}}})";
  table->publish(mod, taken.data(), taken.size());

  // 2. The IME's composition window at the field's caret, inside its field, while it edits; Escape drops the edit.
  press(window, VK_RETURN, 0x1C);
  until_shows(game, grace, "Enter  Save    Esc  Cancel");
  frames(game, 3);
  const MenuBounds field = menu_bounds(grace, "setting:lantern.keeper");
  SendMessageW(window, WM_IME_STARTCOMPOSITION, 0, 0);
  COMPOSITIONFORM composition{};
  const HIMC context = ImmGetContext(window);
  const bool read_form = context != nullptr && ImmGetCompositionWindow(context, &composition) != FALSE;
  if (context != nullptr) {
    ImmReleaseContext(window, context);
  }
  SendMessageW(window, WM_IME_ENDCOMPOSITION, 0, 0);
  // The field's bounds are the back buffer's pixels (1920 by 1080), the composition window's the client area's.
  RECT client{};
  GetClientRect(window, &client);
  const float sx = static_cast<float>(client.right) / 1920.0f;
  const float sy = static_cast<float>(client.bottom) / 1080.0f;
  const float px = static_cast<float>(composition.ptCurrentPos.x);
  const float py = static_cast<float>(composition.ptCurrentPos.y);
  const bool in_field = read_form && field.found && px >= std::floor(field.control[0] * sx) &&
                        px <= std::ceil((field.control[0] + field.control[2]) * sx) &&
                        py >= std::floor(field.control[1] * sy) &&
                        py <= std::ceil((field.control[1] + field.control[3]) * sy);
  post_text(window, L"!");
  until_shows(game, grace, "Orla!");
  press(window, VK_ESCAPE, kScanEscape);
  const bool dropped = until_shows(game, grace, "Enter  Edit    R  Reset    Esc  Back") &&
                       grace.menu_shows("Orla!") == 0;
  check(in_field && dropped, "typing: the IME at the caret",
        "the composition window at %ld,%ld in a client area of %ldx%ld; the field at %.0f,%.0f %.0fx%.0f in the back "
        "buffer: %s; Escape dropped the edit %s",
        composition.ptCurrentPos.x, composition.ptCurrentPos.y, client.right, client.bottom, field.control[0],
        field.control[1], field.control[2], field.control[3], in_field ? "inside" : "OUTSIDE", dropped ? "yes" : "NO");

  // 3. The clipboard: Ctrl+A and Ctrl+C put the field's text on it; Ctrl+V pastes the clipboard's, one paragraph.
  press(window, VK_RETURN, 0x1C);
  until_shows(game, grace, "Enter  Save    Esc  Cancel");
  ctrl_press('A', kScanA);
  ctrl_press('C', 0x2E);
  frames(game, 5);
  const std::wstring copied = clipboard_text(window);
  set_clipboard(window, L"Lantern\r\nwarden");
  ctrl_press('A', kScanA);
  ctrl_press('V', 0x2F);
  const bool pasted = until_shows(game, grace, "Lantern warden");
  press(window, VK_RETURN, 0x1C);
  const Json paste_sent = take_command(game, table, mod);
  check(copied == L"The north keeper Orla" && pasted && paste_sent.is_object() &&
            paste_sent["args"]["value"] == "Lantern warden",
        "typing: the clipboard", "Ctrl+C put %zu characters on it (%s); Ctrl+V pasted %s; sent %s", copied.size(),
        copied == L"The north keeper Orla" ? "the field's" : "NOT THE FIELD'S", pasted ? "one paragraph" : "NOTHING",
        paste_sent.is_object() ? paste_sent.dump().c_str() : "NOTHING");

  // A click on another control while the field is typed in: the words are sent, and the click does what it was made on
  // (D481), here opening the secret's own field; Escape leaves that.
  const std::string keeper_state = R"({"v":1,"t":"state","space":"demo","topic":"settings","rev":4,"body":{"values":{"lantern.keeper":"Lantern warden","lantern.oil_token":""}}})";
  table->publish(mod, keeper_state.data(), keeper_state.size());
  until_shows(game, grace, "Lantern warden");
  press(window, VK_RETURN, 0x1C);
  until_shows(game, grace, "Enter  Save    Esc  Cancel");
  post_text(window, L" too");
  until_shows(game, grace, "Lantern warden too");
  const MenuBounds oil = menu_bounds(grace, "setting:lantern.oil_token");
  const float oil_x = oil.control[0] + oil.control[2] / 2;
  const float oil_y = oil.control[1] + oil.control[3] / 2;
  post_mouse(window, WM_MOUSEMOVE, oil_x, oil_y);
  post_mouse(window, WM_LBUTTONDOWN, oil_x, oil_y, MK_LBUTTON);
  post_mouse(window, WM_LBUTTONUP, oil_x, oil_y);
  const Json click_sent = take_command(game, table, mod);
  menu = menu_after(game, grace, menu.lists);
  const bool acted = std::string_view(menu.focused) == "setting:lantern.oil_token" &&
                     until_shows(game, grace, "Enter  Set    Esc  Cancel");
  check(oil.found && click_sent.is_object() && click_sent["args"]["value"] == "Lantern warden too" && acted,
        "typing: a click elsewhere", "sent %s; and the click opened the control it was made on %s (focus %s)",
        click_sent.is_object() ? click_sent.dump().c_str() : "NOTHING", acted ? "yes" : "NO", menu.focused);
  press(window, VK_ESCAPE, kScanEscape);
  menu = menu_after(game, grace, menu.lists);

  // 4. A secret: masked, no glyph of it laid out; sent once; shown as Set when the mod says so.
  const bool on_token = down_to(game, grace, window, "setting:lantern.oil_token");
  const bool missing = grace.menu_shows("Missing") != 0;  // the control, and the help line's default
  press(window, VK_RETURN, 0x1C);
  const bool masked_open = until_shows(game, grace, "Enter  Set    Esc  Cancel");
  post_text(window, L"tok-9431");
  frames(game, 5);
  menu = menu_after(game, grace, grace.menu().lists);
  const bool no_glyphs = grace.menu_shows("tok-9431") == 0 && grace.menu_shows("9431") == 0;
  press(window, VK_RETURN, 0x1C);
  const Json token = take_command(game, table, mod);
  const std::string set_state =
      R"({"v":1,"t":"state","space":"demo","topic":"settings","rev":4,"body":{"values":{"lantern.keeper":"Lantern warden","lantern.oil_token":"set"}}})";
  table->publish(mod, set_state.data(), set_state.size());
  // The control reads Set; with the row no longer focused its help line (whose default reads Missing) closes.
  press(window, VK_UP, 0x48);
  menu = menu_after(game, grace, grace.menu().lists);
  const bool shown_set = until_shows(game, grace, "Missing", true) && grace.menu_shows("Set") != 0;
  check(on_token && missing && masked_open && no_glyphs && token.is_object() &&
            token["args"]["key"] == "lantern.oil_token" && token["args"]["value"] == "tok-9431" && shown_set,
        "typing: a secret", "on the row %s (Missing %s); masked %s; its glyphs laid out: %s; sent to the mod %s; "
        "Missing no longer shown %s",
        on_token ? "yes" : "NO", missing ? "shown" : "NOT SHOWN", masked_open ? "yes" : "NO", no_glyphs ? "none" : "SOME",
        token.is_object() && token["args"]["value"] == "tok-9431" ? "once" : "NOT", shown_set ? "yes" : "NO");

  // 5. A form: Keepers' Hire a keeper, typed field by field (Enter moves on), sent together, empty once taken.
  press(window, VK_NEXT, 0x51);
  menu = menu_after(game, grace, grace.menu().lists);
  const std::string roster =
      R"({"v":1,"t":"state","space":"demo","topic":"lantern.keepers","rev":1,"body":{"columns":[{"id":"name","label":"Keeper"},{"id":"ward","label":"Ward word"}],"rows":[{"id":"k1","name":"Corin Ash","ward":""},{"id":"k2","name":"Tamsin Reed","ward":"set"}]}})";
  wait_kind(game, table, mod, GRACEUI_EVENT_WATCHED);
  for (int i = 0; i < 5 && grace.menu_shows("Tamsin Reed") == 0; ++i) {  // once the menu watches the roster
    table->publish(mod, roster.data(), roster.size());
    until_shows(game, grace, "Tamsin Reed");
  }
  const bool on_name = down_to(game, grace, window, "field:hire/0/name", 24);
  press(window, VK_RETURN, 0x1C);
  until_shows(game, grace, "Enter  Next    Esc  Done    Ctrl+V  Paste");
  post_text(window, L"Wren Hale");
  until_shows(game, grace, "Wren Hale");
  press(window, VK_RETURN, 0x1C);
  const bool moved_on = until_focused(game, grace, "field:hire/0/post");
  press(window, VK_RETURN, 0x1C);
  until_shows(game, grace, "Enter  Next    Esc  Done    Ctrl+V  Paste");
  post_text(window, L"Bell tower");
  until_shows(game, grace, "Bell tower");
  press(window, VK_RETURN, 0x1C);
  // Notes: a prose field (D251), its several lines in the editor's prose well; Enter moves on from it too.
  const bool on_notes = until_focused(game, grace, "field:hire/0/notes");
  press(window, VK_RETURN, 0x1C);
  const bool prose_open = until_shows(game, grace, "↑ ↓  Line    Enter  Next    Esc  Done    Ctrl+V  Paste");
  post_text(window, L"Tidewise");
  until_shows(game, grace, "Tidewise");
  press(window, VK_RETURN, 0x1C);
  const bool on_hire = until_focused(game, grace, "submit:hire/0");
  press(window, VK_RETURN, 0x1C);
  const Json hire = take_command(game, table, mod);
  const bool emptied = until_shows(game, grace, "Wren Hale", true) && grace.menu_shows("Bell tower") == 0 &&
                       grace.menu_shows("Tidewise") == 0;
  check(on_name && moved_on && on_notes && prose_open && on_hire && hire.is_object() &&
            hire["name"] == "keepers.hire" &&
            hire["args"] == Json::object({{"name", "Wren Hale"}, {"post", "Bell tower"}, {"notes", "Tidewise"}}) &&
            emptied,
        "typing: a form", "on Name %s; Enter moved to Post %s, to Notes %s (its prose well %s), then to Hire %s; sent %s; "
        "its fields empty once taken %s",
        on_name ? "yes" : "NO", moved_on ? "yes" : "NO", on_notes ? "yes" : "NO", prose_open ? "open" : "NOT OPEN",
        on_hire ? "yes" : "NO", hire.is_object() ? hire.dump().c_str() : "NOTHING", emptied ? "yes" : "NO");

  // 6. A row secret: Corin's ward word, masked, sent with the row's key.
  for (int i = 0; i < 16 && std::strcmp(grace.menu().focused, "secret:lantern.keepers/k1") != 0; ++i) {
    const std::uint64_t lists = grace.menu().lists;
    press(window, VK_UP, 0x48);
    menu_after(game, grace, lists);
  }
  const bool on_ward = std::strcmp(grace.menu().focused, "secret:lantern.keepers/k1") == 0;
  press(window, VK_RETURN, 0x1C);
  until_shows(game, grace, "Enter  Set    Esc  Cancel");
  post_text(window, L"ember");
  frames(game, 5);
  menu = menu_after(game, grace, grace.menu().lists);
  const bool ward_hidden = grace.menu_shows("ember") == 0;
  press(window, VK_RETURN, 0x1C);
  const Json ward = take_command(game, table, mod);
  check(on_ward && ward_hidden && ward.is_object() && ward["name"] == "keepers.ward" &&
            ward["args"] == Json::object({{"id", "k1"}, {"value", "ember"}}),
        "typing: a row secret", "on Corin's Set %s; its glyphs laid out: %s; sent %s", on_ward ? "yes" : "NO",
        ward_hidden ? "none" : "SOME", ward.is_object() && ward["args"]["id"] == "k1" ? "with the row's key" : "NOT");

  // 6b. Quick switches (G45, D252): the pad's Start opens them from anywhere, and the game never sees it; the bell's
  // switch reads "Not known yet" until the mod publishes its state, then A sends its command with {on}; B closes them.
  const auto pad_tap = [&](std::uint32_t buttons) {
    const std::uint64_t lists = grace.menu().lists;
    grace.pad_state(0, buttons, 0, 0, 0, 0, 0, 0);
    frames(game, 2);
    grace.pad_state(0, 0, 0, 0, 0, 0, 0, 0);
    frames(game, 2);
    menu = menu_after(game, grace, lists);
  };
  grace.pad_state(0, 0, 0, 0, 0, 0, 0, 0);  // the pad's first look takes what is held (nothing), and does nothing
  frames(game, 2);
  std::uint32_t packet = 1;
  grace.pad_state(0, XINPUT_GAMEPAD_START, 0, 0, 0, 0, 0, 0);
  frames(game, 2);
  const std::uint32_t start_seen = grace.pad_read(0, XINPUT_GAMEPAD_START, &packet);
  grace.pad_state(0, 0, 0, 0, 0, 0, 0, 0);
  frames(game, 2);
  grace.pad_read(0, 0, &packet);
  const bool quick_open = until_shows(game, grace, "Hush the bell for this session") &&
                          until_shows(game, grace, "Not known yet");
  const std::string hushed =
      R"({"v":1,"t":"state","space":"demo","topic":"lantern.status","rev":1,"body":{"sentence":"Steady.","hushed":false}})";
  bool state_shown = false;
  for (int i = 0; i < 5 && !state_shown; ++i) {  // once the menu watches the bell's topic
    table->publish(mod, hushed.data(), hushed.size());
    state_shown = until_shows(game, grace, "Not known yet", true);
  }
  pad_tap(XINPUT_GAMEPAD_DPAD_DOWN);
  pad_tap(XINPUT_GAMEPAD_DPAD_DOWN);
  pad_tap(XINPUT_GAMEPAD_A);
  const Json hush = take_command(game, table, mod);
  pad_tap(XINPUT_GAMEPAD_B);
  const bool quick_closed = until_shows(game, grace, "Hush the bell for this session", true);
  check(start_seen == 0 && quick_open && state_shown && hush.is_object() && hush["name"] == "bell.hush" &&
            hush["args"] == Json::object({{"on", true}}) && quick_closed,
        "typing: quick switches by the pad's Start",
        "the game saw %#x for Start; the switches %s, the bell's state %s once published; A sent %s; B: %s",
        start_seen, quick_open ? "shown" : "NOT SHOWN", state_shown ? "shown" : "NOT SHOWN",
        hush.is_object() ? hush.dump().c_str() : "NOTHING", quick_closed ? "closed" : "STILL OPEN");
  press(window, VK_DOWN, 0x50);  // a key: the keyboard's hints again for what follows
  menu = menu_after(game, grace, menu.lists);

  // 7. Search: `/` opens it from the page, its results as it is typed; Enter opens the setting's page on its row.
  post_text(window, L"/");
  const bool search_open = until_shows(game, grace, "↑ ↓  Choose    Enter  Open    Esc  Close");
  post_text(window, L"token");
  const bool found = until_shows(game, grace, "Oil merchant's token");
  press(window, VK_RETURN, 0x1C);
  const bool opened = until_focused(game, grace, "setting:lantern.oil_token") &&
                      std::strcmp(grace.menu().page, "demo.behaviour") == 0;
  const std::string opened_on = std::string(grace.menu().page) + ", " + grace.menu().focused;
  ctrl_press('F', 0x21);
  const bool ctrl_f = until_shows(game, grace, "↑ ↓  Choose    Enter  Open    Esc  Close");
  press(window, VK_ESCAPE, kScanEscape);
  const bool closed = until_shows(game, grace, "↑ ↓  Choose    Enter  Open    Esc  Close", true);
  check(search_open && found && opened && ctrl_f && closed, "typing: search",
        "`/` opened it %s; \"token\" found %s; Enter opened %s; Ctrl+F opened it %s; Escape closed it %s",
        search_open ? "yes" : "NO", found ? "the merchant's token" : "NOTHING", opened_on.c_str(),
        ctrl_f ? "yes" : "NO", closed ? "yes" : "NO");

  // 7b. Search across spaces (D219): from the demo space, GraceUI's own Menu size, named "GraceUI › Menu"; Enter
  // switches to GraceUI's space, on the Menu page, its row focused. Then back to the demo space for what follows.
  post_text(window, L"/");
  until_shows(game, grace, "↑ ↓  Choose    Enter  Open    Esc  Close");
  post_text(window, L"menu size");
  const bool across = until_shows(game, grace, "GraceUI \u203A Menu");
  press(window, VK_RETURN, 0x1C);
  const bool switched = until_focused(game, grace, "setting:ui.scale") &&
                        std::strcmp(grace.menu().page, "graceui.menu") == 0;
  const std::string switched_to = std::string(grace.menu().page) + ", " + grace.menu().focused;
  post_text(window, L"/");
  until_shows(game, grace, "↑ ↓  Choose    Enter  Open    Esc  Close");
  post_text(window, L"token");
  const bool from_own = until_shows(game, grace, "Demo space \u203A Behaviour");
  press(window, VK_RETURN, 0x1C);
  const bool back = until_focused(game, grace, "setting:lantern.oil_token") &&
                    std::strcmp(grace.menu().page, "demo.behaviour") == 0;
  check(across && switched && from_own && back, "typing: search across spaces",
        "GraceUI's Menu size found from the demo space %s; Enter opened %s; the demo's token found from GraceUI's %s, "
        "and opened %s", across ? "yes" : "NO", switched_to.c_str(), from_own ? "yes" : "NO", back ? "yes" : "NO");

  // 8. The close routine (G38 (2)): F5 while a form field edits; at the next open the field is not edited, and its
  // text is still there.
  press(window, VK_NEXT, 0x51);
  menu = menu_after(game, grace, grace.menu().lists);
  const bool on_name_again = down_to(game, grace, window, "field:hire/0/name", 24);
  press(window, VK_RETURN, 0x1C);
  until_shows(game, grace, "Enter  Next    Esc  Done    Ctrl+V  Paste");
  post_text(window, L"Ash Moor");
  until_shows(game, grace, "Ash Moor");
  press(window, VK_F5, kScanF5);
  for (int i = 0; i < 100 && grace.menu().open != 0; ++i) {
    frames(game, 1);
    Sleep(20);
  }
  const bool shut = grace.menu().open == 0;
  for (int i = 0; i < 110; ++i) {  // past the 2 s in which a second press of the menu key is the player's exit
    frames(game, 1);
    Sleep(20);
  }
  press(window, VK_F5, kScanF5);
  menu = menu_after(game, grace, grace.menu().lists);
  const bool kept = until_shows(game, grace, "Ash Moor") && menu_says(grace, "Enter  Type    Esc  Back") &&
                    std::strcmp(grace.menu().focused, "field:hire/0/name") == 0;
  check(on_name_again && shut && kept, "typing: the close routine keeps a form's text",
        "F5 while Name was edited closed the menu %s; reopened on %s, not editing, its text kept %s",
        shut ? "yes" : "NO", grace.menu().focused, kept ? "yes" : "NO");
  press(window, VK_F5, kScanF5);
  frames(game, 5);
}

// ---- Master and detail in game (D215): a mod's master list, its first row chosen, the chosen row's member watched
// as a topic of its own and drawn, ↓ moving the watch to the next member, → into the detail and Esc back, and the
// close letting every member go.

// Polls until the mod hears `kind` for `topic` (its sub or unsub frame names it), at most 3 s; other events are passed
// over (a command among them answered ok).
bool heard(Game& game, const GraceUiApi1* table, GraceUiConsumer mod, std::uint32_t kind, const std::string& topic) {
  for (int i = 0; i < 150; ++i) {
    const SpaceEvent event = poll_space(table, mod);
    if (event.status != GRACEUI_OK) {
      return false;
    }
    if (event.kind == kind && event.frame.find("\"topic\":\"" + topic + "\"") != std::string::npos) {
      return true;
    }
    if (event.kind == GRACEUI_EVENT_COMMAND) {
      const std::string ok = R"({"v":1,"t":"result","space":"demo","id":0,"ok":true})";
      table->answer(mod, event.reply, ok.data(), ok.size());
    }
    if (event.kind == GRACEUI_EVENT_NONE) {
      game.frame(kInputColour, PresentWith::present);
      Sleep(20);
    }
  }
  return false;
}

void publish_state(const GraceUiApi1* table, GraceUiConsumer mod, const std::string& topic, std::uint64_t rev,
                   const std::string& body) {
  const std::string frame = R"({"v":1,"t":"state","space":"demo","topic":")" + topic + R"(","rev":)" +
                            std::to_string(rev) + R"(,"body":)" + body + "}";
  table->publish(mod, frame.data(), frame.size());
}

void run_master(const std::wstring& dll) {
  using grace::protocol::Json;
  Game game(false, 1920, 1080);
  const HWND window = game.window();
  cursor_into(window);
  GraceUi grace;
  if (!grace.load(dll)) {
    fatal("graceui.dll did not load, or lacks the test exports");
  }
  const GraceUiApi1* table = start_host(game, grace);
  until_atlas(game, grace);
  const Connected demo = connect(table, request_for("demo", GRACEUI_VERSION_PACK(0, 1, 0), "The demo space", "notices"));
  const grace::pages::BuiltinSpace& space = grace::pages::builtin_spaces()[1];
  Json with_later = Json::parse(space.pages);  // the demo's, with one page of a later increment than it runs
  for (Json& page : with_later["pages"]) {
    if (page["id"] == "demo.year") {
      page["increment"] = "0.6";
    }
  }
  const std::string pages = with_later.dump();
  const GraceUiSpaceDesc desc = game_space(pages, space.settings);
  const GraceUiConsumer mod = demo.answer.consumer;
  check(table->register_pages(mod, &desc) == GRACEUI_OK, "master: register", "the demo space for the game's view");
  press(window, VK_F5, kScanF5);
  GraceUiTestMenu menu = menu_after(game, grace, 0);
  for (int i = 0; i < 16 && std::strcmp(grace.menu().page, "demo.lamps") != 0; ++i) {
    press(window, VK_NEXT, 0x51);
    menu = menu_after(game, grace, grace.menu().lists);
  }
  // 0. A page's presence by its id (D269): the browser's alone and a later increment's absent, the rest present, an
  // unknown page or space none.
  const std::uint32_t log_page = grace.menu_page("demo", "demo.log");
  const std::uint32_t workbench = grace.menu_page("demo", "demo.workbench");
  const std::uint32_t own_menu = grace.menu_page("graceui", "graceui.menu");
  const std::uint32_t later = grace.menu_page("demo", "demo.year");
  const std::uint32_t nowhere = grace.menu_page("demo", "demo.nowhere");
  const std::uint32_t no_space = grace.menu_page("elsewhere", "demo.log");
  check(log_page == 1 && workbench == 0 && own_menu == 1 && later == 0 && nowhere == 2 && no_space == 2,
        "master: a page's presence by its id",
        "demo.log %u, demo.workbench (the browser's alone) %u, graceui.menu %u, demo.year (a later increment's) %u; an "
        "unknown page %u, an unknown space %u", log_page, workbench, own_menu, later, nowhere, no_space);
  // 1. The list's topic watched; once the mod publishes it, its first row is chosen and its member watched.
  const bool on_lamps = std::strcmp(grace.menu().page, "demo.lamps") == 0;
  const bool list_watched = heard(game, table, mod, GRACEUI_EVENT_WATCHED, "lantern.lamps");
  const bool none_yet = until_shows(game, grace, "Choose a lamp to see how it burns.");
  publish_state(table, mod, "lantern.lamps", 1,
                R"({"columns":[{"id":"name","label":"Lamp"},{"id":"place","label":"Where"}],"rows":[{"id":"harbour-mouth","name":"Harbour mouth","place":"The north end of the wall"},{"id":"fish-steps","name":"Fish steps","place":"Halfway along"},{"id":"old-crane","name":"Old crane","place":"The inner end"}]})");
  const bool listed = until_shows(game, grace, "Harbour mouth");
  const bool first_watched = heard(game, table, mod, GRACEUI_EVENT_WATCHED, "lantern.lamp/harbour-mouth");
  const bool focused_first = until_focused(game, grace, "item:lantern.lamps/harbour-mouth");
  publish_state(table, mod, "lantern.lamp/harbour-mouth", 1,
                R"({"tiles":[{"label":"Flame","value":"Tall"}],"facts":{"items":[{"label":"Glass","value":"Green"}]}})");
  const bool drawn = until_shows(game, grace, "Tall") && grace.menu_shows("Green") != 0;
  check(on_lamps && list_watched && none_yet && listed && first_watched && focused_first && drawn,
        "master: the first row chosen, its member watched and drawn",
        "on Lamps %s; the list watched %s; no row yet, its words %s; listed %s; harbour-mouth watched %s, focused %s; "
        "its tiles drawn %s",
        on_lamps ? "yes" : "NO", list_watched ? "yes" : "NO", none_yet ? "shown" : "NOT SHOWN", listed ? "yes" : "NO",
        first_watched ? "yes" : "NO", focused_first ? "yes" : "NO", drawn ? "yes" : "NO");
  const Frame shot = game.frame_and_read(kInputColour, PresentWith::present);
  save_shot(shot, "master-1920x1080.bmp");

  // 2. ↓: the next row chosen; the mod hears the first member let go and the next one watched; its state drawn.
  press(window, VK_DOWN, 0x50);
  const bool let_go = heard(game, table, mod, GRACEUI_EVENT_UNWATCHED, "lantern.lamp/harbour-mouth");
  const bool next_watched = heard(game, table, mod, GRACEUI_EVENT_WATCHED, "lantern.lamp/fish-steps");
  publish_state(table, mod, "lantern.lamp/fish-steps", 1, R"({"tiles":[{"label":"Flame","value":"Low"}]})");
  const bool next_drawn = until_shows(game, grace, "Low") && grace.menu_shows("Tall") == 0;
  // A state for the member let go is taken and goes nowhere.
  publish_state(table, mod, "lantern.lamp/harbour-mouth", 2, R"({"tiles":[{"label":"Flame","value":"Stale"}]})");
  frames(game, 5);
  menu = menu_after(game, grace, grace.menu().lists);
  const bool not_stale = grace.menu_shows("Stale") == 0;
  check(let_go && next_watched && next_drawn && not_stale && std::strcmp(grace.menu().focused, "item:lantern.lamps/fish-steps") == 0,
        "master: ↓ moves the watch to the next member",
        "harbour-mouth let go %s; fish-steps watched %s, drawn %s; the old member's late state shown: %s; focus %s",
        let_go ? "yes" : "NO", next_watched ? "yes" : "NO", next_drawn ? "yes" : "NO", not_stale ? "no" : "YES",
        grace.menu().focused);

  // 3. → into the detail, Esc back to the chosen row; then F5: the menu lets the list and the member go.
  press(window, VK_RIGHT, 0x4D);
  const bool into = until_focused(game, grace, "tab:lamp");
  press(window, VK_ESCAPE, kScanEscape);
  const bool back = until_focused(game, grace, "item:lantern.lamps/fish-steps");
  press(window, VK_F5, kScanF5);
  const bool member_gone = heard(game, table, mod, GRACEUI_EVENT_UNWATCHED, "lantern.lamp/fish-steps");
  check(into && back && member_gone, "master: into the detail and back; the close lets the member go",
        "→ into the detail %s; Esc back to the row %s; F5: the member unwatched %s", into ? "yes" : "NO",
        back ? "yes" : "NO", member_gone ? "yes" : "NO");
  frames(game, 5);

  // 4. A scoped page read a page at a time (G45, D254): Lightings asks for nothing until its scope's topic comes, then
  // for its first page of the season in view; the answer's rows are drawn with Show more, whose press asks with the
  // space's cursor and adds the next page below.
  press(window, VK_F5, kScanF5);
  menu = menu_after(game, grace, menu.lists);
  for (int i = 0; i < 16 && std::strcmp(grace.menu().page, "demo.lightings") != 0; ++i) {
    press(window, VK_NEXT, 0x51);
    menu = menu_after(game, grace, grace.menu().lists);
  }
  const bool on_lightings = std::strcmp(grace.menu().page, "demo.lightings") == 0;
  const bool scope_watched = heard(game, table, mod, GRACEUI_EVENT_WATCHED, "lantern.seasons");
  publish_state(table, mod, "lantern.seasons", 1,
                R"({"choices":[{"id":"winter","label":"This winter"},{"id":"autumn","label":"Last autumn","read_only":true}],"current":"winter"})");
  const bool chooser = until_shows(game, grace, "Season: This winter");
  const SpaceEvent first_page = wait_kind(game, table, mod, GRACEUI_EVENT_COMMAND);
  const Json asked = Json::parse(first_page.frame, nullptr, false);
  const bool asked_winter = asked.is_object() && asked.value("name", "") == "lightings.page" &&
                            asked["args"] == Json::parse(R"({"view":"list","sort":{"key":"at_ms","direction":"descending"},"scope":"winter"})");
  const std::string page_one =
      R"({"v":1,"t":"result","space":"demo","id":0,"ok":true,"body":{"columns":[{"id":"lit","label":"Lit"},{"id":"lamp","label":"Lamp"}],"rows":[{"id":"l60","lit":"Night 60, at dusk","lamp":"North light"},{"id":"l59","lit":"Night 59, in fog","lamp":"Store room"}],"next":"c2","total":3}})";
  const GraceUiStatus answered_one = first_page.kind == GRACEUI_EVENT_COMMAND
                                         ? table->answer(mod, first_page.reply, page_one.data(), page_one.size())
                                         : GRACEUI_REFUSED;
  const bool rows_drawn = until_shows(game, grace, "Night 60, at dusk") && until_shows(game, grace, "3 in all") &&
                          grace.menu_shows("Show more") != 0;
  const bool member_watched = heard(game, table, mod, GRACEUI_EVENT_WATCHED, "lantern.lighting/l60");
  const bool on_more = down_to(game, grace, window, "paging:demo.lightings.list/more", 8);
  press(window, VK_RETURN, 0x1C);
  const SpaceEvent second_page = wait_kind(game, table, mod, GRACEUI_EVENT_COMMAND);
  const Json more = Json::parse(second_page.frame, nullptr, false);
  const bool asked_more = more.is_object() && more["args"].value("cursor", "") == "c2";
  const std::string page_two =
      R"({"v":1,"t":"result","space":"demo","id":0,"ok":true,"body":{"columns":[{"id":"lit","label":"Lit"},{"id":"lamp","label":"Lamp"}],"rows":[{"id":"l58","lit":"Night 58, after the storm","lamp":"Harbour wall"}],"total":3}})";
  const GraceUiStatus answered_two = second_page.kind == GRACEUI_EVENT_COMMAND
                                         ? table->answer(mod, second_page.reply, page_two.data(), page_two.size())
                                         : GRACEUI_REFUSED;
  const bool added = until_shows(game, grace, "Night 58, after the storm") && grace.menu_shows("Night 60, at dusk") != 0 &&
                     until_shows(game, grace, "Show more", true);
  check(on_lightings && scope_watched && chooser && asked_winter && answered_one == GRACEUI_OK && rows_drawn &&
            member_watched && on_more && asked_more && answered_two == GRACEUI_OK && added,
        "master: a scoped list read a page at a time (D254)",
        "on Lightings %s; its scope watched %s, its chooser %s; asked %s; its rows %s, l60 watched %s; Show more %s, "
        "asked %s; the next page added below %s",
        on_lightings ? "yes" : "NO", scope_watched ? "yes" : "NO", chooser ? "shown" : "NOT SHOWN",
        asked.is_object() ? asked["args"].dump().c_str() : "NOTHING", rows_drawn ? "drawn" : "NOT DRAWN",
        member_watched ? "yes" : "NO", on_more ? "focused" : "NOT FOCUSED",
        more.is_object() ? more["args"].dump().c_str() : "NOTHING", added ? "yes" : "NO");
  press(window, VK_F5, kScanF5);
  frames(game, 5);

  // 4b. A list page with a scope (1.36, D429 to D432): Folk's list is the season's and never its plain one first; the
  // chosen row's members, the season's and its own, are watched, and a tab comes with what its member holds and goes with
  // an empty one; with no season to choose, the plain list, the same one chosen and the season's members let go.
  // Each topic is answered as it is watched, as a mod answers: a frame or two after the row was chosen.
  std::map<std::string, std::pair<std::uint64_t, std::string>> folk = {
      {"lantern.seasons", {2, R"({"choices":[{"id":"winter","label":"This winter"}],"current":"winter"})"}},
      {"lantern.folk_all",
       {1, R"({"columns":[{"id":"name","label":"Name"}],"rows":[{"id":"sib","name":"Sib Harrow"},{"id":"ivo","name":"Ivo Farrow"}]})"}},
      {"lantern.folk/winter",
       {1, R"({"columns":[{"id":"name","label":"Name"}],"rows":[{"id":"ivo","name":"Ivo Farrow"},{"id":"wren","name":"Wren Tolley"}]})"}},
      {"lantern.met/winter.ivo", {1, R"({"facts":{"items":[{"label":"Mood","value":"Glad of the light"}]}})"}},
      {"lantern.note/ivo",
       {1, R"({"target":"ivo","rev":1,"fields":[{"id":"brief","label":"In short","kind":"line","value":"Ferries at dusk"}]})"}},
      {"lantern.note/wren",
       {1, R"({"target":"wren","rev":1,"fields":[{"id":"brief","label":"In short","kind":"line","value":"Counts the carts"}]})"}},
  };
  std::vector<std::string> folk_watched;
  std::vector<std::string> folk_let_go;
  const auto serve_folk = [&](const std::function<bool()>& until) {
    for (int i = 0; i < 200; ++i) {
      const SpaceEvent event = poll_space(table, mod);
      const Json frame = Json::parse(event.frame, nullptr, false);
      const std::string topic = frame.is_object() ? frame.value("topic", std::string()) : std::string();
      if (event.kind == GRACEUI_EVENT_UNWATCHED) {
        folk_let_go.push_back(topic);
      } else if (event.kind == GRACEUI_EVENT_WATCHED) {
        folk_watched.push_back(topic);
        if (const auto held = folk.find(topic); held != folk.end()) {
          publish_state(table, mod, topic, held->second.first, held->second.second);
        }
      } else if (event.kind == GRACEUI_EVENT_NONE) {
        if (until()) {
          return true;
        }
        game.frame(kInputColour, PresentWith::present);
        Sleep(10);
      }
    }
    return false;
  };
  const auto among = [](const std::vector<std::string>& list, const char* topic) {
    return std::find(list.begin(), list.end(), topic) != list.end();
  };
  const auto shown = [&](const char* words) { return grace.menu_shows(words) != 0; };
  press(window, VK_F5, kScanF5);
  menu = menu_after(game, grace, menu.lists);
  for (int i = 0; i < 16 && std::strcmp(grace.menu().page, "demo.folk") != 0; ++i) {
    press(window, VK_NEXT, 0x51);
    menu = menu_after(game, grace, grace.menu().lists);
  }
  const bool on_folk = std::strcmp(grace.menu().page, "demo.folk") == 0;
  const bool two_tabs = serve_folk([&] {
    return shown("How they were") && shown("Your notes") && shown("Glad of the light") && !shown("What was said");
  });
  const bool first_ivo = std::strcmp(grace.menu().focused, "item:lantern.folk/ivo") == 0;  // the season's first
  const bool members = among(folk_watched, "lantern.met/winter.ivo") && among(folk_watched, "lantern.note/ivo") &&
                       !among(folk_watched, "lantern.folk_all");
  // Another row: the strip stays while hers are on their way, and once nothing came of the season's, her notes alone.
  press(window, VK_DOWN, 0x50);
  menu = menu_after(game, grace, grace.menu().lists);
  const bool held_on = shown("How they were") && shown("Your notes") && !shown("Glad of the light");
  const bool wren_alone = serve_folk([&] { return shown("Counts the carts") && !shown("How they were"); });
  press(window, VK_UP, 0x48);
  const bool ivo_again = serve_folk([&] { return shown("Glad of the light") && shown("How they were"); });
  publish_state(table, mod, "lantern.met/winter.ivo", 2, "{}");
  const bool one_left = serve_folk([&] { return shown("In short") && !shown("How they were"); });
  folk_let_go.clear();
  publish_state(table, mod, "lantern.seasons", 3, R"({"choices":[]})");
  const bool everyone = serve_folk([&] { return shown("Sib Harrow") && !shown("Wren Tolley") && shown("In short"); }) &&
                        std::strcmp(grace.menu().focused, "item:lantern.folk/ivo") == 0;
  const bool season_gone = among(folk_let_go, "lantern.met/winter.ivo");
  check(on_folk && two_tabs && first_ivo && members && held_on && wren_alone && ivo_again && one_left && everyone &&
            season_gone,
        "master: a list page with a scope: its members, its tabs, its plain list (D429 to D432)",
        "on Folk %s; ivo's two tabs %s, the season's first chosen %s, its members watched and the plain list not %s; the "
        "strip kept for the next row's moment %s, then her notes alone %s; ivo's again %s, and his notes alone once the "
        "season's member is empty %s; with no season the plain list, ivo chosen %s, winter.ivo let go %s",
        on_folk ? "yes" : "NO", two_tabs ? "shown" : "NOT SHOWN", first_ivo ? "yes" : "NO", members ? "yes" : "NO",
        held_on ? "yes" : "NO", wren_alone ? "yes" : "NO", ivo_again ? "yes" : "NO", one_left ? "yes" : "NO",
        everyone ? "yes" : "NO", season_gone ? "yes" : "NO");
  press(window, VK_F5, kScanF5);
  frames(game, 5);

  // 5. A stream in game (D257): the Log's live feed watched with its page; a row the mod publishes is drawn, newest first.
  press(window, VK_F5, kScanF5);
  menu = menu_after(game, grace, menu.lists);
  for (int i = 0; i < 16 && std::strcmp(grace.menu().page, "demo.log") != 0; ++i) {
    press(window, VK_PRIOR, 0x49);
    menu = menu_after(game, grace, grace.menu().lists);
  }
  const bool on_log = std::strcmp(grace.menu().page, "demo.log") == 0;
  const bool log_watched = heard(game, table, mod, GRACEUI_EVENT_WATCHED, "lantern.log");
  const std::string rows =
      R"({"v":1,"t":"rows","space":"demo","topic":"lantern.log","from_seq":1,"rows":[{"time":"19:02","line":"The lantern was lit.","level":"info"},{"time":"19:40","line":"The flame guttered.","level":"warning"}],"dropped":0})";
  const GraceUiStatus published = table->publish(mod, rows.data(), rows.size());
  const bool stream_drawn = until_shows(game, grace, "The flame guttered.") &&
                            grace.menu_shows("The lantern was lit.") != 0 && grace.menu_shows("Shown in the browser view.") == 0;
  check(on_log && log_watched && published == GRACEUI_OK && stream_drawn, "master: a stream's rows drawn in game (D257)",
        "on Log %s; lantern.log watched %s; its rows published %s; drawn %s", on_log ? "yes" : "NO",
        log_watched ? "yes" : "NO", published == GRACEUI_OK ? "ok" : "REFUSED", stream_drawn ? "yes" : "NO");

  // 5b. What opens and a live feed's new rows (D325): a row that comes is tinted under it in the menu's list; the
  // present thread fades the tint out after its second, and the list drops it by 1.3 s; the Journal, opened with
  // Enter, fades in over 100 ms, and closes again at once.
  const GraceUiTestMenu before_new = grace.menu();
  const std::string new_row =
      R"({"v":1,"t":"rows","space":"demo","topic":"lantern.log","from_seq":3,)"
      R"("rows":[{"time":"19:58","line":"The oil ran low.","level":"warning"}],"dropped":0})";
  const GraceUiStatus more_published = table->publish(mod, new_row.data(), new_row.size());
  const bool more_drawn = until_shows(game, grace, "The oil ran low.");
  const std::uint32_t tinted = grace.menu().tints;
  const DWORD tinted_at = GetTickCount();
  for (int i = 0; i < 400 && grace.menu().tints != 0; ++i) {
    frames(game, 1);
    Sleep(10);
  }
  const DWORD untinted_after = GetTickCount() - tinted_at;
  const GraceUiTestMenu after_new = grace.menu();
  check(more_published == GRACEUI_OK && more_drawn && tinted >= 1 && after_new.tints == 0 &&
            after_new.tint_fade_frames > before_new.tint_fade_frames && untinted_after >= 900 && untinted_after <= 2600,
        "master: a live feed's new rows tinted, then the tint faded and gone (D325)",
        "a row published %s, drawn %s; %u tints in the list, none %lu ms later; %u frames drawn with a tint fading",
        more_published == GRACEUI_OK ? "ok" : "REFUSED", more_drawn ? "yes" : "NO", tinted,
        static_cast<unsigned long>(untinted_after), after_new.tint_fade_frames - before_new.tint_fade_frames);
  menu = grace.menu();
  if (std::string_view(menu.focused).starts_with("rail:")) {
    press(window, VK_RIGHT, 0x4D);
    menu = menu_after(game, grace, menu.lists);
  }
  for (int i = 0; i < 20 && std::strcmp(menu.focused, "section:journal") != 0; ++i) {
    press(window, VK_DOWN, 0x50);
    menu = menu_after(game, grace, menu.lists);
  }
  const bool on_journal = std::strcmp(menu.focused, "section:journal") == 0;
  const GraceUiTestMenu before_open = grace.menu();
  press(window, VK_RETURN, 0x1C);
  menu = menu_after(game, grace, menu.lists);
  for (int i = 0; i < 20; ++i) {
    frames(game, 1);
    Sleep(10);
  }
  const GraceUiTestMenu opened_journal = grace.menu();
  press(window, VK_RETURN, 0x1C);  // closed again, so that the page is as the steps below expect
  menu = menu_after(game, grace, menu.lists);
  frames(game, 5);
  const GraceUiTestMenu closed_journal = grace.menu();
  check(on_journal && opened_journal.reveal_fade_frames > before_open.reveal_fade_frames &&
            closed_journal.reveal_fade_frames == opened_journal.reveal_fade_frames,
        "master: a section opened fades in, and closes at once (D325)",
        "on the Journal %s; %u frames drawn with it fading in; %u more after its close", on_journal ? "yes" : "NO",
        opened_journal.reveal_fade_frames - before_open.reveal_fade_frames,
        closed_journal.reveal_fade_frames - opened_journal.reveal_fade_frames);

  // 6. A report's Copy and Save in game (D263): a click on Copy puts the mod's text on Windows' clipboard on the click
  // itself; Save, by its key, sends the mod's command with {}, its answer's words under it.
  publish_state(table, mod, "lantern.report", 2,
                R"({"parts":[{"id":"summary","label":"Summary","optional":false,"fields":[{"label":"Lamp","value":"North light"}]}],)"
                R"("share":{"text":"Lamp report\nLamp: North light\n","file":"lamp-report-2026-11-25.txt"}})");
  const bool shared = until_shows(game, grace, "Copy");
  set_clipboard(window, L"before");
  const bool on_copy = down_to(game, grace, window, "share:lantern.report/copy", 40);  // in view, to be clicked
  frames(game, 3);
  const MenuBounds copy_at = menu_bounds(grace, "share:lantern.report/copy");
  // Its bounds are in the back buffer's pixels; the click is in the client area's, which a display smaller than the
  // window may have cut (Xvfb's 1080 rows less the window's frame): scaled, as the host scales the pointer back.
  RECT client{};
  GetClientRect(window, &client);
  const float to_x = client.right > 0 ? static_cast<float>(client.right) / 1920.0f : 1.0f;
  const float to_y = client.bottom > 0 ? static_cast<float>(client.bottom) / 1080.0f : 1.0f;
  const float cx = (copy_at.row[0] + copy_at.row[2] / 2) * to_x;
  const float cy = (copy_at.row[1] + copy_at.row[3] / 2) * to_y;
  post_mouse(window, WM_MOUSEMOVE, cx, cy);
  frames(game, 2);
  const GraceUiTestInput pointed = grace.input();
  post_mouse(window, WM_LBUTTONDOWN, cx, cy, MK_LBUTTON);
  post_mouse(window, WM_LBUTTONUP, cx, cy);
  const bool said_copied = copy_at.found && until_shows(game, grace, "Copied");
  std::wstring copied = clipboard_text(window);
  std::erase(copied, L'\r');  // the text's line ends as the mod gave them, whatever the clipboard makes of them
  const bool on_clipboard = copied == L"Lamp report\nLamp: North light\n";
  const bool on_save = down_to(game, grace, window, "share:lantern.report/save", 4);
  press(window, VK_RETURN, 0x1C);
  // The page's other commands (its History's first page) may come first: the mod's Save is the one named so.
  SpaceEvent saved;
  Json save;
  for (int i = 0; i < 6; ++i) {
    saved = wait_kind(game, table, mod, GRACEUI_EVENT_COMMAND);
    save = Json::parse(saved.frame, nullptr, false);
    if (saved.kind != GRACEUI_EVENT_COMMAND || (save.is_object() && save.value("name", "") == "report.save")) {
      break;
    }
  }
  const bool sent_save = save.is_object() && save.value("name", "") == "report.save" && save["args"] == Json::object();
  const std::string done =
      R"({"v":1,"t":"result","space":"demo","id":0,"ok":true,"detail":"Saved as Reports\\lamp-report-2026-11-25.txt."})";
  const GraceUiStatus answered_save = saved.kind == GRACEUI_EVENT_COMMAND
                                          ? table->answer(mod, saved.reply, done.data(), done.size())
                                          : GRACEUI_REFUSED;
  const bool said_saved = until_shows(game, grace, "Saved as Reports\\lamp-report-2026-11-25.txt.");
  check(shared && on_copy && said_copied && on_clipboard && on_save && sent_save && answered_save == GRACEUI_OK &&
            said_saved,
        "master: a report's Copy and Save in game (D263)",
        "its buttons %s; Copy in view %s, clicked at %.0f,%.0f (the pointer at %d,%d), Copied %s, the clipboard %s; "
        "Save focused %s, sent %s, answered %s, its words %s",
        shared ? "drawn" : "NOT DRAWN", on_copy ? "yes" : "NO", cx, cy, pointed.imgui_mouse_x, pointed.imgui_mouse_y,
        said_copied ? "shown" : "NOT SHOWN",
        on_clipboard ? "holds the text" : "WITHOUT IT", on_save ? "yes" : "NO",
        saved.frame.empty() ? "NOTHING" : saved.frame.c_str(), answered_save == GRACEUI_OK ? "ok" : "REFUSED",
        said_saved ? "shown" : "NOT SHOWN");
  press(window, VK_F5, kScanF5);
  frames(game, 5);
}

// ---- A slow command in game (D216): the control reads Working… while it waits, and the mod's answer after 11 s,
// past the ordinary 10 s, is still taken.
void run_slow(const std::wstring& dll) {
  Game game(false, 1920, 1080);
  const HWND window = game.window();
  cursor_into(window);
  GraceUi grace;
  if (!grace.load(dll)) {
    fatal("graceui.dll did not load, or lacks the test exports");
  }
  const GraceUiApi1* table = start_host(game, grace);
  until_atlas(game, grace);
  const Connected demo = connect(table, request_for("demo", GRACEUI_VERSION_PACK(0, 1, 0), "The demo space", "notices"));
  const grace::pages::BuiltinSpace& space = grace::pages::builtin_spaces()[1];
  const GraceUiSpaceDesc desc = game_space(space.pages, space.settings);
  const GraceUiConsumer mod = demo.answer.consumer;
  check(table->register_pages(mod, &desc) == GRACEUI_OK, "slow: register", "the demo space for the game's view");
  press(window, VK_F5, kScanF5);
  GraceUiTestMenu menu = menu_after(game, grace, 0);
  press(window, VK_NEXT, 0x51);
  menu = menu_after(game, grace, grace.menu().lists);
  press(window, VK_NEXT, 0x51);
  menu = menu_after(game, grace, grace.menu().lists);
  const bool on_order = down_to(game, grace, window, "section-action:oil/order", 30);
  press(window, VK_RETURN, 0x1C);
  const SpaceEvent command = wait_kind(game, table, mod, GRACEUI_EVENT_COMMAND);
  const bool working = until_shows(game, grace, "Working…");
  // 11 s pass, past the ordinary deadline; the menu still waits, and the mod's answer is taken.
  const std::uint32_t refusals = grace.menu().refusals;
  for (int i = 0; i < 550; ++i) {
    game.frame(kInputColour, PresentWith::present);
    Sleep(20);
  }
  const bool still = grace.menu_shows("Working…") != 0;
  const std::string ok = R"({"v":1,"t":"result","space":"demo","id":0,"ok":true})";
  const GraceUiStatus answered = command.kind == GRACEUI_EVENT_COMMAND
                                     ? table->answer(mod, command.reply, ok.data(), ok.size())
                                     : GRACEUI_FAULT;
  const bool done = until_shows(game, grace, "Order oil") && grace.menu_shows("Working…") == 0;
  check(on_order && command.kind == GRACEUI_EVENT_COMMAND && command.frame.find("\"oil.order\"") != std::string::npos &&
            working && still && answered == GRACEUI_OK && done && grace.menu().refusals == refusals,
        "slow: answered after 11 s",
        "on Order oil %s; the mod polled %s; Working… %s, still after 11 s %s; its answer then %s; the button back %s; "
        "refusals %u",
        on_order ? "yes" : "NO", command.kind == GRACEUI_EVENT_COMMAND ? command.frame.c_str() : "NOTHING",
        working ? "shown" : "NOT SHOWN", still ? "yes" : "NO", status_name(answered), done ? "yes" : "NO",
        grace.menu().refusals - refusals);
  press(window, VK_F5, kScanF5);
  frames(game, 5);
}

// ---- The editor block in game (D217): a document on a family's member drawn on the Lamps page's Your notes tab, a line
// typed and kept through the menu's close, Save sent with the document's revision and its conflict shown, and a slow
// draft's proposal beside its field.
void run_editor(const std::wstring& dll) {
  Game game(false, 1920, 1080);
  const HWND window = game.window();
  cursor_into(window);
  GraceUi grace;
  if (!grace.load(dll)) {
    fatal("graceui.dll did not load, or lacks the test exports");
  }
  const GraceUiApi1* table = start_host(game, grace);
  until_atlas(game, grace);
  const Connected demo = connect(table, request_for("demo", GRACEUI_VERSION_PACK(0, 1, 0), "The demo space", "notices"));
  const grace::pages::BuiltinSpace& space = grace::pages::builtin_spaces()[1];
  const GraceUiSpaceDesc desc = game_space(space.pages, space.settings);
  const GraceUiConsumer mod = demo.answer.consumer;
  check(table->register_pages(mod, &desc) == GRACEUI_OK, "editor: register", "the demo space for the game's view");
  const std::string lamps =
      R"({"columns":[{"id":"name","label":"Lamp"},{"id":"place","label":"Where"}],"rows":[{"id":"harbour-mouth","name":"Harbour mouth","place":"The north end of the wall"},{"id":"fish-steps","name":"Fish steps","place":"Halfway along"}]})";
  const std::string note =
      R"({"target":"harbour-mouth","rev":1,"state":{"word":"Saved","tone":"moss"},"draft_help":"Sent to the demo's own drafter.","fields":[)"
      R"({"id":"brief","label":"Short name","kind":"line","max_chars":24,"value":"Mouth lamp"},)"
      R"({"id":"public.summary","label":"How it looks","kind":"prose","max_words":35,"nullable":true,"value":"A tall lamp behind green glass."},)"
      R"({"id":"sayings","label":"What keepers say of it","kind":"list","max_items":4,"value":["Never let it gutter",{"text":"The old ward line","key":"s3","locked":"Written by hand."}]},)"
      R"({"id":"oil","label":"Oil it burns","kind":"pick","choices_from":"lantern.oils","value":"rapeseed"},)"
      R"({"id":"met","label":"Met","kind":"shown","value":"On the first evening"}]})";
  const std::string oils = R"({"choices":[{"value":"rapeseed","label":"Rapeseed oil"},{"value":"olive","label":"Olive oil"}]})";
  // Opens the Lamps page's Your notes tab, publishing the list, and the note once it is watched.
  const auto open_notes = [&] {
    press(window, VK_F5, kScanF5);
    menu_after(game, grace, 0);
    for (int i = 0; i < 16 && std::strcmp(grace.menu().page, "demo.lamps") != 0; ++i) {
      press(window, VK_NEXT, 0x51);
      menu_after(game, grace, grace.menu().lists);
    }
    const bool list = heard(game, table, mod, GRACEUI_EVENT_WATCHED, "lantern.lamps");
    publish_state(table, mod, "lantern.lamps", 1, lamps);
    const bool row = until_focused(game, grace, "item:lantern.lamps/harbour-mouth");
    press(window, VK_RIGHT, 0x4D);
    const bool detail = until_focused(game, grace, "tab:lamp");
    for (int i = 0; i < 2; ++i) {
      press(window, 'E', 0x12);
      menu_after(game, grace, grace.menu().lists);
    }
    const bool tab = until_focused(game, grace, "tab:yours");
    const bool watched = heard(game, table, mod, GRACEUI_EVENT_WATCHED, "lantern.note/harbour-mouth");
    publish_state(table, mod, "lantern.note/harbour-mouth", 1, note);
    const bool drawn = until_shows(game, grace, "What keepers say of it");
    const bool choices = heard(game, table, mod, GRACEUI_EVENT_WATCHED, "lantern.oils");
    publish_state(table, mod, "lantern.oils", 1, oils);
    return list && row && detail && tab && watched && drawn && choices && until_shows(game, grace, "Rapeseed oil");
  };
  // 1. The document drawn: its state, its fields, a locked item's words, a pick's label from its topic.
  const bool opened = open_notes();
  const bool parts = grace.menu_shows("Mouth lamp") != 0 && grace.menu_shows("Locked: Written by hand.") != 0 &&
                     grace.menu_shows("Restore the previous version") != 0 && grace.menu_shows("6 / 35 words") != 0;
  check(opened && parts, "editor: the document drawn on its tab",
        "the list, the row, the tab, the note watched and drawn, the oils watched: %s; its fields, a locked item, its "
        "buttons, a count: %s", opened ? "yes" : "NO", parts ? "yes" : "NO");
  save_shot(game.frame_and_read(kInputColour, PresentWith::present), "editor-1920x1080.bmp");

  // 2. A line typed, then the menu closed and opened: the edit is still there, unsaved (G38 (2)).
  const bool on_brief = down_to(game, grace, window, "editor:your_notes/0/f/brief", 20);
  press(window, VK_RETURN, 0x1C);
  menu_after(game, grace, grace.menu().lists);
  post_text(window, L"s!");
  const bool typed = until_shows(game, grace, "Mouth lamps!");
  press(window, VK_RETURN, 0x1C);
  const bool unsaved = until_shows(game, grace, "Unsaved changes");
  press(window, VK_F5, kScanF5);
  const bool let_go = heard(game, table, mod, GRACEUI_EVENT_UNWATCHED, "lantern.note/harbour-mouth");
  frames(game, 5);
  // Opened again: on the same page and tab; the space publishes its list and its note again as they are watched.
  press(window, VK_F5, kScanF5);
  menu_after(game, grace, 0);
  const bool list_again = heard(game, table, mod, GRACEUI_EVENT_WATCHED, "lantern.lamps");
  publish_state(table, mod, "lantern.lamps", 2, lamps);
  const bool note_again = heard(game, table, mod, GRACEUI_EVENT_WATCHED, "lantern.note/harbour-mouth");
  publish_state(table, mod, "lantern.note/harbour-mouth", 2, note);
  const bool reopened = let_go && list_again && note_again;
  const bool kept = until_shows(game, grace, "Mouth lamps!") && grace.menu_shows("Unsaved changes") != 0;
  check(on_brief && typed && unsaved && reopened && kept, "editor: a typed edit kept through the menu's close",
        "on the brief %s; typed %s; Unsaved %s; the close let the note go, the open watched it again: %s; the edit "
        "still there %s", on_brief ? "yes" : "NO", typed ? "yes" : "NO", unsaved ? "yes" : "NO",
        reopened ? "yes" : "NO", kept ? "yes" : "NO");

  // 3. Save: the document with its revision; the mod answers conflict, and the view says so and offers Reload.
  for (int i = 0; i < 12 && std::strcmp(grace.menu().focused, "editor:your_notes/0/save") != 0; ++i) {
    press(window, VK_UP, 0x48);
    menu_after(game, grace, grace.menu().lists);
  }
  const bool on_save = std::strcmp(grace.menu().focused, "editor:your_notes/0/save") == 0;
  press(window, VK_RETURN, 0x1C);
  const SpaceEvent save = wait_kind(game, table, mod, GRACEUI_EVENT_COMMAND);
  const grace::protocol::Json sent = grace::protocol::Json::parse(save.frame, nullptr, false);
  const bool args = sent.is_object() && sent.value("name", "") == "note.save" && sent.contains("args") &&
                    sent["args"].value("rev", 0) == 1 && sent["args"]["doc"].value("brief", "") == "Mouth lamps!" &&
                    !sent["args"]["doc"].contains("met");
  const std::string conflict = R"({"v":1,"t":"result","space":"demo","id":0,"error":"conflict"})";
  const GraceUiStatus answered = save.kind == GRACEUI_EVENT_COMMAND
                                     ? table->answer(mod, save.reply, conflict.data(), conflict.size())
                                     : GRACEUI_FAULT;
  const bool band = until_shows(game, grace, "Changed elsewhere since you opened it.") &&
                    grace.menu_shows("Reload") != 0;
  check(on_save && args && answered == GRACEUI_OK && band, "editor: Save sent; a conflict shown with Reload",
        "on Save %s; sent %s; answered %s; the conflict's band and Reload %s", on_save ? "yes" : "NO",
        save.kind == GRACEUI_EVENT_COMMAND ? save.frame.c_str() : "NOTHING", status_name(answered),
        band ? "shown" : "NOT SHOWN");
  save_shot(game.frame_and_read(kInputColour, PresentWith::present), "editor-conflict-1920x1080.bmp");

  // 4. A draft, slow: Working… while it runs; its proposal beside the field with Use this; Use this takes it.
  const bool on_notes = down_to(game, grace, window, "editor:your_notes/0/notes", 12);
  press(window, VK_RETURN, 0x1C);
  menu_after(game, grace, grace.menu().lists);
  post_text(window, L"sea");
  frames(game, 5);
  press(window, VK_ESCAPE, kScanEscape);
  menu_after(game, grace, grace.menu().lists);
  const bool on_draft = down_to(game, grace, window, "editor:your_notes/0/draft", 3);
  press(window, VK_RETURN, 0x1C);
  const SpaceEvent asked = wait_kind(game, table, mod, GRACEUI_EVENT_COMMAND);
  const bool working = until_shows(game, grace, "Working…");
  const bool notes_sent = asked.frame.find("\"note.draft\"") != std::string::npos &&
                          asked.frame.find("\"notes\":\"sea\"") != std::string::npos;
  const std::string proposal =
      R"({"v":1,"t":"result","space":"demo","id":0,"ok":true,"body":{"draft":{"brief":"Sea lamp"},"notice":""}})";
  const GraceUiStatus drafted = asked.kind == GRACEUI_EVENT_COMMAND
                                    ? table->answer(mod, asked.reply, proposal.data(), proposal.size())
                                    : GRACEUI_FAULT;
  const bool beside = until_shows(game, grace, "Sea lamp") && grace.menu_shows("Use this") != 0 &&
                      grace.menu_shows("Working…") == 0;
  save_shot(game.frame_and_read(kInputColour, PresentWith::present), "editor-draft-1920x1080.bmp");
  const bool on_use = down_to(game, grace, window, "editor:your_notes/0/use/brief", 12);
  press(window, VK_RETURN, 0x1C);
  const bool used = until_shows(game, grace, "Use this", true) && grace.menu_shows("Mouth lamps!") == 0;
  check(on_notes && on_draft && working && notes_sent && drafted == GRACEUI_OK && beside && on_use && used,
        "editor: a slow draft's proposal used",
        "notes %s, Draft %s; sent %s; Working… %s; answered %s; its proposal beside the field %s; Use this %s, taken %s",
        on_notes ? "yes" : "NO", on_draft ? "yes" : "NO", asked.kind == GRACEUI_EVENT_COMMAND ? asked.frame.c_str() : "NOTHING",
        working ? "shown" : "NOT SHOWN", status_name(drafted), beside ? "yes" : "NO", on_use ? "yes" : "NO",
        used ? "yes" : "NO");

  // 5. A save whose answer names another row (D218): the list chooses it, its note is watched, and Save keeps focus
  // once that note is drawn.
  for (int i = 0; i < 16 && std::strcmp(grace.menu().focused, "editor:your_notes/0/save") != 0; ++i) {
    press(window, VK_UP, 0x48);
    menu_after(game, grace, grace.menu().lists);
  }
  const bool on_save_again = std::strcmp(grace.menu().focused, "editor:your_notes/0/save") == 0;
  press(window, VK_RETURN, 0x1C);
  const SpaceEvent saved = wait_kind(game, table, mod, GRACEUI_EVENT_COMMAND);
  const std::string chosen = R"({"v":1,"t":"result","space":"demo","id":0,"ok":true,"body":{"chosen":"fish-steps"}})";
  const GraceUiStatus took = saved.kind == GRACEUI_EVENT_COMMAND
                                 ? table->answer(mod, saved.reply, chosen.data(), chosen.size())
                                 : GRACEUI_FAULT;
  const bool next_note = heard(game, table, mod, GRACEUI_EVENT_WATCHED, "lantern.note/fish-steps");
  std::string fish = note;
  fish.replace(fish.find("harbour-mouth"), std::strlen("harbour-mouth"), "fish-steps");
  fish.replace(fish.find("Mouth lamp"), std::strlen("Mouth lamp"), "Steps lamp");
  publish_state(table, mod, "lantern.note/fish-steps", 1, fish);
  const bool drawn_next = until_shows(game, grace, "Steps lamp");
  const bool focus_kept = until_focused(game, grace, "editor:your_notes/0/save");
  check(on_save_again && took == GRACEUI_OK && next_note && drawn_next && focus_kept,
        "editor: a save's answer chooses the next row",
        "on Save %s; answered with fish-steps %s; its note watched %s, drawn %s; focus back on Save %s; focus %s",
        on_save_again ? "yes" : "NO", status_name(took), next_note ? "yes" : "NO", drawn_next ? "yes" : "NO",
        focus_kept ? "yes" : "NO", grace.menu().focused);
  press(window, VK_F5, kScanF5);
  frames(game, 5);
}

// The menu's pointer in a game that recentres its cursor every frame and reads the mouse as raw input, as the owner met
// it in the real game (D232): the pointer moves by the mouse's own motion, keeps where it was moved, and is not pulled
// back to the centre by the game's cursor.
// The menu across an Alt+Tab (G40), and Tab in it (G41): Tab moves no focus; the focus's loss lets go of input but
// keeps the menu, which takes input again on the focus's return on the same page and row; danger while it is away
// closes it, and the return finds it closed.
void run_menu_away(const std::wstring& dll) {
  Game game(false, 1280, 720);
  const HWND window = game.window();
  cursor_into(window);
  GraceUi grace;
  if (!grace.load(dll)) {
    fatal("graceui.dll did not load, or lacks the test exports");
  }
  start_host(game, grace);
  until_atlas(game, grace);
  press(window, VK_F5, kScanF5);
  GraceUiTestMenu menu = menu_after(game, grace, 0);
  press(window, VK_RIGHT, 0x4D);  // into the page
  menu = menu_after(game, grace, menu.lists);
  press(window, VK_DOWN, 0x50);
  menu = menu_after(game, grace, menu.lists);
  const std::string page = menu.page;
  const std::string row = menu.focused;

  // 1. Tab, and Shift+Tab, move no focus (G41).
  press(window, VK_TAB, 0x0F);
  frames(game, 4);
  menu = grace.menu();
  const bool tab_still = menu.open == 1 && page == menu.page && row == menu.focused;
  check(tab_still && !row.empty(), "menu away: Tab moves no focus",
        "on %s at %s; after Tab: %s at %s, %s", page.c_str(), row.c_str(), menu.page, menu.focused,
        menu.open == 1 ? "open" : "CLOSED");

  // 2. Away: another window takes the activation and the focus, as an Alt+Tab does.
  const auto take_focus = [&]() {
    const HWND other = CreateWindowExW(0, L"GraceHarness", L"other", WS_OVERLAPPEDWINDOW, 700, 400, 200, 120, nullptr,
                                       nullptr, GetModuleHandleW(nullptr), nullptr);
    ShowWindow(other, SW_SHOW);
    SetForegroundWindow(other);
    SetFocus(other);
    pump_messages();
    frames(game, 3);
    return other;
  };
  const auto give_back = [&](HWND other) {
    if (other != nullptr) {
      DestroyWindow(other);
    }
    cursor_into(window);
    pump_messages();
    frames(game, 3);
  };
  const auto alike = [](const Frame& a, const Frame& b, UINT width, UINT height) {  // the share of the pixels unchanged
    std::size_t same = 0;
    for (UINT y = 0; y < height; ++y) {
      for (UINT x = 0; x < width; ++x) {
        same += a.at(x, y) == b.at(x, y) ? 1u : 0u;
      }
    }
    return static_cast<double>(same) / (static_cast<double>(width) * height);
  };
  const Frame open_shot = game.frame_and_read(kInputColour, PresentWith::present);
  const GraceUiTestInput before_away = grace.input();
  HWND other = take_focus();
  const GraceUiTestMenu away = grace.menu();
  const GraceUiTestInput away_input = grace.input();
  // 2b. Away, it stays on the screen (G49): the same picture but for its pointer and its field's caret, and laid out
  // again for the display's size; no frame without it, on the way there or back.
  Sleep(300);
  frames(game, 10);
  const Frame away_shot = game.frame_and_read(kInputColour, PresentWith::present);
  const double kept = alike(open_shot, away_shot, 1280, 720);
  const GraceUiTestMenu away_later = grace.menu();
  game.resize(960, 540);
  GraceUiTestMenu smaller = away_later;
  for (int i = 0; i < 100 && smaller.lists == away_later.lists; ++i) {
    frames(game, 1);
    Sleep(10);
    smaller = grace.menu();
  }
  frames(game, 3);
  const Frame small_shot = game.frame_and_read(kInputColour, PresentWith::present);
  game.resize(1280, 720);
  for (int i = 0; i < 100 && grace.menu().lists == smaller.lists; ++i) {
    frames(game, 1);
    Sleep(10);
  }
  frames(game, 3);
  const double again = alike(open_shot, game.frame_and_read(kInputColour, PresentWith::present), 1280, 720);
  const GraceUiTestMenu resized = grace.menu();
  // 3. Back: the menu takes input again, on the same page and row.
  if (other != nullptr) {
    DestroyWindow(other);
  }
  cursor_into(window);
  pump_messages();
  std::uint32_t faintest = 1000;
  for (int i = 0; i < 200 && (i < 20 || grace.menu().open == 0); ++i) {
    frames(game, 1);
    faintest = std::min(faintest, grace.menu().alpha_milli);
  }
  menu = menu_after(game, grace, resized.lists);
  const GraceUiTestInput back_input = grace.input();
  check(kept > 0.9 && away.alpha_milli == 1000 && away_later.alpha_milli == 1000 && small_shot.width == 960 &&
            smaller.scale < away_later.scale && again > 0.9 && faintest == 1000,
        "menu away: it stays on the screen meanwhile (G49)",
        "away: %.2f%% of the picture as it was, alpha %u and %u; the display at 960x540: laid out at %.2f (was %.2f); back "
        "at 1280x720: %.2f%%; the faintest frame of the return: %u of 1000",
        kept * 100, away.alpha_milli, away_later.alpha_milli, static_cast<double>(smaller.scale),
        static_cast<double>(away_later.scale), again * 100, faintest);
  const bool back = menu.open == 1 && page == menu.page && row == menu.focused &&
                    back_input.holder_kind == GRACEUI_TEST_KIND_MENU;
  check(away.open == 0 && away_input.holder_kind == 0 && away_input.last_close_reason == GRACEUI_TEST_CLOSED_FOCUS_LOST &&
            back,
        "menu away: it lets go at an Alt+Tab and takes input again on the return",
        "away: menu %s, holder %u (%s); back: menu %s on %s at %s, holder %u", away.open == 1 ? "HOLDING" : "let go",
        away_input.holder_kind, reason_name(away_input.last_close_reason), menu.open == 1 ? "open" : "CLOSED",
        menu.page, menu.focused, back_input.holder_kind);
  // The window's place and its focus messages, as the spike observer reports them (D238).
  check(before_away.foreground == 1 && before_away.has_focus == 1 && away_input.foreground == 0 &&
            away_input.has_focus == 0 && away_input.focus_lost > before_away.focus_lost && back_input.foreground == 1 &&
            back_input.has_focus == 1 && back_input.focus_gained > away_input.focus_gained,
        "menu away: the window's focus counted (D238)",
        "before: %s, %s; away: %s, %s, focus lost %u time(s); back: %s, %s, focus gained %u time(s)",
        before_away.foreground == 1 ? "in front" : "NOT IN FRONT", before_away.has_focus == 1 ? "focused" : "NOT FOCUSED",
        away_input.foreground == 0 ? "behind" : "STILL IN FRONT", away_input.has_focus == 0 ? "unfocused" : "STILL FOCUSED",
        away_input.focus_lost - before_away.focus_lost, back_input.foreground == 1 ? "in front" : "NOT IN FRONT",
        back_input.has_focus == 1 ? "focused" : "NOT FOCUSED", back_input.focus_gained - away_input.focus_gained);

  // 4. Away again, and danger meanwhile: the menu closes, and the return finds it closed (invariant 9).
  other = take_focus();
  grace.set_world(GRACEUI_TEST_WORLD_DANGER);
  frames(game, 3);
  const std::uint32_t in_danger = grace.menu().alpha_milli;
  grace.set_world(0);
  frames(game, 2);
  give_back(other);
  frames(game, 3);
  const GraceUiTestMenu after_danger = grace.menu();
  const GraceUiTestInput after_input = grace.input();
  check(after_danger.open == 0 && after_input.holder_kind == 0 && in_danger == 0, "menu away: danger while away closes it",
        "in danger while away: drawn at %u of 1000; after the focus's return: menu %s, holder %u", in_danger,
        after_danger.open == 1 ? "OPEN AGAIN" : "closed", after_input.holder_kind);

  // 5. The application told it is behind, then in front, and no WM_SETFOCUS with it: nothing opens behind, and the menu
  // opens again in front (D378).
  SendMessageW(window, WM_ACTIVATEAPP, FALSE, 0);
  press(window, VK_F5, kScanF5);
  frames(game, 5);
  const bool behind = grace.menu().open == 1;
  SendMessageW(window, WM_ACTIVATEAPP, TRUE, 0);
  press(window, VK_F5, kScanF5);
  frames(game, 5);
  const bool in_front = grace.menu().open == 1;
  check(!behind && in_front, "menu away: no menu behind, and one in front again without a focus message (D378)",
        "F5 after WM_ACTIVATEAPP off: %s; after it on: %s", behind ? "OPEN" : "closed", in_front ? "open" : "CLOSED");

  // 6. The same with the menu open: it takes input again, never left on the screen without it; and danger that came and
  // went between two frames while it was away has closed it (invariant 9). Its fade in is over first, so that what is
  // drawn while away is the whole menu, however quick the frames.
  for (int i = 0; i < 100 && grace.menu().alpha_milli < 1000; ++i) {
    frames(game, 1);
  }
  SendMessageW(window, WM_ACTIVATEAPP, FALSE, 0);
  frames(game, 5);
  const GraceUiTestMenu kept_there = grace.menu();
  SendMessageW(window, WM_ACTIVATEAPP, TRUE, 0);
  for (int i = 0; i < 100 && grace.menu().open == 0; ++i) {
    frames(game, 1);
  }
  const GraceUiTestMenu taken_again = grace.menu();
  SendMessageW(window, WM_ACTIVATEAPP, FALSE, 0);
  frames(game, 5);
  grace.set_world(GRACEUI_TEST_WORLD_DANGER);
  grace.set_world(0);
  frames(game, 1);
  const std::uint32_t after_moment = grace.menu().alpha_milli;
  SendMessageW(window, WM_ACTIVATEAPP, TRUE, 0);
  frames(game, 10);
  const bool stays_closed = grace.menu().open == 0;
  check(kept_there.open == 0 && kept_there.alpha_milli == 1000 && taken_again.open == 1 && after_moment == 0 && stays_closed,
        "menu away: back in front without a focus message, and a moment of danger (G49)",
        "away: %s, drawn at %u of 1000; WM_ACTIVATEAPP on: %s; danger for a moment while away: drawn at %u, then %s",
        kept_there.open == 0 ? "let go" : "HOLDING", kept_there.alpha_milli, taken_again.open == 1 ? "open" : "NOT OPEN",
        after_moment, stays_closed ? "closed" : "OPEN AGAIN");
}

// ---- G42: the menu's focus ring shows after a key or the pad and goes with the mouse; the focus stays. Read from the
// test export and from the frame's pixels: gold.hi in the band just outside the focused control's box.
int ring_pixels(const Frame& frame, const MenuBounds& at) {
  if (!at.found) {
    return -1;
  }
  const auto near_gold_hi = [](std::uint32_t pixel) {
    return std::abs(channel(pixel, 0) - 0xE3) <= 24 && std::abs(channel(pixel, 8) - 0xC5) <= 24 &&
           std::abs(channel(pixel, 16) - 0x79) <= 24;
  };
  int count = 0;
  const int y = static_cast<int>(at.control[1] + at.control[3] / 2);
  const int left = static_cast<int>(at.control[0]);
  const int right = static_cast<int>(at.control[0] + at.control[2]);
  for (int d = 1; d <= 12; ++d) {
    for (const int x : {left - d, right + d - 1}) {
      if (x >= 0 && y >= 0 && x < static_cast<int>(frame.width) && y < static_cast<int>(frame.height) &&
          near_gold_hi(frame.at(static_cast<UINT>(x), static_cast<UINT>(y)))) {
        ++count;
      }
    }
  }
  return count;
}

void run_menu_focus_ring(const std::wstring& dll) {
  Game game(false, 1920, 1080);
  const HWND window = game.window();
  cursor_into(window);
  GraceUi grace;
  if (!grace.load(dll)) {
    fatal("graceui.dll did not load, or lacks the test exports");
  }
  start_host(game, grace);
  until_atlas(game, grace);
  press(window, VK_F5, kScanF5);
  GraceUiTestMenu menu = menu_after(game, grace, 0);
  frames(game, 3);
  menu = grace.menu();
  const std::string first(menu.focused);
  const int at_open = ring_pixels(game.frame_and_read(kInputColour, PresentWith::present), menu_bounds(grace, menu.focused));
  const std::uint32_t shown_at_open = menu.focus_shown;
  // A key: the ring shows where the keys act.
  press(window, VK_DOWN, 0x50);
  menu = menu_after(game, grace, menu.lists);
  frames(game, 2);
  menu = grace.menu();
  const std::string after_key(menu.focused);
  const int with_key = ring_pixels(game.frame_and_read(kInputColour, PresentWith::present), menu_bounds(grace, menu.focused));
  const std::uint32_t shown_with_key = menu.focus_shown;
  // The mouse: the ring goes, the focus stays.
  inject_mouse(6, 3, MOUSEEVENTF_MOVE);
  settle();
  menu = menu_after(game, grace, menu.lists);
  frames(game, 2);
  menu = grace.menu();
  const int with_mouse = ring_pixels(game.frame_and_read(kInputColour, PresentWith::present), menu_bounds(grace, menu.focused));
  check(shown_at_open == 0 && at_open == 0 && shown_with_key == 1 && with_key > 0 && after_key != first &&
            menu.focus_shown == 0 && with_mouse == 0 && std::string(menu.focused) == after_key,
        "menu focus ring: after a key, gone with the mouse (G42)",
        "at open on %s: %s (%d gold pixels beside it); a key, on %s: %s (%d); the mouse: %s (%d), the focus %s",
        first.c_str(), shown_at_open != 0 ? "SHOWN" : "hidden", at_open, after_key.c_str(),
        shown_with_key != 0 ? "shown" : "HIDDEN", with_key, menu.focus_shown != 0 ? "SHOWN" : "hidden", with_mouse,
        std::string(menu.focused) == after_key ? "kept" : "MOVED");
  press(window, VK_F5, kScanF5);
  frames(game, 2);
}

// ---- Pad mode (D242, §5.4): the menu by pad alone once F5 has opened it (D33: no pad chord opens it by default), the
// pad-only walkthrough of v1.0's exit checks. The key hints become the pad's; LT and RT walk every page the keyboard's
// Page Up and Page Down walk, in the same order; the D-pad changes a setting and X resets it; Y opens search and B
// closes it; View hides and shows the hints; the right stick scrolls the page with focus kept; a key gives the keyboard's
// hints back; B goes to the rail and closes the menu, and that B never reaches the game. 900 by 1080: narrow enough for
// the Menu page's words to wrap past its display, so that there is something to scroll.
void run_menu_pad(const std::wstring& dll) {
  Game game(false, 900, 1080);
  const HWND window = game.window();
  cursor_into(window);
  GraceUi grace;
  if (!grace.load(dll)) {
    fatal("graceui.dll did not load, or lacks the test exports");
  }
  // Steam's library, as the game has it loaded: the harness's stand-in, which records what GraceUI asks of it (D275).
  const HMODULE steam = LoadLibraryW(L"grace-harness-steam.dll");
  using SteamCalls = void (*)(LONG*);
  // SAFETY: the stand-in's own export, of this type (steam.c).
  const auto steam_calls = steam != nullptr ? reinterpret_cast<SteamCalls>(reinterpret_cast<void*>(
                                                  GetProcAddress(steam, "GraceHarnessSteam_Calls")))
                                            : nullptr;
  if (steam_calls == nullptr) {
    fatal("grace-harness-steam.dll did not load");
  }
  grace.set_steam_module(L"grace-harness-steam.dll");
  using SteamSwitchFn = void (*)(LONG);
  // SAFETY: the stand-in's own export, of this type (steam.c).
  const auto steam_decline = reinterpret_cast<SteamSwitchFn>(
      reinterpret_cast<void*>(GetProcAddress(steam, "GraceHarnessSteam_SetDecline")));
  const auto calls = [&] {
    std::array<LONG, 8> out{};
    steam_calls(out.data());
    return out;
  };
  start_host(game, grace);
  until_atlas(game, grace);
  press(window, VK_F5, kScanF5);
  GraceUiTestMenu menu = menu_after(game, grace, 0);
  const std::string first(menu.page);
  const auto walk = [&](const std::function<void()>& step) {  // pages from here until the walk stops or comes round
    std::vector<std::string> pages{std::string(menu.page)};
    for (int i = 0; i < 40; ++i) {
      step();
      menu = menu_after(game, grace, menu.lists);
      const std::string page(menu.page);
      if (page == pages.back() || page == pages.front()) {
        break;
      }
      pages.push_back(page);
    }
    return pages;
  };
  const auto pad_press = [&](std::uint32_t buttons, std::uint32_t left_trigger = 0, std::uint32_t right_trigger = 0) {
    grace.pad_state(0, buttons, left_trigger, right_trigger, 0, 0, 0, 0);
    frames(game, 2);
    grace.pad_state(0, 0, 0, 0, 0, 0, 0, 0);
    frames(game, 2);
  };
  const auto pad_menu = [&](std::uint32_t buttons, std::uint32_t left_trigger = 0, std::uint32_t right_trigger = 0) {
    const std::uint64_t lists = grace.menu().lists;
    pad_press(buttons, left_trigger, right_trigger);
    menu = menu_after(game, grace, lists);
  };
  const std::vector<std::string> by_keys = walk([&] { press(window, VK_NEXT, 0x51); });
  const std::string keyboard_footer(menu.footer);
  const std::uint32_t pad_mode_with_keys = menu.pad_mode;
  // The pad from here on. Its first look takes what is held (nothing) and does nothing (§5.2).
  grace.pad_state(0, 0, 0, 0, 0, 0, 0, 0);
  frames(game, 2);
  std::vector<std::string> by_lt = walk([&] { pad_press(0, 255, 0); });
  std::reverse(by_lt.begin(), by_lt.end());
  const std::string pad_footer(menu.footer);
  const std::uint32_t pad_mode = menu.pad_mode;
  const std::uint32_t ring = menu.focus_shown;
  save_shot(game.frame_and_read(kInputColour, PresentWith::present), "menu-pad.bmp");  // GRACE_SHOTS: the pad's hints
  const std::vector<std::string> by_rt = walk([&] { pad_press(0, 0, 255); });
  check(by_keys.size() >= 5 && by_rt == by_keys && by_lt == by_keys && pad_mode_with_keys == 0 && pad_mode == 1 &&
            ring == 1 && keyboard_footer.find("Esc  ") != std::string::npos &&
            pad_footer.find("B  ") != std::string::npos && pad_footer.find("Esc") == std::string::npos,
        "menu by pad: every page",
        "Page Down walked %zu pages from %s; LT walked them back (%s) and RT on again (%s); the hints with keys \"%s\" "
        "(pad mode %u), with the pad \"%s\" (pad mode %u, the ring %s)",
        by_keys.size(), first.c_str(), by_lt == by_keys ? "the same" : "NOT THE SAME",
        by_rt == by_keys ? "the same" : "NOT THE SAME", keyboard_footer.c_str(), pad_mode_with_keys,
        pad_footer.c_str(), pad_mode, ring != 0 ? "shown" : "HIDDEN");

  // Back to the Menu page by LT; its first setting is Menu size (ui.scale): the D-pad changes it, X resets it.
  for (int i = 0; i < 40 && std::string_view(menu.page) != "graceui.menu"; ++i) {
    pad_menu(0, 255, 0);
  }
  const std::string scale_before = grace.setting("ui.scale");
  const std::string focus(menu.focused);
  pad_menu(XINPUT_GAMEPAD_DPAD_RIGHT);
  const std::string scale_changed = grace.setting("ui.scale");
  const std::string slider_footer(menu.footer);
  pad_menu(XINPUT_GAMEPAD_X);
  const std::string scale_reset = grace.setting("ui.scale");
  check(std::string_view(menu.page) == "graceui.menu" && focus == "setting:ui.scale" && scale_before == "1.25" &&
            std::fabs(std::stod(scale_changed.empty() ? "0" : scale_changed) - 1.3) < 0.001 &&
            scale_reset == "1.25" &&
            slider_footer == "D-pad ← →  Change    A  Type    X  Reset    B  Back",  // A types, Steam able (D326)
        "menu by pad: a setting",
        "on %s, %s: %s, the D-pad's → made it %s, X reset it to %s; the hints \"%s\"", menu.page, focus.c_str(),
        scale_before.c_str(), scale_changed.c_str(), scale_reset.c_str(), slider_footer.c_str());

  // Y: search, with the pad's hints for it; B closes it. View: the hints hidden, then shown.
  pad_menu(XINPUT_GAMEPAD_Y);
  const std::string search_focus(menu.focused);
  const std::string search_footer(menu.footer);
  const std::array<LONG, 8> at_y = calls();
  pad_menu(XINPUT_GAMEPAD_B);
  const std::string after_search_footer(menu.footer);
  const std::array<LONG, 8> at_b = calls();
  pad_menu(XINPUT_GAMEPAD_BACK);
  const std::uint32_t hidden = menu.hints_shown;
  const std::string hidden_footer(menu.footer);
  pad_menu(XINPUT_GAMEPAD_BACK);
  check(search_focus == "search" && search_footer == "D-pad ↑ ↓  Choose    A  Open    B  Close" &&
            after_search_footer != search_footer && hidden == 0 && hidden_footer.empty() && menu.hints_shown == 1 &&
            !std::string(menu.footer).empty(),
        "menu by pad: search and the hints",
        "Y: focus on %s, the hints \"%s\"; B: \"%s\"; View: the hints %s (\"%s\"); View again: %s (\"%s\")",
        search_focus.c_str(), search_footer.c_str(), after_search_footer.c_str(), hidden == 0 ? "hidden" : "SHOWN",
        hidden_footer.c_str(), menu.hints_shown != 0 ? "shown" : "HIDDEN", menu.footer);

  // Steam's floating keyboard (§5.6, D275): Y's search field, edited from the pad, opened it once, one line, beside the
  // field and within the window, on the newest accessor; B let the field go and closed it. Search opened from the
  // keyboard opens none.
  press(window, VK_OEM_2, 0x35);
  menu = menu_after(game, grace, menu.lists);
  const std::string key_search(menu.focused);
  press(window, VK_ESCAPE, 0x01);
  menu = menu_after(game, grace, menu.lists);
  const std::array<LONG, 8> after_keys = calls();
  const bool beside = at_y[3] >= 0 && at_y[4] >= 0 && at_y[5] > 0 && at_y[6] > 0 && at_y[3] + at_y[5] <= 900 &&
                      at_y[4] + at_y[6] <= 1080;
  check(at_y[0] == 1 && at_y[1] == 0 && at_y[2] == 0 && beside && at_y[7] == 1 && at_b[0] == 1 && at_b[1] == 1 &&
            key_search == "search" && after_keys[0] == 1 && after_keys[1] == 1,
        "menu by pad: Steam's floating keyboard",
        "Y: shown %ld, closed %ld, mode %ld, at %ld,%ld %ldx%ld (%s), on the newest accessor: %s; B: shown %ld, closed "
        "%ld; search by the keyboard (focus on %s), then Esc: shown %ld, closed %ld",
        at_y[0], at_y[1], at_y[2], at_y[3], at_y[4], at_y[5], at_y[6], beside ? "in the window" : "OUTSIDE IT",
        at_y[7] != 0 ? "yes" : "NO", at_b[0], at_b[1], key_search.c_str(), after_keys[0], after_keys[1]);

  // The right stick, held down for half a second, then up for longer: the page moves under the focus, which stays,
  // and comes back to where it was. Menu size at its largest first (1.5), so that the page runs past its display.
  for (int i = 0; i < 20 && std::string_view(menu.focused) != "setting:ui.scale"; ++i) {
    pad_menu(XINPUT_GAMEPAD_DPAD_DOWN);  // from search back onto the page's first setting
  }
  for (int i = 0; i < 6; ++i) {
    pad_menu(XINPUT_GAMEPAD_DPAD_RIGHT);
  }
  const std::string largest = grace.setting("ui.scale");
  const std::string held(menu.focused);
  const std::uint32_t inputs_before = menu.inputs;
  const float y_before = menu_bounds(grace, held.c_str()).row[1];
  const auto stick = [&](std::int32_t right_y, DWORD ms) {
    const DWORD start = GetTickCount();
    while (GetTickCount() - start < ms) {
      grace.pad_state(0, 0, 0, 0, 0, 0, 0, right_y);
      game.frame(kInputColour, PresentWith::present);
      Sleep(10);
    }
    grace.pad_state(0, 0, 0, 0, 0, 0, 0, 0);
    menu = menu_after(game, grace, grace.menu().lists);
  };
  stick(-32767, 500);
  const float y_down = menu_bounds(grace, held.c_str()).row[1];
  const std::string focus_down(menu.focused);
  const std::uint32_t inputs_down = menu.inputs - inputs_before;
  stick(32767, 1500);
  const float y_back = menu_bounds(grace, held.c_str()).row[1];
  pad_menu(XINPUT_GAMEPAD_X);  // Menu size back to its default
  // The page moves as far as it runs past its display (the view bounds the scroll), here a little, by several steps.
  check(inputs_down >= 3 && y_down < y_before - 10 && std::fabs(y_back - y_before) < 0.5f && focus_down == held &&
            std::string(menu.focused) == held && grace.setting("ui.scale") == "1.25",
        "menu by pad: the right stick scrolls",
        "at Menu size %s, %s's row at y %.0f; the stick down for 0.5 s (%u steps taken): %.0f (focus %s); up for 1.5 s: "
        "%.0f; Menu size reset to %s",
        largest.c_str(), held.c_str(), y_before, inputs_down, y_down, focus_down == held ? "kept" : "MOVED", y_back,
        grace.setting("ui.scale").c_str());

  // A slider's typed entry from the pad (D326): where Steam's keyboard can be shown, Menu size's footer offers A; A
  // opens its field and the keyboard in its numeric mode, beside it; B drops the entry, the value as it was. Where
  // Steam declines, the entry goes at once and A opens none again, its footer saying nothing of it.
  const std::string offered(menu.footer);
  const std::array<LONG, 8> before_slider = calls();
  pad_menu(XINPUT_GAMEPAD_A);
  const std::array<LONG, 8> on_slider = calls();
  const std::string typing(menu.footer);
  pad_menu(XINPUT_GAMEPAD_B);
  const std::array<LONG, 8> slider_closed = calls();
  const std::string after_b(menu.focused);
  const std::string kept_scale = grace.setting("ui.scale");
  if (steam_decline != nullptr) {
    steam_decline(1);
  }
  pad_menu(XINPUT_GAMEPAD_A);
  frames(game, 3);
  menu = grace.menu();
  const std::string declined_footer(menu.footer);
  const std::array<LONG, 8> declined = calls();
  pad_menu(XINPUT_GAMEPAD_A);  // A again: nothing opens now
  const std::array<LONG, 8> again = calls();
  if (steam_decline != nullptr) {
    steam_decline(0);
  }
  check(offered.find("A  Type") != std::string::npos && on_slider[0] == before_slider[0] + 1 && on_slider[2] == 3 &&
            typing.find("Set") != std::string::npos && slider_closed[1] > on_slider[1] &&
            after_b == "setting:ui.scale" && kept_scale == "1.25" && steam_decline != nullptr &&
            declined[0] == slider_closed[0] && declined_footer.find("Set") == std::string::npos &&
            declined_footer.find("A  Type") == std::string::npos && again[0] == declined[0] &&
            std::string(menu.focused) == "setting:ui.scale" && grace.setting("ui.scale") == "1.25",
        "menu by pad: a slider's value typed with Steam's numeric keyboard (D326)",
        "Menu size's footer \"%s\"; A: shown %ld (was %ld), mode %ld (3: numeric), the footer \"%s\"; B: closed %ld, "
        "focus on %s, Menu size %s; Steam declining, A: the footer \"%s\", shown %ld; A again: shown %ld; Menu size %s",
        offered.c_str(), on_slider[0], before_slider[0], on_slider[2], typing.c_str(), slider_closed[1],
        after_b.c_str(), kept_scale.c_str(), declined_footer.c_str(), declined[0], again[0],
        grace.setting("ui.scale").c_str());

  // A held direction (D270): its press, then, held, its repeats, the first after 400 ms and then one every 80 ms (40
  // with the left stick past nine tenths of its travel); a repeat moves along or steps a number, and nothing more.
  // `changes`, if given, counts how often a setting's stored value changed while the direction was held.
  const auto hold = [&](std::uint32_t buttons, std::int32_t left_x, DWORD ms, const char* watched = nullptr,
                        int* changes = nullptr) {
    const std::uint32_t before = grace.menu().inputs;
    std::string last = watched != nullptr ? grace.setting(watched) : std::string();
    const DWORD start = GetTickCount();
    while (GetTickCount() - start < ms) {
      grace.pad_state(0, buttons, 0, 0, left_x, 0, 0, 0);
      game.frame(kInputColour, PresentWith::present);
      Sleep(10);
      if (watched != nullptr) {
        const std::string now = grace.setting(watched);
        *changes += now != last ? 1 : 0;
        last = now;
      }
    }
    grace.pad_state(0, 0, 0, 0, 0, 0, 0, 0);
    menu = menu_after(game, grace, grace.menu().lists);
    frames(game, 6);  // the last step's settings.set into the store
    return menu.inputs - before;
  };
  const auto scale = [&] { return std::stod(grace.setting("ui.scale").empty() ? "0" : grace.setting("ui.scale")); };
  // ← held for a second on Menu size: a step at the press and at most eight after, short of its minimum (0.75); none
  // once it is let go. The left stick held fully left for a second and a half: to its minimum.
  const std::string slider(menu.focused);
  const std::uint32_t pad_steps = hold(XINPUT_GAMEPAD_DPAD_LEFT, 0, 1000);
  const double pad_scale = scale();
  frames(game, 10);
  const double after_release = scale();
  pad_menu(XINPUT_GAMEPAD_X);
  const std::uint32_t stick_steps = hold(0, -32767, 1500);
  const double stick_scale = scale();
  pad_menu(XINPUT_GAMEPAD_X);
  check(slider == "setting:ui.scale" && pad_scale <= 1.05 + 1e-6 && pad_scale >= 0.8 - 1e-6 &&
            after_release == pad_scale && std::fabs(stick_scale - 0.75) < 1e-6 && grace.setting("ui.scale") == "1.25",
        "menu by pad: a held direction steps a slider",
        "on %s, ← held 1 s: %u input(s), Menu size %.2f (%.2f a moment after its release); the stick held left 1.5 s: "
        "%u input(s), %.2f; reset to %s",
        slider.c_str(), pad_steps, pad_scale, after_release, stick_steps, stick_scale,
        grace.setting("ui.scale").c_str());
  // ↓ held: along the page's stops to its last (its last Related link); ↑ held: back up them to its first (the Look
  // section's label). Each hold is long enough for every stop the page has (about 30 in 3 s) and then some, so that the
  // focus waits at the end. B to the rail, then → held: its press goes into the page, its repeats do not step the
  // slider there. On the theme, → held turns it once: one change of the stored value while it is held, not one in two.
  hold(XINPUT_GAMEPAD_DPAD_DOWN, 0, 3000);
  const std::string bottom(menu.focused);
  hold(XINPUT_GAMEPAD_DPAD_UP, 0, 3000);
  const std::string top(menu.focused);
  for (int i = 0; i < 8 && std::string_view(menu.focused) != "setting:ui.scale"; ++i) {
    pad_menu(XINPUT_GAMEPAD_DPAD_DOWN);
  }
  pad_menu(XINPUT_GAMEPAD_B);
  const std::string on_rail(menu.focused);
  hold(XINPUT_GAMEPAD_DPAD_RIGHT, 0, 1000);
  const std::string entered(menu.focused);
  const std::string entered_scale = grace.setting("ui.scale");
  pad_menu(XINPUT_GAMEPAD_DPAD_DOWN);
  const std::string theme_row(menu.focused);
  int theme_changes = 0;
  hold(XINPUT_GAMEPAD_DPAD_RIGHT, 0, 1000, "ui.menu.theme", &theme_changes);
  const std::string theme = grace.setting("ui.menu.theme");
  pad_menu(XINPUT_GAMEPAD_X);
  pad_menu(XINPUT_GAMEPAD_DPAD_UP);
  check(bottom == "related:graceui.browser" && top == "section:look" && on_rail.rfind("rail:", 0) == 0 &&
            entered == "setting:ui.scale" && entered_scale == "1.25" && theme_row == "setting:ui.menu.theme" &&
            theme == "\"clear\"" && theme_changes == 1 && grace.setting("ui.menu.theme") == "\"grace\"",
        "menu by pad: a held direction moves along, and no further",
        "↓ held 3 s: focus on %s; ↑ held: %s; B: %s, then → held 1 s: %s, Menu size %s; → held on %s: the theme %s, "
        "changed %d time(s) while held (reset to %s)",
        bottom.c_str(), top.c_str(), on_rail.c_str(), entered.c_str(), entered_scale.c_str(), theme_row.c_str(),
        theme.c_str(), theme_changes, grace.setting("ui.menu.theme").c_str());

  // A key: the keyboard's hints again. Then B to the rail and B again closes the menu: neither B reaches the game, nor
  // the second while it is still held after the close; a new press after it does.
  press(window, VK_DOWN, 0x50);
  menu = menu_after(game, grace, menu.lists);
  const std::uint32_t pad_after_key = menu.pad_mode;
  const std::string key_footer(menu.footer);
  pad_menu(XINPUT_GAMEPAD_B);
  const std::string rail(menu.focused);
  std::uint32_t packet = 1;
  const std::uint32_t closing = grace.pad_read(0, XINPUT_GAMEPAD_B, &packet);
  frames(game, 3);
  const std::uint32_t held_after = grace.pad_read(0, XINPUT_GAMEPAD_B, &packet);
  const bool closed = grace.menu().open == 0;
  grace.pad_read(0, 0, &packet);
  frames(game, 2);
  const std::uint32_t new_press = grace.pad_read(0, XINPUT_GAMEPAD_B, &packet);
  grace.pad_read(0, 0, &packet);
  check(pad_after_key == 0 && key_footer.find("Esc  ") != std::string::npos && rail.rfind("rail:", 0) == 0 &&
            closing == 0 && held_after == 0 && closed && new_press == XINPUT_GAMEPAD_B,
        "menu by pad: back and close",
        "a key: pad mode %u, the hints \"%s\"; B: focus on %s; B again: the menu %s, the game saw %#x, %#x while it was "
        "held, then %#x for a new press",
        pad_after_key, key_footer.c_str(), rail.c_str(), closed ? "closed" : "STILL OPEN", closing, held_after,
        new_press);
  DeleteFileW(settings_file_of(dll).c_str());  // nothing kept for the next scenario (D179)
}

void run_menu_recentred(const std::wstring& dll) {
  Game game(false, 1280, 720);
  const HWND window = game.window();
  cursor_into(window);
  game.recentre();
  GraceUi grace;
  if (!grace.load(dll)) {
    fatal("graceui.dll did not load, or lacks the test exports");
  }
  start_host(game, grace);
  until_atlas(game, grace);
  press(window, VK_F5, kScanF5);
  GraceUiTestMenu menu = menu_after(game, grace, 0);
  frames(game, 3);
  const GraceUiTestInput start = grace.input();
  const auto move_by = [&](LONG dx, LONG dy, int times) {
    for (int i = 0; i < times; ++i) {
      inject_mouse(dx, dy, MOUSEEVENTF_MOVE);
      settle();
      frames(game, 1);
    }
  };
  // 1. Right and down by 240 and 120 counts, in steps, the game recentring its cursor before each frame. Steps of six
  // counts at most: Wine, like Windows' legacy acceleration, doubles an injected move above its first threshold (6).
  move_by(6, 3, 40);
  frames(game, 2);
  const GraceUiTestInput moved = grace.input();
  // 2. No motion for a dozen frames: the game goes on recentring, and the pointer stays.
  frames(game, 12);
  const GraceUiTestInput kept = grace.input();
  POINT game_keeps{};
  GetCursorPos(&game_keeps);
  ScreenToClient(window, &game_keeps);
  // 2b. No motion for 1.5 s, past a second of stillness (the owner's spikes.5: the pointer snapped back to the centre
  // about a second after the mouse stopped): the game still recentring, the pointer stays.
  const ULONGLONG still_from = GetTickCount64();
  while (GetTickCount64() - still_from < 1500) {
    frames(game, 1);
    Sleep(20);
  }
  const GraceUiTestInput still = grace.input();
  // 3. Left by 800 counts: clamped at the client area's edge, never outside it.
  move_by(-80, 0, 10);
  frames(game, 2);
  const GraceUiTestInput edge = grace.input();
  menu = grace.menu();
  const int right = moved.imgui_mouse_x - start.imgui_mouse_x;
  const int down = moved.imgui_mouse_y - start.imgui_mouse_y;
  check(right >= 200 && right <= 280 && down >= 100 && down <= 140 && kept.imgui_mouse_x == moved.imgui_mouse_x &&
            kept.imgui_mouse_y == moved.imgui_mouse_y && still.imgui_mouse_x == moved.imgui_mouse_x &&
            still.imgui_mouse_y == moved.imgui_mouse_y && edge.imgui_mouse_x == 0 && menu.off == 0,
        "menu recentred: the pointer by the mouse's motion",
        "from %d,%d: moved by 240,120 counts to %d,%d (%+d,%+d); after 12 frames of the game's recentring %d,%d, and "
        "after 1.5 s of it %d,%d; then 800 counts left: %d (the client area's edge 0)",
        start.imgui_mouse_x, start.imgui_mouse_y, moved.imgui_mouse_x, moved.imgui_mouse_y, right, down,
        kept.imgui_mouse_x, kept.imgui_mouse_y, still.imgui_mouse_x, still.imgui_mouse_y, edge.imgui_mouse_x);
  // 4. Its cursor is the camera's: left where the game keeps it, never put aside (D442).
  check(moved.cursor_aside == 0 && still.cursor_aside == 0 && edge.cursor_aside == 0 && still.cursor_off == 1 &&
            std::abs(game_keeps.x - 640) <= 1 && std::abs(game_keeps.y - 360) <= 1,
        "menu recentred: the game's cursor left at its centre (D442)", "put aside: %s; it is at %ld,%ld of 1280x720",
        moved.cursor_aside + still.cursor_aside + edge.cursor_aside != 0 ? "YES" : "no", game_keeps.x, game_keeps.y);
  press(window, VK_F5, kScanF5);
  frames(game, 2);
}

// ---- The game's own cursor on a title screen (D442; the owner's first play of EldenNet, 2026-12-24): Windows' arrow over
// the game's window, or one the game draws at the cursor's position, both of which followed the menu's pointer. While the
// menu is open neither is seen, the pointer goes by the mouse's motion, and the close gives both back where it stood.
void run_menu_cursor(const std::wstring& dll) {
  Game game(false, 1280, 720);
  const HWND window = game.window();
  const HCURSOR arrow = LoadCursorW(nullptr, IDC_ARROW);
  SetClassLongPtrW(window, GCLP_HCURSOR, reinterpret_cast<LONG_PTR>(arrow));
  cursor_into(window);
  game.read_raw_mouse(true);
  GraceUi grace;
  if (!grace.load(dll)) {
    fatal("graceui.dll did not load, or lacks the test exports");
  }
  start_host(game, grace);
  until_atlas(game, grace);
  constexpr Colour kDrawn{255, 0, 255};
  const auto place = [&] {
    POINT at{};
    GetCursorPos(&at);
    ScreenToClient(window, &at);
    return at;
  };
  // A frame of the title's: its own cursor drawn at the cursor's position, 24 pixels each way, as far as the screen goes.
  const auto title = [&](int count) {
    UINT last = 0;
    for (int i = 0; i < count; ++i) {
      const POINT at = place();
      const LONG x = std::clamp<LONG>(at.x, 0, 1279);
      const LONG y = std::clamp<LONG>(at.y, 0, 719);
      const Patch patch{D3D12_RECT{x, y, std::min<LONG>(x + 24, 1280), std::min<LONG>(y + 24, 720)}, kDrawn};
      last = game.frame(kInputColour, PresentWith::present, &patch);
      Sleep(8);
      pump_messages();
    }
    return last;
  };
  const auto drawn = [&](UINT index) {  // the game's cursor's pixels in the frame, seen through the menu's ground or not
    const Frame shot = game.read_back(index);
    int count = 0;
    for (std::uint32_t pixel : shot.pixels) {
      count += channel(pixel, 0) > channel(pixel, 8) + 24 && channel(pixel, 16) > channel(pixel, 8) + 24 ? 1 : 0;
    }
    return count;
  };
  const auto move = [&](LONG dx, LONG dy, int times) {
    for (int i = 0; i < times; ++i) {
      inject_mouse(dx, dy, MOUSEEVENTF_MOVE);
      title(1);
    }
    title(3);
  };
  POINT start{300, 200};
  ClientToScreen(window, &start);
  SetCursorPos(start.x, start.y);
  move(1, 0, 4);
  const POINT before = place();
  const HCURSOR shown_before = GetCursor();
  const int drawn_before = drawn(title(1));
  RECT clip_before{};
  GetClipCursor(&clip_before);

  // 1. The menu open and the mouse moved.
  press(window, VK_F5, kScanF5);
  GraceUiTestMenu menu = menu_after(game, grace, 0);
  title(20);
  move(6, 3, 30);
  title(20);
  const GraceUiTestInput open = grace.input();
  const POINT aside = place();
  const HCURSOR shown_open = GetCursor();
  const int drawn_open = drawn(title(1));
  check(shown_before == arrow && drawn_before == 24 * 24 && open.cursor_off == 1 && shown_open == nullptr &&
            open.cursor_aside == 1 && aside.x >= 1277 && aside.y >= 717 && drawn_open <= 16 &&
            std::abs(open.imgui_mouse_x - (before.x + 180)) <= 12 && std::abs(open.imgui_mouse_y - (before.y + 90)) <= 12,
        "menu cursor: the game's goes while the menu is open (D442)",
        "before: at %ld,%ld, Windows' %s, the game's own of %d pixels; open and moved by 180,90: Windows' %s, the cursor "
        "at %ld,%ld, the game's own of %d pixels, GraceUI's pointer at %d,%d",
        before.x, before.y, shown_before == arrow ? "arrow" : "NOT ITS ARROW", drawn_before,
        shown_open == nullptr ? "off" : "SHOWN", aside.x, aside.y, drawn_open, open.imgui_mouse_x, open.imgui_mouse_y);

  // 2. The menu by the mouse all the same: to the theme's second choice, and a press on it.
  const MenuBounds theme = menu_bounds(grace, "setting:ui.menu.theme");
  const int tx = static_cast<int>(theme.control[0] + theme.control[2] * 0.75f);
  const int ty = static_cast<int>(theme.control[1] + theme.control[3] / 2);
  for (int i = 0; i < 400; ++i) {
    const GraceUiTestInput now = grace.input();
    const int dx = tx - now.imgui_mouse_x;
    const int dy = ty - now.imgui_mouse_y;
    if (std::abs(dx) <= 3 && std::abs(dy) <= 3) {
      break;
    }
    inject_mouse(std::clamp(dx, -6, 6), std::clamp(dy, -6, 6), MOUSEEVENTF_MOVE);
    title(1);
  }
  inject_mouse(0, 0, MOUSEEVENTF_LEFTDOWN);
  title(3);
  inject_mouse(0, 0, MOUSEEVENTF_LEFTUP);
  title(6);
  menu = menu_after(game, grace, 0);
  const std::string chosen = grace.setting("ui.menu.theme");
  check(theme.found && chosen == "\"clear\"", "menu cursor: a press lands where the pointer is (D442)",
        "the theme's second choice at %d,%d; pressed: %s", tx, ty, chosen.c_str());

  // 3. Closed: the cursor where the pointer stood, Windows' arrow and the game's own there again, and its confinement as
  // it was.
  const GraceUiTestInput last = grace.input();
  press(window, VK_F5, kScanF5);
  title(40);
  const GraceUiTestInput closed = grace.input();
  const POINT given = place();
  const HCURSOR shown_after = GetCursor();
  const int drawn_after = drawn(title(1));
  RECT clip_after{};
  GetClipCursor(&clip_after);
  check(closed.cursor_off == 0 && closed.cursor_aside == 0 && closed.cursor_confined == 0 && shown_after == arrow &&
            std::abs(given.x - last.imgui_mouse_x) <= 2 && std::abs(given.y - last.imgui_mouse_y) <= 2 &&
            drawn_after == 24 * 24 && EqualRect(&clip_before, &clip_after),
        "menu cursor: given back at the close (D442)",
        "the pointer stood at %d,%d; closed: the cursor at %ld,%ld, Windows' %s, the game's own of %d pixels, its "
        "confinement %s",
        last.imgui_mouse_x, last.imgui_mouse_y, given.x, given.y, shown_after == arrow ? "arrow" : "NOT ITS ARROW",
        drawn_after, EqualRect(&clip_before, &clip_after) ? "as it was" : "NOT AS IT WAS");

  // 4. A game that sets its cursor itself in every frame: still put aside, a few of its pixels at most in the corner.
  press(window, VK_F5, kScanF5);
  menu = menu_after(game, grace, 0);
  int worst = 0;
  int judged = 0;  // the moves until it is found free and put aside, by its looks' own time and not a count of frames
  const auto fight = [&] {
    SetCursor(arrow);
    inject_mouse(-3, 2, MOUSEEVENTF_MOVE);
    title(1);
  };
  while (judged < 80 && grace.input().cursor_aside == 0) {
    fight();
    ++judged;
  }
  for (int i = 0; i < 20; ++i) {
    fight();
    const POINT at = place();
    worst = std::max<int>(worst, std::max<int>(1279 - at.x, 719 - at.y));
  }
  const GraceUiTestInput fought = grace.input();
  // 5. An Alt+Tab: the cursor is the player's again at once, where the pointer stood, and aside again on the return.
  const HWND other = CreateWindowExW(0, L"GraceHarness", L"other", WS_OVERLAPPEDWINDOW, 700, 400, 200, 120, nullptr,
                                     nullptr, GetModuleHandleW(nullptr), nullptr);
  ShowWindow(other, SW_SHOW);
  SetForegroundWindow(other);
  SetFocus(other);
  pump_messages();
  title(10);
  const GraceUiTestInput away = grace.input();
  const POINT away_at = place();
  DestroyWindow(other);
  cursor_into(window);
  title(20);
  move(6, 0, 40);
  title(20);
  const GraceUiTestInput back = grace.input();
  check(fought.cursor_aside == 1 && worst <= 6 && away.cursor_aside == 0 && away.cursor_off == 0 &&
            away.cursor_confined == 0 && std::abs(away_at.x - fought.imgui_mouse_x) <= 2 &&
            std::abs(away_at.y - fought.imgui_mouse_y) <= 2 && back.cursor_aside == 1 && back.cursor_off == 1,
        "menu cursor: a game that sets its own, and an Alt+Tab (D442)",
        "set in every frame: %s after %d moves, then %d pixels from the corner at most; away: %s, at %ld,%ld (the pointer "
        "stood at %d,%d); back: %s",
        fought.cursor_aside == 1 ? "aside" : "NOT ASIDE", judged, worst,
        away.cursor_aside == 0 ? "given back" : "STILL ASIDE",
        away_at.x, away_at.y, fought.imgui_mouse_x, fought.imgui_mouse_y, back.cursor_aside == 1 ? "aside" : "NOT ASIDE");

  // 5b. A window comes over that corner, as a player's own clock or video may: the cursor goes to a corner that is the
  // game's still, so that a press is never that window's; and to the first again once it has gone.
  POINT far_corner{1240, 680};
  ClientToScreen(window, &far_corner);
  const HWND over = CreateWindowExW(WS_EX_TOPMOST | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW, L"GraceHarness", L"over", WS_POPUP,
                                    far_corner.x, far_corner.y, 80, 80, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
  ShowWindow(over, SW_SHOWNOACTIVATE);
  title(30);
  const GraceUiTestInput covered = grace.input();
  const POINT elsewhere = place();
  POINT there{};
  GetCursorPos(&there);
  const bool the_games = WindowFromPoint(there) == window;
  DestroyWindow(over);
  title(10);
  check(covered.cursor_aside == 1 && the_games && elsewhere.x <= 3 && elsewhere.y >= 716,
        "menu cursor: a window over its corner (D442)", "%s, at %ld,%ld of 1280x720, over %s window",
        covered.cursor_aside == 1 ? "aside" : "NOT ASIDE", elsewhere.x, elsewhere.y, the_games ? "the game's" : "ANOTHER");

  // 5c. The game hangs with the menu open and the player goes to another program: the game has not heard of it, and
  // GraceUI's own thread leaves the player's cursor alone, neither moved nor confined.
  std::atomic<HWND> theirs{nullptr};
  std::atomic<bool> leave{false};
  std::thread program([&] {  // a window of another thread's: the game's own hears nothing while it pumps no message
    const HWND own = CreateWindowExW(0, L"GraceHarness", L"program", WS_OVERLAPPEDWINDOW, 700, 400, 300, 200, nullptr,
                                     nullptr, GetModuleHandleW(nullptr), nullptr);
    ShowWindow(own, SW_SHOW);
    SetForegroundWindow(own);
    theirs.store(own);
    MSG message{};
    while (!leave.load()) {
      while (PeekMessageW(&message, own, 0, 0, PM_REMOVE)) {
        DispatchMessageW(&message);
      }
      Sleep(5);
    }
    DestroyWindow(own);
  });
  while (theirs.load() == nullptr) {
    Sleep(5);
  }
  Sleep(300);
  const bool in_theirs = GetForegroundWindow() == theirs.load();
  const bool held_still = grace.input().holder_kind != 0;
  ClipCursor(nullptr);  // as Windows does when another program comes to the front
  POINT mine{640, 200};
  ClientToScreen(window, &mine);
  SetCursorPos(mine.x, mine.y);
  int moved_by = 0;
  LONG narrowest = 100000;
  for (int i = 0; i < 60; ++i) {
    Sleep(10);
    POINT at{};
    RECT clip{};
    GetCursorPos(&at);
    GetClipCursor(&clip);
    moved_by = std::max<int>(moved_by, std::max<int>(std::abs(at.x - mine.x), std::abs(at.y - mine.y)));
    narrowest = std::min(narrowest, clip.right - clip.left);
  }
  leave.store(true);
  program.join();
  cursor_into(window);  // before the menu has input again: a cursor set to the centre then would be a camera's
  const auto menu_used = [&] {  // open again if 2 s without a frame ended it (§5.1), and its pointer moved
    title(10);
    if (grace.menu().open == 0) {
      press(window, VK_F5, kScanF5);
      menu = menu_after(game, grace, 0);
    }
    move(6, 0, 40);
    title(20);
  };
  menu_used();
  // And one that hangs in front: after 2 s without a frame the cursor is let go, and is put aside again as the menu is
  // used again.
  const bool aside_before = grace.input().cursor_aside == 1;
  Sleep(2400);
  const GraceUiTestInput hung = grace.input();
  const POINT hung_at = place();
  RECT hung_clip{};
  GetClipCursor(&hung_clip);
  menu_used();
  const GraceUiTestInput again = grace.input();
  check(in_theirs && held_still && aside_before && moved_by <= 1 && narrowest >= 1280 && hung.cursor_aside == 0 &&
            hung_clip.right - hung_clip.left >= 1280 && hung_at.x < 1270 && again.cursor_aside == 1,
        "menu cursor: a game that hangs, the player elsewhere (D442)",
        "the other program in front: %s, the menu held still: %s; the player's cursor moved by %d pixels in 600 ms, "
        "confined to %ld pixels at the least; then hung in front for 2.4 s: the cursor %s, at %ld,%ld, confined to %ld "
        "pixels; aside before %s, and with the menu used again %s",
        in_theirs ? "yes" : "NO", held_still ? "yes" : "NO", moved_by, narrowest,
        hung.cursor_aside == 0 ? "let go" : "STILL ASIDE", hung_at.x, hung_at.y, hung_clip.right - hung_clip.left,
        aside_before ? "yes" : "NO", again.cursor_aside == 1 ? "yes" : "NO");

  // 6. The game stops reading the mouse's motion with the menu open: the cursor comes back out of its corner, and the
  // pointer follows its position, Windows' arrow still off.
  game.read_raw_mouse(false);
  move(-6, -3, 60);
  title(20);
  const GraceUiTestInput without = grace.input();
  const POINT follows = place();
  move(-6, -3, 10);
  const GraceUiTestInput after = grace.input();
  const POINT followed = place();
  check(without.cursor_aside == 0 && without.cursor_off == 1 && std::abs(without.imgui_mouse_x - follows.x) <= 2 &&
            std::abs(after.imgui_mouse_x - followed.x) <= 2 && std::abs(after.imgui_mouse_y - followed.y) <= 2 &&
            followed.x < follows.x,
        "menu cursor: no motion given any more, the pointer follows the cursor (D442)",
        "%s; the pointer at %d,%d, the cursor at %ld,%ld; moved on: %d,%d and %ld,%ld",
        without.cursor_aside == 0 ? "out of its corner" : "STILL ASIDE", without.imgui_mouse_x, without.imgui_mouse_y,
        follows.x, follows.y, after.imgui_mouse_x, after.imgui_mouse_y, followed.x, followed.y);
  press(window, VK_F5, kScanF5);
  title(10);
}

// ---- The menu's mouse (§5.5): a press focuses and acts on what it is on, a held button's moves set a slider, the rail
// takes a click; at 1920 by 1080, where the client area and the back buffer are the same size.

void run_menu_mouse(const std::wstring& dll) {
  Game game(false, 1920, 1080);
  const HWND window = game.window();
  cursor_into(window);
  GraceUi grace;
  if (!grace.load(dll)) {
    fatal("graceui.dll did not load, or lacks the test exports");
  }
  start_host(game, grace);
  until_atlas(game, grace);
  press(window, VK_F5, kScanF5);
  GraceUiTestMenu menu = menu_after(game, grace, 0);
  const int seen_before = g_seen.mouse;

  // 1. A choice: a press on its second segment chooses it.
  const MenuBounds theme = menu_bounds(grace, "setting:ui.menu.theme");
  const float tx = theme.control[0] + theme.control[2] * 0.75f;
  const float ty = theme.control[1] + theme.control[3] / 2;
  post_mouse(window, WM_MOUSEMOVE, tx, ty);
  post_mouse(window, WM_LBUTTONDOWN, tx, ty, MK_LBUTTON);
  post_mouse(window, WM_LBUTTONUP, tx, ty);
  menu = menu_after(game, grace, menu.lists);
  const std::string chosen = grace.setting("ui.menu.theme");
  const std::string theme_focus = menu.focused;
  check(theme.found && chosen == "\"clear\"" && theme_focus == "setting:ui.menu.theme", "menu mouse: a choice",
        "the theme's control %s at %.0f,%.0f %.0fx%.0f; a click on its second segment: %s, focus %s",
        theme.found ? "drawn" : "NOT FOUND", theme.control[0], theme.control[1], theme.control[2], theme.control[3],
        chosen.c_str(), theme_focus.c_str());

  // 2. A slider: the press sets the value under it, the held button's move follows, the release lets go.
  const MenuBounds scale = menu_bounds(grace, "setting:ui.scale");
  const float sy = scale.control[1] + scale.control[3] / 2;
  const float left = scale.control[0] + scale.control[2] * 0.2f;
  const float right = scale.control[0] + scale.control[2] * 0.6f;
  post_mouse(window, WM_MOUSEMOVE, left, sy);
  post_mouse(window, WM_LBUTTONDOWN, left, sy, MK_LBUTTON);
  menu = menu_after(game, grace, menu.lists);
  const std::string pressed = grace.setting("ui.scale");
  post_mouse(window, WM_MOUSEMOVE, right, sy, MK_LBUTTON);
  menu = menu_after(game, grace, menu.lists);
  const std::string dragged = grace.setting("ui.scale");
  post_mouse(window, WM_LBUTTONUP, right, sy);
  post_mouse(window, WM_MOUSEMOVE, left, sy);
  menu = menu_after(game, grace, menu.lists);
  const std::string released = grace.setting("ui.scale");
  const double at_press = std::atof(pressed.c_str());
  const double at_drag = std::atof(dragged.c_str());
  check(scale.found && at_press >= 0.75 && at_press < at_drag && at_drag <= 1.5 && released == dragged,
        "menu mouse: a slider", "Menu size: pressed at 20%% of its column %s, dragged to 60%% %s, released and moved %s",
        pressed.c_str(), dragged.c_str(), released.c_str());

  // 3. The rail: a click on Installed mods opens it.
  const MenuBounds mods = menu_bounds(grace, "rail:graceui.mods");
  const float mx = mods.row[0] + mods.row[2] / 2;
  const float my = mods.row[1] + mods.row[3] / 2;
  post_mouse(window, WM_MOUSEMOVE, mx, my);
  post_mouse(window, WM_LBUTTONDOWN, mx, my, MK_LBUTTON);
  post_mouse(window, WM_LBUTTONUP, mx, my);
  menu = menu_after(game, grace, menu.lists);
  check(mods.found && std::string_view(menu.page) == "graceui.mods" && menu.refusals == 0 && menu.off == 0,
        "menu mouse: the rail", "a click on Installed mods: page %s, focus %s; refusals %u; the game's window saw %d "
        "mouse message(s) while the menu held the mouse",
        menu.page, menu.focused, menu.refusals, g_seen.mouse - seen_before);
  save_shot(game.frame_and_read(kInputColour, PresentWith::present), "menu-mouse-1920x1080.bmp");
  press(window, VK_F5, kScanF5);
  frames(game, 2);
  DeleteFileW(settings_file_of(dll).c_str());  // the clicks kept a theme and a size: the next scenario starts afresh
}

// ---- Quiet notices (G32, D181): the Mods page's switch quiets a mod's notices, which are kept in its list instead of
// drawn over the game; the mod learns nothing; GraceUI's own notices still show; the next session keeps the switch.

// The mods' notices showing now (GraceUI's own left out): their texts, oldest first.
std::vector<std::string> mod_notices(const GraceUi& grace) {
  std::vector<std::string> out;
  for (const GraceUiTestNotice& notice : grace.notices()) {
    if (notice.owner != 0) {
      out.emplace_back(notice.text);
    }
  }
  return out;
}

std::string joined(const std::vector<std::string>& texts) {
  std::string out;
  for (const std::string& text : texts) {
    out += (out.empty() ? "\"" : ", \"") + text + "\"";
  }
  return out.empty() ? "none" : out;
}

// One of GraceUI's own topics as its space last published it, once GraceUI's thread has caught up.
grace::protocol::Json own_topic(Game& game, const GraceUi& grace, const char* topic,
                                const std::function<bool(const grace::protocol::Json&)>& until) {
  using grace::protocol::Json;
  Json body;
  for (int i = 0; i < 100; ++i) {
    std::vector<char> text(256 * 1024);  // the Log page's ring of 500 lines too (D328)
    const std::uint32_t length = grace.get_topic(topic, text.data(), static_cast<std::uint32_t>(text.size()));
    body = length == 0 ? Json() : Json::parse(text.data(), text.data() + length, nullptr, false);
    if (!body.is_discarded() && !body.is_null() && until(body)) {
      break;
    }
    frames(game, 1);
    Sleep(20);
  }
  return body;
}

// The Notices word of mod `id`'s row on the Mods page, or "" if it has no row.
std::string notices_word(const grace::protocol::Json& mods, const char* id) {
  if (!mods.is_object() || !mods.contains("rows") || !mods["rows"].is_array()) {
    return {};
  }
  for (const grace::protocol::Json& row : mods["rows"]) {
    if (row.value("id", std::string()) == id) {
      return row.value("notices", std::string());
    }
  }
  return {};
}

// The Mods page's rows in a few words: "quiet-camp Shown (Notices, 2.3.4); ...".
std::string rows_text(const grace::protocol::Json& mods) {
  if (!mods.is_object() || !mods.contains("rows") || !mods["rows"].is_array()) {
    return "NO BODY";
  }
  std::string out;
  for (const grace::protocol::Json& row : mods["rows"]) {
    out += (out.empty() ? "" : "; ") + row.value("id", std::string()) + " " + row.value("notices", std::string()) + " (" +
           row.value("uses", std::string()) + ", " + row.value("version", std::string()) + ")";
  }
  return out.empty() ? "none" : out;
}

// The kept list's rows in a few words: "Quiet Camp: \"...\"; ...".
std::string kept_text(const grace::protocol::Json& list) {
  if (!list.is_object() || !list.contains("rows") || !list["rows"].is_array()) {
    return "NO BODY";
  }
  std::string out;
  for (const grace::protocol::Json& row : list["rows"]) {
    out += (out.empty() ? "" : "; ") + row.value("mod", std::string()) + ": \"" + row.value("text", std::string()) + "\"";
  }
  return out.empty() ? "none" : out;
}

// Opens the menu and walks to mod `id`'s switch on the Mods page: Page Down to the page, ↓ to its row.
GraceUiTestMenu to_switch(Game& game, const GraceUi& grace, HWND window, const char* id) {
  press(window, VK_F5, kScanF5);
  GraceUiTestMenu menu = menu_after(game, grace, 0);
  for (int i = 0; i < 4 && std::string_view(menu.page) != "graceui.mods"; ++i) {
    press(window, VK_NEXT, 0x51);
    menu = menu_after(game, grace, menu.lists);
  }
  const std::string want = std::string("cell:graceui.mods/") + id;
  for (int i = 0; i < 10 && menu.focused != want; ++i) {
    press(window, VK_DOWN, 0x50);
    menu = menu_after(game, grace, menu.lists);
  }
  return menu;
}

grace::protocol::Json wait_for_quiet(Game& game, const std::wstring& dll, const grace::protocol::Json& want) {
  grace::protocol::Json kept;
  for (int i = 0; i < 150; ++i) {
    kept = kept_settings(dll);
    if (!kept.is_discarded() && kept.is_object() && kept.value("quiet_mods", grace::protocol::Json()) == want) {
      break;
    }
    frames(game, 1);
    Sleep(20);
  }
  return kept;
}

void run_quiet_write(const std::wstring& dll) {
  using grace::protocol::Json;
  Game game(false, 1920, 1080);
  const HWND window = game.window();
  cursor_into(window);
  GraceUi grace;
  if (!grace.load(dll)) {
    fatal("graceui.dll did not load, or lacks the test exports");
  }
  const GraceUiApi1* table = grace.table();
  if (table == nullptr) {
    fatal("no table");
  }
  const Connected camp = connect(table, request_for("quiet-camp", GRACEUI_VERSION_PACK(0, 1, 0), "Quiet Camp", "notices"));
  const Connected tide =
      connect(table, request_for("tide-charts", GRACEUI_VERSION_PACK(0, 1, 0), "Tide Charts", "notices panels"));
  start_host(game, grace);
  until_atlas(game, grace);

  // 1. Both shown; the Mods page lists both, its switches on.
  const GraceUiStatus first = post(table, camp.answer.consumer, "The camp is pitched.", GRACEUI_TONE_NORMAL, 1);
  post(table, tide.answer.consumer, "The tide is in.");
  const Json mods = own_topic(game, grace, "graceui.mods", [](const Json& b) { return b["rows"].size() == 2; });
  const std::vector<std::string> shown = mod_notices(grace);
  const bool rows_ok = notices_word(mods, "quiet-camp") == "Shown" && notices_word(mods, "tide-charts") == "Shown" &&
                       mods["rows"][1].value("uses", std::string()) == "Notices, panels" &&
                       mods["rows"][1].value("version", std::string()) == "2.3.4";
  check(camp.status == GRACEUI_OK && tide.status == GRACEUI_OK && first == GRACEUI_OK && shown.size() == 2 && rows_ok,
        "quiet: the Mods page lists the mods connected", "notices showing: %s; the page's rows: %s",
        joined(shown).c_str(), rows_text(mods).c_str());

  // 2. Enter on Quiet Camp's switch in the menu: its notice goes, Tide Charts' stays.
  GraceUiTestMenu menu = to_switch(game, grace, window, "quiet-camp");
  const std::string focused_on = menu.focused;
  press(window, VK_RETURN, 0x1C);
  menu = menu_after(game, grace, menu.lists);
  const Json quieted = own_topic(game, grace, "graceui.mods",
                                 [](const Json& b) { return notices_word(b, "quiet-camp") == "Quiet"; });
  const std::vector<std::string> after = mod_notices(grace);
  check(focused_on == "cell:graceui.mods/quiet-camp" && notices_word(quieted, "quiet-camp") == "Quiet" &&
            notices_word(quieted, "tide-charts") == "Shown" && after == std::vector<std::string>{"The tide is in."} &&
            menu.refusals == 0 && grace.logged("quiet-camp's notices are quiet"),
        "quiet: the switch, from the menu", "focus on %s; Enter → %s; notices showing: %s; refusals %u",
        focused_on.c_str(), rows_text(quieted).c_str(), joined(after).c_str(), menu.refusals);

  // 3. What it posts now: accepted (the mod learns nothing), kept in the page's list, never drawn; a notice that is not
  // a notice's is still refused; a withdrawal is accepted. GraceUI's own still show.
  const GraceUiStatus kept_status = post(table, camp.answer.consumer, "Firewood is running low.");
  const GraceUiStatus keyed = post(table, camp.answer.consumer, "The camp is struck.", GRACEUI_TONE_WARNING, 1);
  const GraceUiStatus bad_tone = post(table, camp.answer.consumer, "A bad tone.", 9);
  GraceUiNotice withdraw{};
  withdraw.size = sizeof withdraw;
  withdraw.key = 1;
  const GraceUiStatus withdrawn = table->notice(camp.answer.consumer, &withdraw);
  const Json list = own_topic(game, grace, "graceui.notices", [](const Json& b) { return b["rows"].size() == 2; });
  const bool list_ok = list.is_object() && list["rows"].size() == 2 &&
                       list["rows"][0] == Json::object({{"mod", "Quiet Camp"}, {"text", "The camp is struck."}}) &&
                       list["rows"][1] == Json::object({{"mod", "Quiet Camp"}, {"text", "Firewood is running low."}});
  const Connected future = connect(table, request_for("future-mod", GRACEUI_VERSION_PACK(9, 0, 0), "Future mod"));
  frames(game, 3);
  bool own_shown = false;
  for (const GraceUiTestNotice& notice : grace.notices()) {
    own_shown = own_shown || (notice.owner == 0 && std::string_view(notice.text).find("Future mod needs") == 0);
  }
  const std::vector<std::string> still = mod_notices(grace);
  check(kept_status == GRACEUI_OK && keyed == GRACEUI_OK && bad_tone == GRACEUI_REFUSED && withdrawn == GRACEUI_OK &&
            list_ok && still == std::vector<std::string>{"The tide is in."} && future.status == GRACEUI_TOO_OLD &&
            own_shown,
        "quiet: a quiet mod's notices are kept, not drawn",
        "posts %s, %s, a bad tone %s, a withdrawal %s; the list: %s; showing: %s; GraceUI's own %s",
        status_name(kept_status), status_name(keyed), status_name(bad_tone), status_name(withdrawn),
        kept_text(list).c_str(), joined(still).c_str(), own_shown ? "shown" : "NOT SHOWN");
  menu = menu_after(game, grace, menu.lists);  // the page laid out again with the kept list
  save_shot(game.frame_and_read(kInputColour, PresentWith::present), "mods-grace-1920x1080.bmp");

  // 4. Kept for the next session: the file names the quiet mod, and only its id.
  press(window, VK_F5, kScanF5);
  frames(game, 2);
  const Json file = wait_for_quiet(game, dll, Json::array({"quiet-camp"}));
  check(!file.is_discarded() && file.value("quiet_mods", Json()) == Json::array({"quiet-camp"}) &&
            file.value("values", Json()) == Json::object(),
        "quiet: kept for the next session", "the file: %s", file.is_discarded() ? "NO FILE" : file.dump().c_str());
}

void run_quiet_read(const std::wstring& dll) {
  using grace::protocol::Json;
  g_keep_settings = true;
  Game game(false, 1920, 1080);
  const HWND window = game.window();
  cursor_into(window);
  GraceUi grace;
  if (!grace.load(dll)) {
    fatal("graceui.dll did not load, or lacks the test exports");
  }
  const GraceUiApi1* table = grace.table();
  if (table == nullptr) {
    fatal("no table");
  }
  const Connected camp = connect(table, request_for("quiet-camp", GRACEUI_VERSION_PACK(0, 1, 0), "Quiet Camp", "notices"));
  start_host(game, grace);
  until_atlas(game, grace);
  const GraceUiStatus posted = post(table, camp.answer.consumer, "Smoke rises from the camp.");
  const Json mods = own_topic(game, grace, "graceui.mods",
                              [](const Json& b) { return notices_word(b, "quiet-camp") == "Quiet"; });
  const std::vector<std::string> shown = mod_notices(grace);
  check(posted == GRACEUI_OK && shown.empty() && notices_word(mods, "quiet-camp") == "Quiet" &&
            grace.logged("GraceUI's settings: 1 mods' notices kept quiet"),
        "quiet: the next session keeps it quiet", "a post %s; showing: %s; the page's rows: %s",
        status_name(posted), joined(shown).c_str(), rows_text(mods).c_str());

  // → on its switch: shown again, at once and for the next session.
  GraceUiTestMenu menu = to_switch(game, grace, window, "quiet-camp");
  press(window, VK_RIGHT, 0x4D);
  menu = menu_after(game, grace, menu.lists);
  const Json back = own_topic(game, grace, "graceui.mods",
                              [](const Json& b) { return notices_word(b, "quiet-camp") == "Shown"; });
  press(window, VK_F5, kScanF5);
  frames(game, 2);
  const GraceUiStatus again = post(table, camp.answer.consumer, "The fire is lit.");
  frames(game, 2);
  const std::vector<std::string> now = mod_notices(grace);
  Json file;
  for (int i = 0; i < 150; ++i) {
    file = kept_settings(dll);
    if (!file.is_discarded() && file.is_object() && !file.contains("quiet_mods")) {
      break;
    }
    frames(game, 1);
    Sleep(20);
  }
  check(notices_word(back, "quiet-camp") == "Shown" && again == GRACEUI_OK &&
            now == std::vector<std::string>{"The fire is lit."} && !file.is_discarded() && !file.contains("quiet_mods"),
        "quiet: shown again", "→: %s; a post %s, showing: %s; the file: %s", rows_text(back).c_str(), status_name(again),
        joined(now).c_str(), file.is_discarded() ? "NO FILE" : file.dump().c_str());
}

// ---- Other devices at home (G9, §7.2 item 16): the network listener on 127.0.0.2 (GraceUI_Test_SetNetworkAddresses,
// never a real address), Pair a device's sheet in the menu, a device paired with its code, refused what GraceUI marks
// sensitive, forgotten from the menu, and kept in user\devices.toml for the next session. Run from the build's GraceUI
// folder, as pages is, so that the server can start.

constexpr std::array<std::uint8_t, 4> kHomeAddress{127, 0, 0, 2};

std::wstring devices_file_of(const std::wstring& dll) {
  const std::size_t slash = dll.find_last_of(L"\\/");
  return (slash == std::wstring::npos ? std::wstring() : dll.substr(0, slash + 1)) + L"user\\devices.toml";
}

// The harness's note to its second process: the kept device's cookie, beside the file it pairs with; deleted after.
std::wstring device_note_of(const std::wstring& dll) {
  const std::size_t slash = dll.find_last_of(L"\\/");
  return (slash == std::wstring::npos ? std::wstring() : dll.substr(0, slash + 1)) + L"user\\harness-device.txt";
}

std::string home_host(std::uint16_t port) { return "127.0.0.2:" + std::to_string(port); }
std::string home_origin(std::uint16_t port) { return "http://127.0.0.2:" + std::to_string(port); }

std::string device_cookie_field(std::string_view cookie) {
  return cookie.empty() ? std::string() : "Cookie: en_device=" + std::string(cookie) + "\r\n";
}

std::string home_page_load(std::uint16_t port, std::string_view cookie = "") {
  return "GET / HTTP/1.1\r\nHost: " + home_host(port) +
         "\r\nSec-Fetch-Site: none\r\nSec-Fetch-Mode: navigate\r\nSec-Fetch-Dest: document\r\n" +
         device_cookie_field(cookie) + "\r\n";
}

std::string home_post(std::uint16_t port, std::string_view path, std::string_view body, std::string_view cookie = "") {
  return "POST " + std::string(path) + " HTTP/1.1\r\nHost: " + home_host(port) + "\r\nOrigin: " + home_origin(port) +
         "\r\nSec-Fetch-Site: same-origin\r\nSec-Fetch-Mode: cors\r\nContent-Type: application/json\r\n" +
         device_cookie_field(cookie) + "Content-Length: " + std::to_string(body.size()) + "\r\n\r\n" + std::string(body);
}

std::string home_upgrade(std::uint16_t port, std::string_view cookie) {
  return "GET /api/ws HTTP/1.1\r\nHost: " + home_host(port) + "\r\nOrigin: " + home_origin(port) +
         "\r\nConnection: Upgrade\r\nUpgrade: websocket\r\nSec-WebSocket-Version: 13\r\n"
         "Sec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\nSec-Fetch-Site: same-origin\r\nSec-Fetch-Mode: websocket\r\n" +
         device_cookie_field(cookie) + "\r\n";
}

std::string device_from(const grace::serve::iotest::Reply& reply) {
  const std::optional<std::string> set = reply.field("set-cookie");
  if (!set || !set->starts_with("en_device=")) {
    return {};
  }
  return set->substr(10, set->find(';') - 10);
}

bool home_listening(std::uint16_t port) {
  grace::serve::iotest::Client client;
  return client.connect_ipv4(kHomeAddress, port);
}

// A device's WebSocket on the network listener: upgraded with its cookie, then its ticket.
bool device_join(grace::serve::iotest::WsClient& ws, std::uint16_t port, std::string_view cookie) {
  namespace io = grace::serve::iotest;
  const io::Reply ticket = io::request_ipv4(kHomeAddress, port, home_post(port, "/api/ticket", "{}", cookie));
  const grace::protocol::Json json = grace::protocol::Json::parse(ticket.body, nullptr, false);
  if (ticket.status != 200 || !json.is_object() || !json.contains("ticket")) {
    return false;
  }
  return ws.open_head(kHomeAddress, port, home_upgrade(port, cookie)) == 101 &&
         ws.hello(json["ticket"].get<std::string>());
}

// A command on a joined WebSocket and its result: "ok", or its error's name.
std::string answered(grace::serve::iotest::WsClient& ws, std::uint32_t id, const char* name, grace::protocol::Json args) {
  using grace::protocol::Json;
  ws.send_json(Json{{"v", 1}, {"t", "cmd"}, {"space", "graceui"}, {"id", id}, {"name", name}, {"args", std::move(args)}});
  for (int i = 0; i < 20; ++i) {
    const std::optional<Json> result = ws.next_of("result", std::chrono::milliseconds(500));
    if (result && result->value("id", 0u) == id) {
      return result->value("ok", false) ? std::string("ok") : result->value("error", std::string("no answer"));
    }
  }
  return "no answer";
}

// Opens the menu (if `open`) and walks to `page`, then down to `focus`.
GraceUiTestMenu to_focus(Game& game, const GraceUi& grace, HWND window, const char* page, const std::string& focus,
                         bool open) {
  GraceUiTestMenu menu = grace.menu();
  if (open) {
    press(window, VK_F5, kScanF5);
    menu = menu_after(game, grace, menu.lists);
  }
  for (int i = 0; i < 8 && std::string_view(menu.page) != page; ++i) {
    press(window, VK_NEXT, 0x51);
    menu = menu_after(game, grace, menu.lists);
  }
  for (const UINT key : {VK_DOWN, VK_UP}) {  // down first; up if it lies above
    for (int i = 0; i < 40 && menu.focused != focus; ++i) {
      const std::string before = menu.focused;
      press(window, key, key == VK_DOWN ? 0x50 : 0x48);
      menu = menu_after(game, grace, menu.lists);
      if (menu.focused == before) {
        break;  // the page's end
      }
    }
  }
  return menu;
}

std::string wait_code(Game& game, const GraceUi& grace) {
  std::string code;
  for (int i = 0; i < 150 && code.size() != 6; ++i) {
    frames(game, 1);
    Sleep(20);
    code = grace.pairing_code();
  }
  return code;
}

// True once no pairing code is showing, waited for as long as wait_code waits for one.
bool wait_no_code(Game& game, const GraceUi& grace) {
  for (int i = 0; i < 150; ++i) {
    if (grace.pairing_code().empty()) {
      return true;
    }
    frames(game, 1);
    Sleep(20);
  }
  return grace.pairing_code().empty();
}

bool wait_shows(Game& game, const GraceUi& grace, const std::string& text) {
  for (int i = 0; i < 150; ++i) {
    if (grace.menu_shows(text.c_str()) != 0) {
      return true;
    }
    frames(game, 1);
    Sleep(20);
  }
  return false;
}

std::string device_rows(const grace::protocol::Json& body) {
  if (!body.is_object() || !body.contains("rows") || !body["rows"].is_array()) {
    return "NO BODY";
  }
  std::string out;
  for (const grace::protocol::Json& row : body["rows"]) {
    out += (out.empty() ? "" : "; ") + row.value("name", std::string()) + " (" + row.value("state", std::string()) + ")";
  }
  return out.empty() ? "none" : out;
}

// The demo space for the browser view alone, so that the server runs and the menu opens on GraceUI's own pages.
GraceUiStatus register_browser_demo(const GraceUiApi1* table, GraceUiConsumer consumer) {
  const grace::pages::BuiltinSpace& space = grace::pages::builtin_spaces()[1];
  GraceUiSpaceDesc desc{};
  desc.size = sizeof desc;
  desc.views = GRACEUI_VIEW_BROWSER;
  desc.version = GRACEUI_VERSION_PACK(1, 0, 0);
  desc.pages = space.pages.data();
  desc.pages_length = space.pages.size();
  desc.settings = space.settings.data();
  desc.settings_length = space.settings.size();
  desc.increment = "0.2";
  desc.increment_length = 3;
  return table->register_pages(consumer, &desc);
}

GraceUiTestServer wait_running(Game& game, const GraceUi& grace) {
  GraceUiTestServer server = grace.server();
  for (int i = 0; i < 150 && server.running == 0; ++i) {
    frames(game, 1);
    Sleep(20);
    server = grace.server();
  }
  return server;
}

bool wait_listening(Game& game, std::uint16_t port, bool want) {
  for (int i = 0; i < 150; ++i) {
    if (home_listening(port) == want) {
      return true;
    }
    frames(game, 1);
    Sleep(20);
  }
  return false;
}

void run_pairing_write(const std::wstring& dll) {
  namespace io = grace::serve::iotest;
  using grace::protocol::Json;
  Game game(false, 1920, 1080);
  const HWND window = game.window();
  cursor_into(window);
  GraceUi grace;
  if (!grace.load(dll)) {
    fatal("graceui.dll did not load, or lacks the test exports");
  }
  grace.set_network_addresses(kHomeAddress.data(), 1);
  const GraceUiApi1* table = start_host(game, grace);
  until_atlas(game, grace);
  const Connected demo = connect(table, request_for("demo", GRACEUI_VERSION_PACK(0, 1, 0), "The demo space", "notices pages"));
  const GraceUiStatus registered = register_browser_demo(table, demo.answer.consumer);
  const GraceUiTestServer server = wait_running(game, grace);
  if (registered != GRACEUI_OK || server.running == 0) {
    check(false, "pairing: the server runs", "register %s; the server %s", status_name(registered),
          server.running != 0 ? "runs" : "DOES NOT RUN");
    grace.print_log();
    return;
  }
  io::start_client_network();
  const std::uint16_t port = static_cast<std::uint16_t>(server.port);

  // 1. Off by default: nothing listens on the network address, and Pair a device says why.
  const bool closed_at_first = !home_listening(port);
  GraceUiTestMenu menu = to_focus(game, grace, window, "graceui.browser", "section-action:other-devices/pair", true);
  const std::string on_pair = menu.focused;
  const std::uint32_t refusals = menu.refusals;
  press(window, VK_RETURN, 0x1C);
  menu = menu_after(game, grace, menu.lists);
  const bool said_off = wait_shows(game, grace, "Turn on Other devices on your home network first.");
  check(closed_at_first && on_pair == "section-action:other-devices/pair" && menu.refusals == refusals + 1 && said_off &&
            grace.pairing_code().empty(),
        "pairing: off by default", "127.0.0.2 %s; focus on %s; Pair a device %s, %s",
        closed_at_first ? "closed" : "LISTENING", on_pair.c_str(), menu.refusals == refusals + 1 ? "refused" : "NOT REFUSED",
        said_off ? "saying why" : "WITHOUT ITS WORDS");

  // 2. On, from the menu: the listener opens; an unpaired device sees the pairing page alone, and no cookie.
  press(window, VK_DOWN, 0x50);
  menu = menu_after(game, grace, menu.lists);
  const std::string on_switch = menu.focused;
  press(window, VK_RETURN, 0x1C);
  menu = menu_after(game, grace, menu.lists);
  const bool opened = wait_listening(game, port, true);
  const io::Reply unpaired = io::request_ipv4(kHomeAddress, port, home_page_load(port));
  const io::Reply no_ticket = io::request_ipv4(kHomeAddress, port, home_post(port, "/api/ticket", "{}"));
  check(on_switch == "setting:dashboard.lan" && opened && unpaired.status == 200 &&
            unpaired.body.find("Pair this device") != std::string::npos && unpaired.count("set-cookie") == 0 &&
            no_ticket.status == 403,
        "pairing: on, an unpaired device sees the pairing page", "focus on %s; 127.0.0.2 %s; a page load %d%s; a ticket %d",
        on_switch.c_str(), opened ? "listening" : "NOT LISTENING", unpaired.status,
        unpaired.body.find("Pair this device") != std::string::npos ? " (the pairing page)" : " (NOT THE PAIRING PAGE)",
        no_ticket.status);

  // 3. Pair a device: the sheet shows the code and the address; a wrong code is refused; the right one pairs, once.
  press(window, VK_UP, 0x48);
  menu = menu_after(game, grace, menu.lists);
  const std::string on_pair_again = menu.focused;
  press(window, VK_RETURN, 0x1C);
  menu = menu_after(game, grace, menu.lists);
  const std::string code = wait_code(game, grace);
  if (code.size() != 6) {
    note("focus was on %s; refusals %u", on_pair_again.c_str(), menu.refusals);
  }
  const std::string spaced = code.size() == 6 ? code.substr(0, 3) + " " + code.substr(3) : std::string("?");
  const bool shows_code = wait_shows(game, grace, spaced);
  const bool shows_address = wait_shows(game, grace, "http://127.0.0.2:" + std::to_string(port) + "/");
  const std::string wrong_code = code == "000000" ? "000001" : "000000";
  const io::Reply wrong = io::request_ipv4(kHomeAddress, port,
                                           home_post(port, "/api/pair", Json{{"code", wrong_code}, {"name", "x"}}.dump()));
  const io::Reply paired = io::request_ipv4(
      kHomeAddress, port, home_post(port, "/api/pair", Json{{"code", code}, {"name", "Hallway tablet"}}.dump()));
  const std::string tablet = device_from(paired);
  const io::Reply again = io::request_ipv4(
      kHomeAddress, port, home_post(port, "/api/pair", Json{{"code", code}, {"name", "Hallway tablet"}}.dump()));
  const bool shows_paired = wait_shows(game, grace, "Hallway tablet is paired");
  const Json listed = own_topic(game, grace, "graceui.devices", [](const Json& b) { return b["rows"].size() == 1; });
  check(code.size() == 6 && shows_code && shows_address && wrong.status == 403 && paired.status == 200 &&
            !tablet.empty() && again.status == 403 && shows_paired && device_rows(listed).starts_with("Hallway tablet ("),
        "pairing: the sheet's code pairs a device once",
        "a code %s; shown %s, its address %s; a wrong code %d; the right one %d %s; again %d; the sheet %s; listed: %s",
        code.size() == 6 ? "of six digits" : "MISSING", shows_code ? "yes" : "NO", shows_address ? "yes" : "NO",
        wrong.status, paired.status, tablet.empty() ? "WITHOUT A COOKIE" : "with its cookie", again.status,
        shows_paired ? "says it is paired" : "DOES NOT SAY SO", device_rows(listed).c_str());

  // 4. Kept: devices.toml holds its name and a hash, never the cookie; the settings file never names a device.
  std::string file;
  for (int i = 0; i < 150 && file.find("Hallway tablet") == std::string::npos; ++i) {
    const std::vector<unsigned char> bytes = read_file(devices_file_of(dll));
    file.assign(bytes.begin(), bytes.end());
    frames(game, 1);
    Sleep(20);
  }
  const std::vector<unsigned char> settings_bytes = read_file(settings_file_of(dll));
  const std::string settings(settings_bytes.begin(), settings_bytes.end());
  check(file.find("graceui_devices = 1") != std::string::npos && file.find("name = \"Hallway tablet\"") != std::string::npos &&
            file.find("hash = \"") != std::string::npos && !tablet.empty() && file.find(tablet) == std::string::npos &&
            settings.find("Hallway") == std::string::npos && settings.find(tablet) == std::string::npos,
        "pairing: kept in devices.toml, never the cookie", "the file %s; the settings file %s",
        file.empty() ? "MISSING" : (file.find(tablet) == std::string::npos ? "holds a hash" : "HOLDS THE COOKIE"),
        settings.find("Hallway") == std::string::npos ? "names no device" : "NAMES THE DEVICE");

  // 5. The paired device opens the app and a WebSocket; it is refused what GraceUI marks sensitive, not the rest.
  const io::Reply app = io::request_ipv4(kHomeAddress, port, home_page_load(port, tablet));
  io::WsClient device;
  const bool device_joined = device_join(device, port, tablet);
  const std::string lan_off = answered(device, 1, "settings.set", Json{{"key", "dashboard.lan"}, {"value", false}});
  const std::string forget = answered(device, 2, "dashboard.forget_device", Json{{"id", "0123456789abcdef"}});
  const std::string pair = answered(device, 3, "dashboard.pair", Json::object());
  const std::string disconnect = answered(device, 4, "dashboard.disconnect", Json{{"confirm", true}});
  const std::string scale = answered(device, 5, "settings.set", Json{{"key", "ui.scale"}, {"value", 1.3}});
  const std::string menu_key = answered(device, 6, "settings.set", Json{{"key", "hotkeys.menu"}, {"value", "F6"}});
  const std::string hotkeys = answered(device, 7, "hotkeys.reset_all", Json{{"confirm", true}});
  const std::string notices = answered(device, 8, "mods.notices", Json{{"id", "demo"}, {"on", false}});
  check(app.status == 200 && app.body.find("Pair this device") == std::string::npos && device_from(app) == tablet &&
            device_joined && lan_off == "not_now" && forget == "not_now" && pair == "not_now" && disconnect == "not_now" &&
            menu_key == "not_now" && hotkeys == "not_now" && notices == "not_now" && scale == "ok",
        "pairing: a paired device, refused the sensitive commands",
        "the page %d%s; its WebSocket %s; dashboard.lan %s, forget %s, pair %s, disconnect %s, the menu's key %s, "
        "hotkeys %s, notices %s; ui.scale %s",
        app.status, device_from(app) == tablet ? " (its cookie renewed)" : " (NO RENEWAL)",
        device_joined ? "joined" : "REFUSED", lan_off.c_str(), forget.c_str(), pair.c_str(), disconnect.c_str(),
        menu_key.c_str(), hotkeys.c_str(), notices.c_str(), scale.c_str());

  // 6. The code lives only while its sheet is open (D113): Escape closes it, and closing the menu does too. The lists
  // are read afresh first: step 5's pairing and its device's ui.scale laid the menu out anew, so the snapshot from
  // step 4 would let menu_after return before Escape is handled (a load-dependent failure, 2026-11-23); the code's
  // end is then waited for itself, within wait_code's 3 s.
  menu = grace.menu();
  press(window, VK_ESCAPE, kScanEscape);
  menu = menu_after(game, grace, menu.lists);
  const bool gone_on_escape = wait_no_code(game, grace);
  press(window, VK_RETURN, 0x1C);  // focus is still on Pair a device
  menu = menu_after(game, grace, menu.lists);
  const std::string second = wait_code(game, grace);
  press(window, VK_F5, kScanF5);
  const bool gone_on_close = wait_no_code(game, grace);
  const io::Reply stale = io::request_ipv4(
      kHomeAddress, port, home_post(port, "/api/pair", Json{{"code", second}, {"name", "Late phone"}}.dump()));
  check(gone_on_escape && second.size() == 6 && gone_on_close && stale.status == 403 &&
            stale.body.find("none is showing") != std::string::npos,
        "pairing: the code ends with its sheet", "Escape %s; a new code %s; the menu closed %s; that code then %d",
        gone_on_escape ? "voids it" : "LEAVES IT", second.size() == 6 ? "shown" : "MISSING",
        gone_on_close ? "voids it" : "LEAVES IT", stale.status);

  // 7. A second device; then Forget the first from the menu: its WebSocket ends, its cookie opens the pairing page alone.
  menu = to_focus(game, grace, window, "graceui.browser", "section-action:other-devices/pair", true);
  press(window, VK_RETURN, 0x1C);
  menu = menu_after(game, grace, menu.lists);
  const std::string third = wait_code(game, grace);
  const io::Reply laptop_reply = io::request_ipv4(
      kHomeAddress, port, home_post(port, "/api/pair", Json{{"code", third}, {"name", "Spare laptop"}}.dump()));
  const std::string laptop = device_from(laptop_reply);
  wait_shows(game, grace, "Spare laptop is paired");
  press(window, VK_ESCAPE, kScanEscape);
  menu = menu_after(game, grace, menu.lists);
  const Json both = own_topic(game, grace, "graceui.devices", [](const Json& b) { return b["rows"].size() == 2; });
  const std::string tablet_id =
      both.is_object() && both["rows"].size() == 2 ? both["rows"][0].value("id", std::string()) : std::string();
  menu = to_focus(game, grace, window, "graceui.browser", "row:graceui.devices/" + tablet_id + "/forget", false);
  const std::string on_forget = menu.focused;
  press(window, VK_RETURN, 0x1C);
  menu = menu_after(game, grace, menu.lists);
  press(window, VK_RETURN, 0x1C);  // destructive: the second press confirms
  menu = menu_after(game, grace, menu.lists);
  const std::optional<Json> bye = device.next_of("bye", std::chrono::milliseconds(3000));
  const Json left = own_topic(game, grace, "graceui.devices", [](const Json& b) { return b["rows"].size() == 1; });
  const io::Reply revoked = io::request_ipv4(kHomeAddress, port, home_page_load(port, tablet));
  check(!laptop.empty() && on_forget == "row:graceui.devices/" + tablet_id + "/forget" && bye.has_value() &&
            bye->value("reason", std::string()) == "unauthorised" && device_rows(left).starts_with("Spare laptop (") &&
            revoked.body.find("Pair this device") != std::string::npos,
        "pairing: Forget revokes a device at once", "a second device %s; focus on %s; the first's WebSocket %s; listed: %s; "
        "its cookie then opens %s",
        laptop.empty() ? "NOT PAIRED" : "paired", on_forget.c_str(),
        bye ? bye->value("reason", std::string("?")).c_str() : "STAYED OPEN", device_rows(left).c_str(),
        revoked.body.find("Pair this device") != std::string::npos ? "the pairing page" : "THE APP");

  // 8. Off from the menu: the listener and every device's connection close; the devices stay listed.
  io::WsClient laptop_ws;
  const bool laptop_joined = device_join(laptop_ws, port, laptop);
  menu = to_focus(game, grace, window, "graceui.browser", "setting:dashboard.lan", false);
  press(window, VK_RETURN, 0x1C);
  menu = menu_after(game, grace, menu.lists);
  const std::optional<Json> shut = laptop_ws.next_of("bye", std::chrono::milliseconds(3000));
  const bool closed = wait_listening(game, port, false);
  const Json still = own_topic(game, grace, "graceui.devices",
                              [](const Json& b) { return device_rows(b) == "Spare laptop (Not connected)"; });
  check(laptop_joined && shut.has_value() && shut->value("reason", std::string()) == "shutdown" && closed &&
            device_rows(still) == "Spare laptop (Not connected)",
        "pairing: off closes every device connection", "the laptop's WebSocket %s, then %s; 127.0.0.2 %s; listed: %s",
        laptop_joined ? "joined" : "REFUSED", shut ? shut->value("reason", std::string("?")).c_str() : "STAYED OPEN",
        closed ? "closed" : "STILL LISTENING", device_rows(still).c_str());
  press(window, VK_F5, kScanF5);
  frames(game, 3);

  // 9. The log names no address, code, cookie or device.
  std::string named;
  char line[200];
  for (std::uint32_t i = 0; grace.log_line(i, line, sizeof line) > 0; ++i) {
    for (const std::string& secret : {std::string("127.0.0.2"), code, second, third, tablet, laptop,
                                      std::string("Hallway"), std::string("Spare laptop")}) {
      if (!secret.empty() && std::strstr(line, secret.c_str()) != nullptr) {
        named = line;
      }
    }
  }
  check(named.empty() && grace.logged("a device was paired with the browser view (2 paired)") &&
            grace.logged("a device was forgotten (1 paired)"),
        "pairing: the log names no address, code, cookie or device", "%s",
        named.empty() ? "counts only" : named.c_str());

  // For the next session: the laptop's cookie, which only its hash in devices.toml can match.
  if (HANDLE note = CreateFileW(device_note_of(dll).c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                                FILE_ATTRIBUTE_NORMAL, nullptr);
      note != INVALID_HANDLE_VALUE) {
    DWORD written = 0;
    WriteFile(note, laptop.data(), static_cast<DWORD>(laptop.size()), &written, nullptr);
    CloseHandle(note);
  }
}

void run_pairing_read(const std::wstring& dll) {
  namespace io = grace::serve::iotest;
  using grace::protocol::Json;
  g_keep_settings = true;
  const std::vector<unsigned char> note = read_file(device_note_of(dll));
  const std::string laptop(note.begin(), note.end());
  DeleteFileW(device_note_of(dll).c_str());
  Game game(false, 1920, 1080);
  GraceUi grace;
  if (!grace.load(dll)) {
    fatal("graceui.dll did not load, or lacks the test exports");
  }
  grace.set_network_addresses(kHomeAddress.data(), 1);
  const GraceUiApi1* table = start_host(game, grace);
  until_atlas(game, grace);
  const Connected demo = connect(table, request_for("demo", GRACEUI_VERSION_PACK(0, 1, 0), "The demo space", "notices pages"));
  register_browser_demo(table, demo.answer.consumer);
  const GraceUiTestServer server = wait_running(game, grace);
  io::start_client_network();
  const std::uint16_t port = static_cast<std::uint16_t>(server.port);
  const Json listed = own_topic(game, grace, "graceui.devices", [](const Json& b) { return b["rows"].size() == 1; });
  // Other devices was left off: on again from this PC's browser (dashboard.lan is never a device's to change).
  const io::Reply page = io::request(port, io::page_load(port));
  const std::string cookie = io::cookie_from(page);
  io::WsClient pc;
  const bool joined = !cookie.empty() && pc.join(port, cookie, io::fetch_ticket(port, cookie));
  const std::string on = joined ? answered(pc, 1, "settings.set", Json{{"key", "dashboard.lan"}, {"value", true}})
                                : std::string("not joined");
  const bool opened = wait_listening(game, port, true);
  const io::Reply kept = io::request_ipv4(kHomeAddress, port, home_page_load(port, laptop));
  io::WsClient device;
  const bool device_joined = device_join(device, port, laptop);
  const io::Reply stranger =
      io::request_ipv4(kHomeAddress, port, home_page_load(port, std::string(laptop.size(), 'A')));
  check(server.running == 1 && grace.logged("paired devices: 1 kept from an earlier session, 0 left out") &&
            device_rows(listed).starts_with("Spare laptop (") && on == "ok" && opened && !laptop.empty() &&
            kept.status == 200 && kept.body.find("Pair this device") == std::string::npos && device_joined &&
            stranger.body.find("Pair this device") != std::string::npos,
        "pairing: the next session keeps the device", "listed: %s; on from this PC %s; 127.0.0.2 %s; the kept cookie "
        "opens %s, its WebSocket %s; another cookie the %s",
        device_rows(listed).c_str(), on.c_str(), opened ? "listening" : "NOT LISTENING",
        kept.body.find("Pair this device") == std::string::npos ? "the app" : "THE PAIRING PAGE",
        device_joined ? "joined" : "REFUSED",
        stranger.body.find("Pair this device") != std::string::npos ? "pairing page" : "APP");
}

// Until the browser view's own port can be bound: a connection whose server closed it first holds its port for up to a
// minute after its process (TIME_WAIT). GraceUI, which binds for itself alone, finds it taken and tries again every few
// seconds, as it should; a scenario started within that minute counts on it at once. Asked for as GraceUI asks, on
// 127.0.0.1 and on 127.0.0.2, the pairing scenarios' home network.
void await_port(std::uint16_t port) {
  using grace::serve::iotest::PortHolder;
  for (int i = 0; i < 150 && !(PortHolder(port).held() && PortHolder(port, 2).held()); ++i) {
    Sleep(500);
  }
}

void run_pairing(const std::wstring& dll) {
  DeleteFileW(devices_file_of(dll).c_str());
  DeleteFileW(device_note_of(dll).c_str());
  for (const wchar_t* child : {L"pairing-write", L"pairing-read"}) {
    std::fflush(stdout);
    await_port(8642);
    const int status = run_child(dll, child);
    char name[64];
    std::snprintf(name, sizeof name, "%ls scenario", child);
    check(status == 0, name, "its process ended with %d", status);
  }
  DeleteFileW(devices_file_of(dll).c_str());
  DeleteFileW(device_note_of(dll).c_str());
  DeleteFileW(settings_file_of(dll).c_str());
}

// ---- D408: a process that is not the game.

void write_settings(const std::wstring& dll, const grace::protocol::Json& whole) {
  const std::wstring file = settings_file_of(dll);
  CreateDirectoryW(file.substr(0, file.find_last_of(L'\\')).c_str(), nullptr);
  const std::string text = whole.dump(2);
  const HANDLE out = CreateFileW(file.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (out == INVALID_HANDLE_VALUE) {
    fatal("the settings file could not be written");
  }
  DWORD written = 0;
  WriteFile(out, text.data(), static_cast<DWORD>(text.size()), &written, nullptr);
  CloseHandle(out);
}

GraceUiBrowserView view_of(const GraceUiApi1* table, GraceUiConsumer consumer) {
  GraceUiBrowserView view{};
  view.size = sizeof view;
  if (table->browser_view(consumer, &view) != GRACEUI_OK) {
    view.port = 0xFFFFFFFFu;
  }
  return view;
}

// GraceUI told to serve alone, its table asked for, and the demo's pages registered for the browser: the consumer, once
// the port is there.
struct Served {
  const GraceUiApi1* table = nullptr;
  GraceUiConsumer consumer = 0;
  GraceUiStatus asked = GRACEUI_FAULT;
  GraceUiStatus connected = GRACEUI_FAULT;
  ULONGLONG took = 0;  // from the first request to the port
  std::uint32_t port = 0;
};

Served serve_alone(GraceUi& grace, const std::wstring& dll) {
  Served out;
  if (!grace.load(dll)) {
    fatal("graceui.dll did not load, or lacks the test exports");
  }
  const auto serve_only = function_of<GraceUiServeOnlyFn>(grace.module, "GraceUI_ServeOnly");
  if (serve_only == nullptr) {
    fatal("graceui.dll has no GraceUI_ServeOnly");
  }
  out.asked = serve_only();
  const ULONGLONG from = GetTickCount64();
  out.table = grace.table();
  if (out.table == nullptr) {
    fatal("GraceUI_RequestApi(1) answered null: no table");
  }
  const Connected demo = connect(out.table, request_for("demo", GRACEUI_VERSION_PACK(0, 1, 0), "The demo space", "pages"));
  out.connected = demo.status;
  out.consumer = demo.answer.consumer;
  register_browser_demo(out.table, out.consumer);
  while (out.port == 0 && GetTickCount64() - from < 10000) {
    Sleep(20);
    out.port = view_of(out.table, out.consumer).port;
  }
  out.took = GetTickCount64() - from;
  return out;
}

void run_serve_only(const std::wstring& dll) {
  namespace io = grace::serve::iotest;
  using grace::protocol::Json;
  io::start_client_network();
  g_keep_settings = true;
  const std::uint16_t port = io::free_port();
  SetEnvironmentVariableW(L"GRACEUI_TEST_PORT", std::to_wstring(port).c_str());
  // The player's file, as the game left it: the browser view off there, other devices let in, the menu on another key.
  const Json left{{"dashboard.enabled", false}, {"dashboard.lan", true}, {"hotkeys.menu", "F6"}};
  // Two values no GraceUI writes (D413): the flag as words, and a binding whose key is a number, each left out alone.
  const auto bound = [](const char* key) {
    return Json{{"mod", "elsewhere"}, {"action", "open"}, {"key", key}, {"chord", 0u}};
  };
  write_settings(dll, {{"graceui_settings", 1},
                             {"values", left},
                             {"no_game_yet", "yes"},
                             {"hotkey_bindings", {bound("F7"), {{"mod", "elsewhere"}, {"action", "bad"}, {"key", 7}}}}});
  const std::wstring file = settings_file_of(dll);
  const std::wstring user = file.substr(0, file.find_last_of(L'\\') + 1);
  DeleteFileW((user + L"graceui-dashboard.log").c_str());
  const std::vector<unsigned char> game_log = read_file(user + L"graceui.log");

  GraceUi grace;
  const Served served = serve_alone(grace, dll);
  const GraceUiTestState state = grace.state();
  const auto has = [&](const char* cap) { return served.table->has_cap(cap, std::strlen(cap)); };
  const GraceUiStatus noticed = post(served.table, served.consumer, "Never drawn");
  std::uint64_t panel = 0;
  GraceUiPanelDesc desc{};
  desc.size = sizeof desc;
  desc.width = 100;
  desc.height = 100;
  const GraceUiStatus drawn = served.table->create_panel(served.consumer, &desc, &panel);
  const GraceUiBrowserView none = view_of(served.table, served.consumer);
  check(served.asked == GRACEUI_OK && served.connected == GRACEUI_OK && served.port == port && served.took < 5000 &&
            state.host == GRACEUI_TEST_HOST_SERVING && state.hooks_installed == 0 && has("pages") == 1 &&
            has("browser-view") == 1 && has("panels") == 0 && has("notices") == 0 && noticed == GRACEUI_INACTIVE &&
            drawn == GRACEUI_INACTIVE && none.serve_only == 1 && none.tabs == 0 && none.idle_ms == GRACEUI_NO_TAB_YET,
        "serve only: the pages served with no window, no hook and nothing drawn",
        "asked: %s; connect: %s; served on port %u after %llu ms, though the browser view is off for the game; host %u, "
        "%u hooks; caps pages %u, browser-view %u, panels %u, notices %u; a notice: %s, a panel: %s; no tab yet: %s",
        status_name(served.asked), status_name(served.connected), served.port, served.took, state.host,
        state.hooks_installed, has("pages"), has("browser-view"), has("panels"), has("notices"), status_name(noticed),
        status_name(drawn), none.idle_ms == GRACEUI_NO_TAB_YET ? "yes" : "NO");

  // A tab, a setting changed from it, and the tab closed.
  const io::Reply page = io::request(port, io::page_load(port));
  const std::string cookie = io::cookie_from(page);
  auto tab = std::make_unique<io::WsClient>();
  Json welcome;
  const bool joined = !cookie.empty() && tab->join(port, cookie, io::fetch_ticket(port, cookie), &welcome);
  const auto until_tabs = [&](std::uint32_t tabs) {
    GraceUiBrowserView view = view_of(served.table, served.consumer);
    for (int i = 0; i < 150 && view.tabs != tabs; ++i) {
      Sleep(20);
      view = view_of(served.table, served.consumer);
    }
    return view;
  };
  const GraceUiBrowserView one = until_tabs(1);
  tab->send_json(Json{{"v", 1}, {"t", "sub"}, {"space", "graceui"}, {"id", 7}, {"topic", "pages"}});
  const std::optional<Json> pages = tab->next_of("state", std::chrono::milliseconds(3000));
  const std::string pages_text = pages ? pages->dump() : std::string();
  const std::string scale = answered(*tab, 1, "settings.set", Json{{"key", "ui.scale"}, {"value", 1.5}});
  const std::string lan = answered(*tab, 2, "settings.set", Json{{"key", "dashboard.lan"}, {"value", false}});
  const bool home = home_listening(port);
  // A button of the mod's page, heard through the C++ wrapper, whose poll asked for hotkeys once, which no game has.
  tab->send_json(Json{{"v", 1}, {"t", "cmd"}, {"space", "demo"}, {"id", 3}, {"name", "bell.hush"},
                      {"args", {{"on", true}}}});
  const graceui::Api api(served.table);
  std::vector<char> frame(GRACEUI_FRAME_FROM_PAGE_MAX);
  GraceUiEvent event{};
  GraceUiStatus polled = GRACEUI_OK;
  bool heard = false;
  for (int i = 0; i < 150 && !heard && polled == GRACEUI_OK; ++i) {
    polled = api.poll(served.consumer, event, frame.data(), frame.size());
    heard = polled == GRACEUI_OK && event.kind == GRACEUI_EVENT_COMMAND &&
            std::string_view(frame.data(), static_cast<std::size_t>(event.frame_length)).find("bell.hush") !=
                std::string_view::npos;
    if (event.kind == GRACEUI_EVENT_NONE) {
      Sleep(20);
    }
  }
  check(heard, "serve only: a page's button reaches the mod through the C++ wrapper", "poll: %s; the command %s",
        status_name(polled), heard ? "came" : "NEVER CAME");

  // The game writes the file while this program serves (D413): a hotkey bound anew, and later that a game has run. What a
  // tab changes then is written with both as the game left them.
  const auto kept_at = [&](double scale) {
    Json now;
    for (int i = 0; i < 300; ++i) {
      now = kept_settings(dll);
      if (now.is_object() && now.contains("values") && now["values"].value("ui.scale", 0.0) == scale) {
        break;
      }
      Sleep(20);
    }
    return now;
  };
  const auto key_kept = [](const Json& kept) {
    return kept.contains("hotkey_bindings") && !kept["hotkey_bindings"].empty()
               ? kept["hotkey_bindings"][0].value("key", std::string("none")) : std::string("none");
  };
  Json by_game = kept_at(1.5);
  const bool words_out = !by_game.contains("no_game_yet");
  by_game["hotkey_bindings"] = Json::array({bound("F8")});
  by_game["no_game_yet"] = true;
  write_settings(dll, by_game);
  const std::string second = answered(*tab, 4, "settings.set", Json{{"key", "ui.scale"}, {"value", 1.35}});
  const Json first_kept = kept_at(1.35);
  by_game = first_kept;
  by_game["hotkey_bindings"] = Json::array({bound("F9")});
  by_game.erase("no_game_yet");
  write_settings(dll, by_game);
  const std::string third = answered(*tab, 5, "settings.set", Json{{"key", "ui.scale"}, {"value", 1.2}});
  const Json second_kept = kept_at(1.2);
  check(words_out && second == "ok" && key_kept(first_kept) == "F8" && first_kept.value("no_game_yet", Json()) == true &&
            third == "ok" && key_kept(second_kept) == "F9" && !second_kept.contains("no_game_yet"),
        "serve only: what the game wrote meanwhile stays, its hotkeys and that it has run",
        "a flag in words %s; a change: %s, the key %s, no game yet: %s; the game's next, then a change: %s, the key %s, no "
        "game yet: %s",
        words_out ? "left out" : "KEPT", second.c_str(), key_kept(first_kept).c_str(),
        first_kept.contains("no_game_yet") ? "yes" : "no", third.c_str(), key_kept(second_kept).c_str(),
        second_kept.contains("no_game_yet") ? "yes" : "no");

  // A program with the file open keeps GraceUI's from taking its place: what was changed is written once it lets go.
  HANDLE holder = INVALID_HANDLE_VALUE;
  for (int i = 0; i < 100 && holder == INVALID_HANDLE_VALUE; ++i) {  // GraceUI's own write of it may not be over yet
    Sleep(i == 0 ? 0 : 20);
    holder = CreateFileW(file.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL,
                         nullptr);
  }
  const bool opened = holder != INVALID_HANDLE_VALUE;
  const std::string fourth = answered(*tab, 6, "settings.set", Json{{"key", "ui.scale"}, {"value", 1.4}});
  Sleep(1500);
  const Json meanwhile = kept_settings(dll);
  if (opened) {
    CloseHandle(holder);
  }
  const Json third_kept = kept_at(1.4);
  const bool held = meanwhile.is_object() && meanwhile["values"].value("ui.scale", 0.0) == 1.2;
  check(opened && fourth == "ok" && held && third_kept["values"].value("ui.scale", 0.0) == 1.4,
        "serve only: a change made while a program has the settings file open is kept once it lets go",
        "the change: %s; the file while it was open: %s; after: ui.scale %.2f", fourth.c_str(),
        !opened ? "NOT OPENED" : !meanwhile.is_object() ? "NOT READ" : held ? "as it was" : "REPLACED",
        third_kept["values"].value("ui.scale", 0.0));
  tab.reset();
  const GraceUiBrowserView gone = until_tabs(0);
  Sleep(1500);
  const GraceUiBrowserView idle = view_of(served.table, served.consumer);
  check(joined && one.tabs == 1 && one.idle_ms == 0 && !pages_text.empty() &&
            pages_text.find("graceui.hotkeys") == std::string::npos &&
            pages_text.find("other-devices") == std::string::npos && scale == "ok" && lan != "ok" && !home &&
            gone.tabs == 0 && idle.idle_ms >= 1000 && idle.idle_ms < 10000,
        "serve only: a tab counted, GraceUI's own pages without the game's, this PC alone",
        "the tab %s: %u, idle %llu; GraceUI's pages %s; ui.scale: %s; dashboard.lan: %s; the home network %s; the tab "
        "gone: %u, idle for %llu ms",
        joined ? "joined" : "REFUSED", one.tabs, static_cast<unsigned long long>(one.idle_ms),
        pages_text.find("graceui.hotkeys") == std::string::npos ? "without Hotkeys" : "WITH HOTKEYS", scale.c_str(),
        lan.c_str(), home ? "LISTENED ON" : "not listened on", gone.tabs, static_cast<unsigned long long>(idle.idle_ms));

  // The end: the port free as the call returns, the change kept with what the game had, nothing after it.
  const ULONGLONG from = GetTickCount64();
  const GraceUiStatus stopped = served.table->stop_serving(served.consumer);
  const ULONGLONG took = GetTickCount64() - from;
  const bool free = io::PortHolder(port).held();
  const Json kept = kept_settings(dll);
  const std::vector<unsigned char> log_then = read_file(user + L"graceui-dashboard.log");
  const GraceUiStatus after = served.table->publish(served.consumer, "{}", 2);
  const GraceUiStatus again = served.table->stop_serving(served.consumer);
  Sleep(1500);
  const std::vector<unsigned char> log_now = read_file(user + L"graceui-dashboard.log");
  Json expected = left;
  expected["ui.scale"] = 1.4;
  const auto unordered = [](const Json& values) { return nlohmann::json::parse(values.dump()); };  // as sets of keys
  check(stopped == GRACEUI_OK && took < 3000 && free && kept.is_object() &&
            unordered(kept["values"]) == unordered(expected) &&
            after == GRACEUI_INACTIVE && again == GRACEUI_INACTIVE && !log_then.empty() && log_then == log_now &&
            read_file(user + L"graceui.log") == game_log && grace.state().host == GRACEUI_TEST_HOST_STOPPED,
        "serve only: stopped, the port free and the settings kept as the call returns",
        "stop: %s in %llu ms; the port %s; kept: %s; then publish: %s, stop: %s; its own log %zu bytes, %s; the game's "
        "log %s",
        status_name(stopped), took, free ? "free" : "STILL HELD", kept.is_object() ? kept["values"].dump().c_str() : "-",
        status_name(after), status_name(again), log_then.size(), log_then == log_now ? "still" : "WRITTEN ON",
        read_file(user + L"graceui.log") == game_log ? "untouched" : "TOUCHED");
  DeleteFileW((user + L"graceui-dashboard.log").c_str());
  DeleteFileW(file.c_str());
  SetEnvironmentVariableW(L"GRACEUI_TEST_PORT", nullptr);

  // Refused in the game's own program, by its name and by the short one Windows may give it (D408, D413).
  const std::wstring folder = folder_of_this_program() + L"as-the-game\\";
  CreateDirectoryW(folder.c_str(), nullptr);
  const std::wstring game = folder + L"eldenring.exe";
  const bool copied = CopyFileW(this_program().c_str(), game.c_str(), FALSE) != FALSE;
  wchar_t shorter[MAX_PATH] = {};
  const DWORD length = GetShortPathNameW(game.c_str(), shorter, MAX_PATH);
  const bool has_short = length != 0 && length < MAX_PATH && std::wcschr(shorter, L'~') != nullptr;
  std::fflush(stdout);
  const int by_name = copied ? run_child(dll, L"serve-only-refused", game) : -1;
  const int by_short = copied && has_short ? run_child(dll, L"serve-only-refused", shorter) : by_name;
  DeleteFileW(game.c_str());
  RemoveDirectoryW(folder.c_str());
  check(copied && by_name == 0 && by_short == 0, "serve only: refused in the game's own program, whatever name it has",
        "by its name: %d; by its short name (%s): %d", by_name, has_short ? "tried" : "this volume gives none", by_short);
}

// run_serve_only's child, a copy of this program under the game's own name.
void run_serve_only_refused(const std::wstring& dll) {
  const HMODULE module = LoadLibraryW(dll.c_str());
  const auto serve_only = module != nullptr ? function_of<GraceUiServeOnlyFn>(module, "GraceUI_ServeOnly") : nullptr;
  const GraceUiStatus asked = serve_only != nullptr ? serve_only() : GRACEUI_FAULT;
  check(asked == GRACEUI_REFUSED, "serve only: refused in the game's own program", "asked: %s", status_name(asked));
}

// The closed game's program, in a process of its own (run_closed_then_game's child): it serves, and once told to it
// changes a setting from a tab and stops at once.
void run_closed_program(const std::wstring& dll) {
  namespace io = grace::serve::iotest;
  using grace::protocol::Json;
  io::start_client_network();
  g_keep_settings = true;
  wchar_t name[64] = {};
  GetEnvironmentVariableW(L"GRACE_HARNESS_CLOSED", name, 48);
  const HANDLE ready = OpenEventW(EVENT_MODIFY_STATE, FALSE, (std::wstring(name) + L"-ready").c_str());
  const HANDLE end = OpenEventW(SYNCHRONIZE, FALSE, (std::wstring(name) + L"-end").c_str());
  if (ready == nullptr || end == nullptr) {
    fatal("closed program: no events to meet by");
  }
  GraceUi grace;
  const Served served = serve_alone(grace, dll);
  const auto port = static_cast<std::uint16_t>(served.port);
  const std::string cookie = io::cookie_from(io::request(port, io::page_load(port)));
  io::WsClient tab;
  const bool joined = !cookie.empty() && tab.join(port, cookie, io::fetch_ticket(port, cookie));
  SetEvent(ready);
  WaitForSingleObject(end, 60000);
  const std::string scale = answered(tab, 1, "settings.set", Json{{"key", "ui.scale"}, {"value", 1.5}});
  const GraceUiStatus stopped = served.table->stop_serving(served.consumer);
  check(joined && scale == "ok" && stopped == GRACEUI_OK, "closed, then the game: the program's part",
        "its tab %s; ui.scale: %s; stop: %s", joined ? "joined" : "REFUSED", scale.c_str(), status_name(stopped));
}

void run_closed_then_game(const std::wstring& dll) {
  namespace io = grace::serve::iotest;
  using grace::protocol::Json;
  io::start_client_network();
  g_keep_settings = true;
  DeleteFileW(settings_file_of(dll).c_str());
  const std::uint16_t port = io::free_port();
  SetEnvironmentVariableW(L"GRACEUI_TEST_PORT", std::to_wstring(port).c_str());
  const std::wstring name = L"Local\\grace-harness-closed-" + std::to_wstring(GetCurrentProcessId());
  SetEnvironmentVariableW(L"GRACE_HARNESS_CLOSED", name.c_str());
  const HANDLE ready = CreateEventW(nullptr, TRUE, FALSE, (name + L"-ready").c_str());
  const HANDLE end = CreateEventW(nullptr, TRUE, FALSE, (name + L"-end").c_str());
  std::fflush(stdout);
  std::wstring command = L"\"" + this_program() + L"\" --dll \"" + dll + L"\" --scenario closed-program";
  STARTUPINFOW startup{};
  startup.cb = sizeof startup;
  PROCESS_INFORMATION process{};
  if (!CreateProcessW(this_program().c_str(), command.data(), nullptr, nullptr, TRUE, 0, nullptr, nullptr, &startup,
                      &process)) {
    fatal("closed, then the game: the program did not start");
  }
  const bool served = WaitForSingleObject(ready, 60000) == WAIT_OBJECT_0;

  // The game starts while the program still serves: its GraceUI reads the settings and waits for the port.
  Game game(false, 1920, 1080);
  GraceUi grace;
  if (!grace.load(dll)) {
    fatal("graceui.dll did not load, or lacks the test exports");
  }
  const GraceUiApi1* table = start_host(game, grace);
  until_atlas(game, grace);
  const Connected demo = connect(table, request_for("demo", GRACEUI_VERSION_PACK(0, 1, 0), "The demo space", "pages"));
  register_browser_demo(table, demo.answer.consumer);
  for (int i = 0; i < 300 && !grace.logged("it is tried again every few seconds"); ++i) {
    frames(game, 1);
    Sleep(20);
  }
  const bool waited = grace.logged("it is tried again every few seconds");
  // A setting changed here meanwhile, and only then the program's own, a moment before it ends.
  const GraceUiTestMenu on =
      to_focus(game, grace, game.window(), "graceui.menu", "setting:ui.menu.table_rows", true);
  press(game.window(), VK_RIGHT, 0x4D);
  menu_after(game, grace, on.lists);
  frames(game, 20);
  const std::string rows = grace.setting("ui.menu.table_rows");
  SetEvent(end);
  const ULONGLONG from = GetTickCount64();
  while (grace.server().running == 0 && GetTickCount64() - from < 9000) {
    frames(game, 1);
    Sleep(20);
  }
  const ULONGLONG took = GetTickCount64() - from;
  const bool runs = grace.server().running == 1;
  for (int i = 0; i < 100 && grace.setting("ui.scale") != "1.5"; ++i) {
    frames(game, 1);
    Sleep(20);
  }
  WaitForSingleObject(process.hProcess, 60000);
  DWORD code = 1;
  GetExitCodeProcess(process.hProcess, &code);
  CloseHandle(process.hThread);
  CloseHandle(process.hProcess);
  frames(game, 20);
  const Json kept = kept_settings(dll);
  const std::string scale = grace.setting("ui.scale");
  const GraceUiBrowserView view = view_of(table, demo.answer.consumer);
  const GraceUiStatus refused = table->stop_serving(demo.answer.consumer);
  const auto serve_only = function_of<GraceUiServeOnlyFn>(grace.module, "GraceUI_ServeOnly");
  const GraceUiStatus late = serve_only != nullptr ? serve_only() : GRACEUI_FAULT;
  check(served && waited && runs && code == 0 && scale == "1.5" && !rows.empty() &&
            grace.setting("ui.menu.table_rows") == rows && kept.is_object() &&
            kept["values"].value("ui.scale", 0.0) == 1.5 && kept["values"].contains("ui.menu.table_rows") &&
            view.serve_only == 0 && view.port == port && refused == GRACEUI_REFUSED && late == GRACEUI_TOO_LATE,
        "closed, then the game: the address and both sides' settings pass over",
        "the program served (%s), the game waited (%s) and had the port %llu ms after the program was told to end "
        "(its process: %lu); ui.scale, changed there, %s here; table rows, changed here, %s; the file: %s; the game's "
        "stop_serving: %s; its GraceUI_ServeOnly: %s",
        served ? "yes" : "NO", waited ? "yes" : "NO", took, code, scale.c_str(), rows.c_str(),
        kept.is_object() ? kept["values"].dump().c_str() : "-", status_name(refused), status_name(late));
  DeleteFileW(settings_file_of(dll).c_str());
  SetEnvironmentVariableW(L"GRACEUI_TEST_PORT", nullptr);
}

void run_quiet(const std::wstring& dll) {
  DeleteFileW(settings_file_of(dll).c_str());
  for (const wchar_t* child : {L"quiet-write", L"quiet-read"}) {
    std::fflush(stdout);
    const int status = run_child(dll, child);
    char name[64];
    std::snprintf(name, sizeof name, "%ls scenario", child);
    check(status == 0, name, "its process ended with %d", status);
  }
  DeleteFileW(settings_file_of(dll).c_str());
}

// ---- The display (D180): what a mod learns at connect (ui.scale and its default; the size once a swap chain is bound),
// its GRACEUI_EVENT_DISPLAY once after warm-up and after each change of the size or ui.scale, only at 1.2's event size,
// and a GRACEUI_FACE_SCALED face baked at its pixel height times the content scale.

GraceUiStatus face_of(const GraceUiApi1* table, GraceUiConsumer me, const std::vector<unsigned char>& data,
                      std::uint32_t pixels, std::uint32_t flags, std::uint32_t& id) {
  GraceUiFaceDesc desc{};
  desc.size = sizeof desc;
  desc.pixel_height = pixels;
  desc.data = data.data();
  desc.data_length = data.size();
  desc.flags = flags;
  return table->register_face(me, &desc, &id);
}

std::vector<GraceUiEvent> displays_of(const GraceUiApi1* table, GraceUiConsumer me,
                                      std::uint32_t size = sizeof(GraceUiEvent)) {
  std::vector<GraceUiEvent> out;
  for (const GraceUiEvent& e : poll_holder(table, me, size)) {
    if (e.kind == GRACEUI_EVENT_DISPLAY) {
      out.push_back(e);
    }
  }
  return out;
}

bool close_to(float a, float b) { return std::fabs(a - b) < 0.002f; }

std::string display_text(const std::vector<GraceUiEvent>& events) {
  std::string text;
  for (const GraceUiEvent& e : events) {
    char one[192];
    std::snprintf(one, sizeof one,
                  "%ux%u, ui.scale %.2f (default %.2f), scale %.3f, content %.3f, faces %.3f, Plain text %u",
                  e.display_width, e.display_height, e.ui_scale, e.ui_scale_default, e.scale, e.content_scale,
                  e.faces_scale, e.plain_text);
    text += text.empty() ? "" : "; ";
    text += one;
  }
  return text.empty() ? "none" : text;
}

// ---- Rebinding hotkeys (G37, D208 to D210): in the menu, a row's key captured, a taken one asked about and moved, the
// menu's key moved; each mod built for ABI 1.4 told by GRACEUI_EVENT_HOTKEY_CHANGED and describe_hotkey; all kept for
// the next session, in two processes of their own; then every hotkey reset from the page's action.

GraceUiStatus hotkey_of(const GraceUiApi1* table, GraceUiConsumer mod, const char* action, const char* name,
                        std::uint32_t vk, std::uint32_t& id) {
  GraceUiHotkeyDesc desc{};
  desc.size = sizeof desc;
  desc.key = vk;
  desc.action = action;
  desc.action_length = std::strlen(action);
  desc.name = name;
  desc.name_length = std::strlen(name);
  return table->register_hotkey(mod, &desc, &id);
}

GraceUiHotkeyBinding binding_of(const GraceUiApi1* table, GraceUiConsumer mod, std::uint32_t id, GraceUiStatus& status) {
  GraceUiHotkeyBinding out{};
  out.size = sizeof out;
  status = GRACEUI_API1_COVERS(table, describe_hotkey) ? table->describe_hotkey(mod, id, &out) : GRACEUI_NOT_YET;
  return out;
}

// The ids of the hotkeys whose change the mod was told of, until it has none waiting.
std::vector<std::uint32_t> changes_of(const GraceUiApi1* table, GraceUiConsumer mod) {
  std::vector<std::uint32_t> ids;
  for (const GraceUiEvent& e : poll_holder(table, mod)) {
    if (e.kind == GRACEUI_EVENT_HOTKEY_CHANGED) {
      ids.push_back(e.hotkey_id);
    }
  }
  return ids;
}

// The cell `column` of the Hotkeys page's row `id`, as GraceUI's space last published it.
std::string hotkey_cell(const grace::protocol::Json& body, const char* id, const char* column) {
  if (body.is_object() && body.contains("rows") && body["rows"].is_array()) {
    for (const grace::protocol::Json& row : body["rows"]) {
      if (row.is_object() && row.value("id", std::string()) == id) {
        return row.value(column, std::string());
      }
    }
  }
  return {};
}

// The menu opened (with `menu_vk`), on the Hotkeys page, focus moved down to `focus`.
GraceUiTestMenu to_hotkeys(Game& game, const GraceUi& grace, HWND window, const char* focus, UINT menu_vk = VK_F5,
                           UINT menu_scan = kScanF5) {
  GraceUiTestMenu menu = grace.menu();
  if (menu.open == 0) {
    press(window, menu_vk, menu_scan);
    menu = menu_after(game, grace, 0);
  }
  for (int i = 0; i < 6 && std::string_view(menu.page) != "graceui.hotkeys"; ++i) {
    press(window, VK_NEXT, 0x51);
    menu = menu_after(game, grace, menu.lists);
  }
  for (int i = 0; i < 6 && std::string_view(menu.focused) != "action:reset-all"; ++i) {
    press(window, VK_UP, 0x48);
    menu = menu_after(game, grace, menu.lists);
  }
  for (int i = 0; i < 30 && std::string_view(menu.focused) != focus; ++i) {
    press(window, VK_DOWN, 0x50);
    menu = menu_after(game, grace, menu.lists);
  }
  return menu;
}

grace::protocol::Json wait_for_bindings(Game& game, const std::wstring& dll, bool want_some) {
  grace::protocol::Json kept;
  for (int i = 0; i < 150; ++i) {
    kept = kept_settings(dll);
    if (!kept.is_discarded() && kept.is_object() && kept.contains("hotkey_bindings") == want_some) {
      break;
    }
    frames(game, 1);
    Sleep(20);
  }
  return kept;
}

void run_bindings_write(const std::wstring& dll) {
  using grace::protocol::Json;
  Game game(false, 1920, 1080);
  const HWND window = game.window();
  cursor_into(window);
  GraceUi grace;
  if (!grace.load(dll)) {
    fatal("graceui.dll did not load, or lacks the test exports");
  }
  const GraceUiApi1* table = grace.table();
  if (table == nullptr) {
    fatal("no table");
  }
  const Connected tide = connect(table, request_for("tide-charts", GRACEUI_VERSION_PACK(0, 2, 16), "Tide Charts", "hotkeys hotkey-bindings wake"));
  const Connected camp = connect(table, request_for("quiet-camp", GRACEUI_VERSION_PACK(0, 2, 16), "Quiet Camp", "hotkeys hotkey-bindings"));
  GraceUiConnectRequest older_request = request_for("older-mod", GRACEUI_VERSION_PACK(0, 2, 2), "Older mod", "hotkeys");
  older_request.abi_minor = 3;
  const Connected older = connect(table, older_request);
  std::uint32_t tide_id = 0, camp_id = 0, older_id = 0;
  const GraceUiStatus tide_status = hotkey_of(table, tide.answer.consumer, "tide-table", "Show the tide table", VK_F9, tide_id);
  const GraceUiStatus camp_status = hotkey_of(table, camp.answer.consumer, "pitch-tent", "Pitch the tent", VK_F7, camp_id);
  const GraceUiStatus older_status = hotkey_of(table, older.answer.consumer, "old", "An old one", VK_F11, older_id);
  GraceUiStatus described_status = GRACEUI_FAULT;
  const GraceUiHotkeyBinding before = binding_of(table, tide.answer.consumer, tide_id, described_status);
  GraceUiStatus foreign_status = GRACEUI_FAULT;
  binding_of(table, camp.answer.consumer, tide_id, foreign_status);
  GraceUiHotkeyBinding short_one{};
  short_one.size = 16;
  const GraceUiStatus small_status = table->describe_hotkey(tide.answer.consumer, tide_id, &short_one);
  const bool cap = table->has_cap(GRACEUI_CAP_HOTKEY_BINDINGS, std::strlen(GRACEUI_CAP_HOTKEY_BINDINGS)) != 0;
  check(tide.status == GRACEUI_OK && camp.status == GRACEUI_OK && older.status == GRACEUI_OK && cap &&
            tide_status == GRACEUI_OK && camp_status == GRACEUI_OK && older_status == GRACEUI_OK &&
            described_status == GRACEUI_OK && before.key == VK_F9 && std::string(before.key_text) == "F9" &&
            before.bound == GRACEUI_HOTKEY_KEY_BOUND && before.chord_text[0] == '\0' &&
            foreign_status == GRACEUI_REFUSED && small_status == GRACEUI_REFUSED && table->abi_minor >= 4u,
        "bindings: describe_hotkey",
        "has_cap(\"%s\") %s, minor %u; Tide Charts' F9: %s, key %u \"%s\", bound %u; another mod's id %s; a binding "
        "of 16 bytes %s",
        GRACEUI_CAP_HOTKEY_BINDINGS, cap ? "yes" : "NO", table->abi_minor, status_name(described_status), before.key,
        before.key_text, before.bound, status_name(foreign_status), status_name(small_status));

  void* tide_wake = nullptr;  // its wait handle (D212): set by the change below
  table->wake_event(tide.answer.consumer, &tide_wake);
  start_host(game, grace);
  until_atlas(game, grace);
  // 1. Change key on Tide Charts' row in the menu: Enter, then F8, taken whole.
  GraceUiTestMenu menu = to_hotkeys(game, grace, window, "row:graceui.hotkeys/tide-charts/tide-table/key");
  poll_holder(table, tide.answer.consumer, sizeof(GraceUiEvent));
  while (tide_wake != nullptr && WaitForSingleObject(tide_wake, 0) == WAIT_OBJECT_0) {
  }
  const std::string on_row = menu.focused;
  press(window, VK_RETURN, 0x1C);
  menu = menu_after(game, grace, menu.lists);
  const bool asks_for_key = grace.menu_shows("Press the key to use");
  press(window, VK_F8, 0x42);
  menu = menu_after(game, grace, menu.lists);
  const Json first = own_topic(game, grace, "graceui.hotkeys", [](const Json& b) {
    return hotkey_cell(b, "tide-charts/tide-table", "key") == "F8";
  });
  const bool woken = tide_wake != nullptr && WaitForSingleObject(tide_wake, 0) == WAIT_OBJECT_0;
  if (tide_wake != nullptr) {
    CloseHandle(tide_wake);
  }
  GraceUiStatus after_status = GRACEUI_FAULT;
  const GraceUiHotkeyBinding after = binding_of(table, tide.answer.consumer, tide_id, after_status);
  const std::vector<std::uint32_t> told = changes_of(table, tide.answer.consumer);
  check(on_row == "row:graceui.hotkeys/tide-charts/tide-table/key" && asks_for_key &&
            hotkey_cell(first, "tide-charts/tide-table", "key") == "F8" && after.key == VK_F8 &&
            std::string(after.key_text) == "F8" && told == std::vector<std::uint32_t>{tide_id} && menu.open == 1 &&
            woken,
        "bindings: a key captured in the menu",
        "focus on %s; the modal %s; the page's row: %s; describe_hotkey: \"%s\" (vk %u); told: %zu change(s), its "
        "wait handle %s; the menu %s",
        on_row.c_str(), asks_for_key ? "asked for a key" : "DID NOT ASK", hotkey_cell(first, "tide-charts/tide-table", "key").c_str(),
        after.key_text, after.key, told.size(), woken ? "set" : "NOT SET", menu.open != 0 ? "still open" : "CLOSED");

  // 2. F7, Quiet Camp's: asked first, Enter moves it; Quiet Camp's hotkey is left with no key and told so.
  press(window, VK_RETURN, 0x1C);
  menu = menu_after(game, grace, menu.lists);
  press(window, VK_F7, 0x41);
  menu = menu_after(game, grace, menu.lists);
  const bool asked = grace.menu_shows("F7 is Quiet Camp's Pitch the tent. Use it here, and leave that one with no key?");
  const Json unmoved = own_topic(game, grace, "graceui.hotkeys", [](const Json&) { return true; });
  press(window, VK_RETURN, 0x1C);
  menu = menu_after(game, grace, menu.lists);
  const Json moved = own_topic(game, grace, "graceui.hotkeys", [](const Json& b) {
    return hotkey_cell(b, "quiet-camp/pitch-tent", "key") == "No key";
  });
  const std::vector<std::uint32_t> camp_told = changes_of(table, camp.answer.consumer);
  GraceUiStatus camp_status_now = GRACEUI_FAULT;
  const GraceUiHotkeyBinding camp_now = binding_of(table, camp.answer.consumer, camp_id, camp_status_now);
  check(asked && hotkey_cell(unmoved, "quiet-camp/pitch-tent", "key") == "F7" &&
            hotkey_cell(moved, "tide-charts/tide-table", "key") == "F7" &&
            hotkey_cell(moved, "quiet-camp/pitch-tent", "key") == "No key" &&
            camp_told == std::vector<std::uint32_t>{camp_id} && camp_now.key == 0 && camp_now.bound == 0 &&
            changes_of(table, older.answer.consumer).empty(),
        "bindings: a taken key asked about, then moved",
        "asked %s; before Enter Quiet Camp kept %s; after: Tide Charts %s, Quiet Camp %s (told %zu, key %u); the older "
        "mod told nothing",
        asked ? "yes" : "NO", hotkey_cell(unmoved, "quiet-camp/pitch-tent", "key").c_str(),
        hotkey_cell(moved, "tide-charts/tide-table", "key").c_str(),
        hotkey_cell(moved, "quiet-camp/pitch-tent", "key").c_str(), camp_told.size(), camp_now.key);

  // 3. The menu's key moved to F6 on its row: F6 then closes the menu, and F5 opens nothing. A banner of a mod's that
  // names the key names the one it is now, with nothing posted again (ABI 1.21, D393).
  const bool names_key = table->has_cap(GRACEUI_CAP_NOTICE_KEYS, std::strlen(GRACEUI_CAP_NOTICE_KEYS)) != 0;
  const GraceUiStatus banner_status = post(table, tide.answer.consumer, "Press {menu_key} for the tides.",
                                           GRACEUI_TONE_NORMAL, 7);
  const auto banner = [&]() -> std::string {
    for (const GraceUiTestNotice& notice : grace.notices()) {
      if (notice.owner != 0 && notice.key == 7) {
        return notice.text;
      }
    }
    return "none";
  };
  const std::string banner_f5 = banner();
  menu = to_hotkeys(game, grace, window, "setting:hotkeys.menu");
  press(window, VK_RETURN, 0x1C);
  menu = menu_after(game, grace, menu.lists);
  press(window, VK_F6, 0x40);
  menu = menu_after(game, grace, menu.lists);
  std::string menu_key;
  for (int i = 0; i < 100 && menu_key != "\"F6\""; ++i) {
    menu_key = grace.setting("hotkeys.menu");
    frames(game, 1);
    Sleep(20);
  }
  frames(game, 10);
  press(window, VK_F6, 0x40);
  for (int i = 0; i < 100 && grace.menu().open != 0; ++i) {
    frames(game, 1);
    Sleep(20);
  }
  const bool closed_by_f6 = grace.menu().open == 0;
  press(window, VK_F5, kScanF5);
  frames(game, 20);
  Sleep(200);
  const bool f5_opens = grace.menu().open != 0;
  check(menu_key == "\"F6\"" && closed_by_f6 && !f5_opens && grace.logged("the menu's key is F6"),
        "bindings: the menu's key moved", "hotkeys.menu %s; F6 %s the menu; F5 then %s it", menu_key.c_str(),
        closed_by_f6 ? "closed" : "DID NOT CLOSE", f5_opens ? "OPENED" : "did not open");
  const std::string banner_f6 = banner();
  GraceUiNotice no_banner{};
  no_banner.size = sizeof no_banner;
  no_banner.key = 7;
  const GraceUiStatus banner_gone = table->notice(tide.answer.consumer, &no_banner);
  check(names_key && banner_status == GRACEUI_OK && banner_f5 == "Press F5 for the tides." &&
            banner_f6 == "Press F6 for the tides." && banner_gone == GRACEUI_OK && banner() == "none",
        "bindings: a mod's notice names the menu's key",
        "has_cap %s; posted %s; at first \"%s\", then \"%s\"; withdrawn %s", names_key ? "yes" : "NO",
        status_name(banner_status), banner_f5.c_str(), banner_f6.c_str(), status_name(banner_gone));

  // 4. Kept for the next session: ids and key names only.
  const Json file = wait_for_bindings(game, dll, true);
  const Json bindings = file.is_object() ? file.value("hotkey_bindings", Json()) : Json();
  const Json want = Json::array({Json::object({{"mod", "tide-charts"}, {"action", "tide-table"}, {"key", "F7"}, {"chord", 0}}),
                                 Json::object({{"mod", "quiet-camp"}, {"action", "pitch-tent"}, {"key", ""}, {"chord", 0}})});
  bool same = bindings.is_array() && bindings.size() == 2;
  for (const Json& one : want) {
    same = same && std::find(bindings.begin(), bindings.end(), one) != bindings.end();
  }
  check(same && file.value("values", Json()).value("hotkeys.menu", Json()) == "F6", "bindings: kept for the next session",
        "the file: %s", file.is_discarded() ? "NO FILE" : file.dump().c_str());
}

void run_bindings_read(const std::wstring& dll) {
  using grace::protocol::Json;
  g_keep_settings = true;  // what bindings-write kept (D208)
  Game game(false, 1920, 1080);
  const HWND window = game.window();
  cursor_into(window);
  GraceUi grace;
  if (!grace.load(dll)) {
    fatal("graceui.dll did not load, or lacks the test exports");
  }
  const GraceUiApi1* table = grace.table();
  if (table == nullptr) {
    fatal("no table");
  }
  // Tide Charts connects before GraceUI's thread has read its settings: its default F9 first, the kept F7 once read.
  const Connected tide = connect(table, request_for("tide-charts", GRACEUI_VERSION_PACK(0, 2, 16), "Tide Charts", "hotkeys hotkey-bindings"));
  std::uint32_t tide_id = 0, camp_id = 0;
  const GraceUiStatus tide_first = hotkey_of(table, tide.answer.consumer, "tide-table", "Show the tide table", VK_F9, tide_id);
  start_host(game, grace);
  until_atlas(game, grace);
  for (int i = 0; i < 150 && !grace.logged("2 hotkey bindings kept"); ++i) {
    frames(game, 1);
    Sleep(20);
  }
  // Quiet Camp connects after: its kept "no key" at once, over its default F7.
  const Connected camp = connect(table, request_for("quiet-camp", GRACEUI_VERSION_PACK(0, 2, 16), "Quiet Camp", "hotkeys hotkey-bindings"));
  const GraceUiStatus camp_second = hotkey_of(table, camp.answer.consumer, "pitch-tent", "Pitch the tent", VK_F7, camp_id);
  GraceUiStatus a = GRACEUI_FAULT, b = GRACEUI_FAULT;
  const GraceUiHotkeyBinding tide_now = binding_of(table, tide.answer.consumer, tide_id, a);
  const GraceUiHotkeyBinding camp_now = binding_of(table, camp.answer.consumer, camp_id, b);
  const std::vector<std::uint32_t> tide_told = changes_of(table, tide.answer.consumer);
  for (int i = 0; i < 30; ++i) {
    frames(game, 1);
    Sleep(20);
  }
  press(window, VK_F5, kScanF5);
  frames(game, 20);
  Sleep(200);
  const bool f5_opens = grace.menu().open != 0;
  press(window, VK_F6, 0x40);
  GraceUiTestMenu menu = menu_after(game, grace, 0);
  check(tide_first == GRACEUI_OK && camp_second == GRACEUI_UNBOUND && tide_now.key == VK_F7 &&
            std::string(tide_now.key_text) == "F7" &&
            (tide_told.empty() || tide_told == std::vector<std::uint32_t>{tide_id}) &&
            camp_now.key == 0 && !f5_opens && menu.open == 1 && grace.logged("2 hotkey bindings kept"),
        "bindings: the next session keeps them",
        "Tide Charts, registered as GraceUI started, %s and now \"%s\" (told %zu: 1 if its thread read the settings "
        "after, 0 if before); Quiet Camp, after, %s, "
        "its key %u; F5 %s; F6 %s",
        status_name(tide_first), tide_now.key_text, tide_told.size(), status_name(camp_second), camp_now.key,
        f5_opens ? "OPENED the menu" : "opened nothing", menu.open != 0 ? "opened the menu" : "DID NOT OPEN IT");

  // With F6 the menu's key, a mod's holder: F6's first press says "‹Mod› has the controls. Press F6 again", naming the
  // key the player chose, not F5's default; the second ends the holder (0.2.73).
  press(window, VK_F6, 0x40);
  menu = menu_after(game, grace, menu.lists);
  const bool menu_closed = grace.menu().open == 0;
  const bool held = take(grace, game, 1, kPanelKind);
  press(window, VK_F6, 0x40);
  frames(game, 2);
  std::string controls;
  for (const GraceUiTestNotice& notice : grace.notices()) {
    if (notice.owner == 0 && std::strstr(notice.text, "has the controls") != nullptr) {
      controls = notice.text;
    }
  }
  press(window, VK_F6, 0x40);
  frames(game, 2);
  const GraceUiTestInput exited = grace.input();
  check(menu_closed && held && controls.find(" has the controls. Press F6 again to take them back.") != std::string::npos &&
            exited.holder_owner == 0 && exited.last_close_reason == GRACEUI_TEST_CLOSED_PLAYER,
        "bindings: the controls notice names the menu's key",
        "the menu %s; a holder %s; F6's first press shows \"%s\"; the second %s",
        menu_closed ? "closed" : "STILL OPEN", held ? "granted" : "NOT GRANTED", controls.c_str(),
        exited.holder_owner == 0 ? "ended it" : "DID NOT END IT");

  // Reset every hotkey, from the page's action and its second press: the mods' defaults where free, nothing kept.
  menu = to_hotkeys(game, grace, window, "action:reset-all", VK_F6, 0x40);
  press(window, VK_RETURN, 0x1C);
  menu = menu_after(game, grace, menu.lists);
  press(window, VK_RETURN, 0x1C);
  menu = menu_after(game, grace, menu.lists);
  const Json reset = own_topic(game, grace, "graceui.hotkeys", [](const Json& body) {
    return hotkey_cell(body, "tide-charts/tide-table", "key") == "F9";
  });
  const Json file = wait_for_bindings(game, dll, false);
  check(hotkey_cell(reset, "tide-charts/tide-table", "key") == "F9" &&
            hotkey_cell(reset, "quiet-camp/pitch-tent", "key") == "F7" &&
            hotkey_cell(reset, "quiet-camp/pitch-tent", "state") == "Bound" && file.is_object() &&
            !file.contains("hotkey_bindings"),
        "bindings: every hotkey reset", "Tide Charts %s, Quiet Camp %s (%s); the file: %s",
        hotkey_cell(reset, "tide-charts/tide-table", "key").c_str(), hotkey_cell(reset, "quiet-camp/pitch-tent", "key").c_str(),
        hotkey_cell(reset, "quiet-camp/pitch-tent", "state").c_str(), file.is_discarded() ? "NO FILE" : file.dump().c_str());
}

// A file beside the settings in GraceUI's user folder, whole, or empty if there is none.
std::string user_file_of(const std::wstring& dll, const wchar_t* name) {
  std::wstring path = settings_file_of(dll);
  path = path.substr(0, path.find_last_of(L"\\") + 1) + name;
  std::string out;
  const HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                  nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (file != INVALID_HANDLE_VALUE) {
    char buffer[4096];
    DWORD got = 0;
    while (ReadFile(file, buffer, sizeof buffer, &got, nullptr) && got > 0) {
      out.append(buffer, got);
    }
    CloseHandle(file);
  }
  return out;
}

void run_bindings(const std::wstring& dll) {
  DeleteFileW(settings_file_of(dll).c_str());
  for (const wchar_t* child : {L"bindings-write", L"bindings-read"}) {
    std::fflush(stdout);
    const int status = run_child(dll, child);
    char name[64];
    std::snprintf(name, sizeof name, "%ls scenario", child);
    check(status == 0, name, "its process ended with %d", status);
  }
  DeleteFileW(settings_file_of(dll).c_str());

  // GraceUI's log file (D84, D282): the read session's in user\graceui.log, the write session's moved aside to
  // graceui-previous.log; every line GraceUI's own, and none naming a drive, a share or a home folder (PV3).
  const std::string now = user_file_of(dll, L"graceui.log");
  const std::string before = user_file_of(dll, L"graceui-previous.log");
  const auto lines_ok = [](const std::string& text, std::size_t& count) {
    count = 0;
    for (std::size_t at = 0; at < text.size();) {
      const std::size_t end = text.find('\n', at);
      const std::string line = text.substr(at, end == std::string::npos ? std::string::npos : end - at);
      at = end == std::string::npos ? text.size() : end + 1;
      // When it was written first, "[2026-12-25 19:46:37.174] " (D457, D465).
      if (line.size() < 26 || line[0] != '[' || line[5] != '-' || line[8] != '-' || line[11] != ' ' || line[14] != ':' ||
          line[17] != ':' || line[20] != '.' || line[24] != ']' || line.rfind("GraceUI: ", 26) != 26 ||
          line.find(":\\") != std::string::npos ||
          line.find("\\\\") != std::string::npos || line.find("/home/") != std::string::npos) {
        return false;
      }
      ++count;
    }
    return count > 0;
  };
  std::size_t now_lines = 0;
  std::size_t before_lines = 0;
  const bool now_ok = lines_ok(now, now_lines);
  const bool before_ok = lines_ok(before, before_lines);
  // The read session's lines end graceui.log; the write session's are kept, in graceui-previous.log, or before the
  // read session's in graceui.log where the previous file could not be replaced (in the full run, the harness's own
  // GraceUI holds it open, and Wine replaces no file another process holds). The write session alone captured F8; the
  // read session alone reset every hotkey.
  const std::size_t last_start = now.rfind(" starting (ABI ");  // GraceUI's first line of a session
  const std::size_t line_start = last_start == std::string::npos ? std::string::npos : now.rfind('\n', last_start);
  const std::size_t read_from = line_start == std::string::npos ? 0 : line_start + 1;
  const std::string read_part = now.substr(read_from);
  const std::string earlier = before + now.substr(0, read_from);
  const bool read_last = read_part.find("2 hotkey bindings kept") != std::string::npos &&
                         read_part.find("every hotkey is back") != std::string::npos &&
                         read_part.find("hotkey tide-table: key F8") == std::string::npos;
  const bool write_kept = earlier.find("hotkey tide-table: key F8") != std::string::npos;
  const bool appended = read_from > 0;
  check(now_ok && before_ok && read_last && write_kept, "bindings: GraceUI's log file",
        "user\\graceui.log: %zu line(s), %s, %s%s; graceui-previous.log: %zu line(s), %s; the write session's lines %s",
        now_lines, now_ok ? "each GraceUI's own and naming no place" : "NOT ALL GRACEUI'S OWN OR ONE NAMES A PLACE",
        read_last ? "ending with the read session's" : "NOT ENDING WITH THE READ SESSION'S",
        appended ? " (after earlier sessions': the previous file was held)" : "", before_lines,
        before_ok ? "each GraceUI's own and naming no place" : "NOT ALL GRACEUI'S OWN OR ONE NAMES A PLACE",
        write_kept ? "kept" : "LOST");
}

// ---- Beside a mod that stands in D3D12CreateDevice (G50, D457; the owner's crash beside ERSS): GraceUI makes no device
// of its own, before the game's or after, and takes its hooks from the swap chain the game makes. `late`: the game made
// its swap chain before GraceUI started, so GraceUI waits, the game untouched, until it makes another. With
// `second_queue` another direct queue executes each frame, as a frame generator's does, and GraceUI still draws on the
// one the swap chain was made with.
void run_beside_mod(const std::wstring& dll, bool late, bool second_queue) {
  std::unique_ptr<Game> game;
  if (late) {
    game = std::make_unique<Game>(false);
  } else {
    game = std::make_unique<Game>(Game::WindowFirst{});
  }
  if (!lay_device_layer()) {
    fatal("no jump could be laid over D3D12CreateDevice");
  }
  GraceUi grace;
  if (!grace.load(dll)) {
    fatal("graceui.dll did not load, or lacks the test exports");
  }
  const GraceUiApi1* table = grace.table();
  if (table == nullptr) {
    grace.print_log();
    fatal("GraceUI_RequestApi(1) answered null: no table");
  }
  for (int i = 0; i < 1500 && grace.init_step() != 8; ++i) {
    pump_messages();
    Sleep(20);
  }
  // While it waits: a second and more of the game's own time, with frames of its own where it has a swap chain.
  Frame frame;
  std::string why;
  for (int i = 0; i < 60; ++i) {
    if (late) {
      frame = game->frame_and_read(kUntouched, PresentWith::present);
    } else {
      pump_messages();
    }
    Sleep(20);
  }
  GraceUiTestState state = grace.state();
  check(grace.init_step() == 8 && state.host == GRACEUI_TEST_HOST_STARTED && state.hooks_installed == 0 &&
            g_device_layer.calls == 0 && grace.times_logged("another mod stands in D3D12CreateDevice") == 1 &&
            grace.times_logged("D3D12CreateDevice is d3d12.dll+0x") == 1 &&
            grace.times_logged("1 jump, to grace-harness.exe+0x") >= 1,
        "beside a mod: waiting",
        "init step %u, host %u, %u hooks listed, %d calls of D3D12CreateDevice; the log names the mod in it", grace.init_step(),
        state.host, state.hooks_installed, g_device_layer.calls.load());
  if (late) {
    const bool as_it_was = untouched(frame, kUntouched, why);
    check(as_it_was && state.presents == 0, "beside a mod: the game untouched",
          "%s; %llu Present calls seen", why.c_str(), static_cast<unsigned long long>(state.presents));
    game->destroy_swap_chain();
    game->create_swap_chain();
  } else {
    game->start_graphics(second_queue);
  }
  const int games_calls = g_device_layer.calls;
  start_host(*game, grace);
  std::string hooks_why;
  const bool hooked = hooks_as_expected(grace, 0, hooks_why);
  check(hooked && grace.input().factory_hooks == 2 && grace.times_logged("a swap chain was made: 640 x 360, 2 buffers") == 1,
        "beside a mod: hooked", "from the game's own swap chain: %s", hooks_why.c_str());
  grace.set_panel(1);
  until_atlas(*game, grace);
  bool drawn = false;
  for (int i = 0; i < 60 && !drawn; ++i) {
    frame = game->frame_and_read(kPresent, PresentWith::present);
    drawn = panel_drawn(frame, kPresent, why);
  }
  state = grace.state();
  check(drawn && state.bound == 1 && state.queue_method == GRACEUI_TEST_QUEUE_MADE, "beside a mod: drawn",
        "present queue: %s; %s", method_name(state.queue_method), why.c_str());
  // A frame generator presents from a thread of its own.
  const std::uint64_t before = state.frames_drawn;
  std::thread([&] {
    for (int i = 0; i < 10; ++i) {
      game->frame(kPresent1, PresentWith::present);
    }
  }).join();
  frame = game->frame_and_read(kPresent1, PresentWith::present1);
  state = grace.state();
  drawn = panel_drawn(frame, kPresent1, why);
  check(drawn && state.frames_drawn - before == 11, "beside a mod: another thread's Present",
        "%llu of 11 frames drawn; %s", static_cast<unsigned long long>(state.frames_drawn - before), why.c_str());
  // The game's next swap chain, as a change of mode makes one.
  game->destroy_swap_chain();
  game->create_swap_chain();
  drawn = false;
  for (int i = 0; i < 60 && !drawn; ++i) {
    frame = game->frame_and_read(kResize, PresentWith::present);
    drawn = panel_drawn(frame, kResize, why);
  }
  state = grace.state();
  check(drawn && state.hook_install_runs == 1 && state.queue_method == GRACEUI_TEST_QUEUE_MADE,
        "beside a mod: the next swap chain", "%s; present queue: %s; %u install run", why.c_str(),
        method_name(state.queue_method), state.hook_install_runs);
  check(g_device_layer.strangers == 0 && g_device_layer.calls == games_calls && games_calls == (late ? 0 : 1),
        "beside a mod: no device of GraceUI's", "D3D12CreateDevice: %d calls, all the game's own (%d from another thread)",
        g_device_layer.calls.load(), g_device_layer.strangers.load());
  grace.print_log();
}

// ---- Beside a frame generator (D459, D460; the owner's runs beside ERSS): the game's device, queue and swap chain are
// a mod's stand-ins, and what is shown goes through a swap chain below them, on a queue of the generator's (layers.h).
// GraceUI draws on the one shown, on every frame the generator makes, with the device of that queue alone.
void run_beside_layers(const std::wstring& dll) {
  Game game(Game::WindowFirst{});
  lay_layers();
  GraceUi grace;
  if (!grace.load(dll)) {
    fatal("graceui.dll did not load, or lacks the test exports");
  }
  wait_beside(grace);
  const bool reached = !layers::own_factory || layers::factory_tells || layers::factory_adapters;  // DXGI's own two
  const char* const found = !reached                ? "DXGI's own functions that make a swap chain were not found"
                            : !layers::own_factory  ? "make a swap chain: from dxgi.dll's file"
                            : layers::factory_tells ? "make a swap chain: the factory under it"
                                                    : "make a swap chain: its adapters' factory";
  check(grace.init_step() == 8 && g_device_layer.calls == 0 && grace.times_logged(found) == 1, "layers: waiting",
        "init step %u, %d calls of D3D12CreateDevice; the log has \"%s\"", grace.init_step(), g_device_layer.calls.load(),
        found);
  game.start_graphics(false);
  const int games_calls = g_device_layer.calls;
  start_host(game, grace);
  std::string why;
  const bool hooked = hooks_as_expected(grace, 0, why);
  const int own = grace.times_logged("; DXGI's own");
  const int before_own = grace.times_logged("; a stand-in before DXGI's own");
  // The mod wrote over one of DXGI's two entries, or has both of its own.
  const std::uint32_t factory_hooks = !reached ? 2 : layers::own_factory ? 4 : 3;
  const char* const present =
      layers::overlay ? "IDXGISwapChain::Present is grace-harness.exe+0x" : "IDXGISwapChain::Present is dxgi.dll+0x";
  check(hooked && grace.input().factory_hooks == factory_hooks && (reached ? own : before_own) >= 1 &&
            grace.times_logged(present) == 1,
        "layers: hooked", "on the swap chain shown, %u of the factory's; %s", grace.input().factory_hooks, why.c_str());
  grace.set_panel(1);
  until_atlas(game, grace);
  Frame frame;
  bool drawn = false;
  for (int i = 0; i < 60 && !drawn; ++i) {
    frame = game.frame_and_read(kPresent, PresentWith::present);
    drawn = panel_drawn(frame, kPresent, why);
  }
  GraceUiTestState state = grace.state();
  const std::uint32_t way = reached ? GRACEUI_TEST_QUEUE_MADE : GRACEUI_TEST_QUEUE_PRESENT;
  check(drawn && state.bound == 1 && state.queue_method == way, "layers: drawn on the swap chain shown",
        "present queue: %s; %s", method_name(state.queue_method), why.c_str());
  // It generates, and stops, as at a loading screen, over and over: the threads that present come and go.
  DWORD handles = 0;
  int shown = 0;
  int with_panel = 0;
  std::uint64_t frames_drawn = 0;
  for (int turn = 0; turn < 12; ++turn) {
    if (turn == 4) {
      GetProcessHandleCount(GetCurrentProcess(), &handles);
    }
    layers::generating = turn % 2 == 0;
    const int shown_before = layers::shown_frames;
    const std::uint64_t drawn_before = grace.state().frames_drawn;
    UINT last = 0;
    for (int i = 0; i < 5; ++i) {
      last = game.frame(kPresent1, i % 2 == 0 ? PresentWith::present : PresentWith::present1);
    }
    frames_drawn += grace.state().frames_drawn - drawn_before;
    shown += layers::shown_frames - shown_before;
    for (UINT back = 0; back < layers::kBurst; ++back) {
      with_panel += panel_drawn(game.read_back(last, back), kPresent1, why) ? 1 : 0;
    }
  }
  layers::generating = false;
  DWORD handles_after = 0;
  GetProcessHandleCount(GetCurrentProcess(), &handles_after);
  check(shown == 6 * 5 * static_cast<int>(layers::kBurst + 1) && frames_drawn == static_cast<std::uint64_t>(shown) &&
            with_panel == 12 * static_cast<int>(layers::kBurst),
        "layers: every frame shown", "%llu of %d frames drawn on, the generated ones too; the panel on %d of the %d read; %s",
        static_cast<unsigned long long>(frames_drawn), shown, with_panel, 12 * static_cast<int>(layers::kBurst),
        why.c_str());
  check(handles_after <= handles + 12, "layers: the presenting threads", "%lu handles, %lu after 20 more threads",
        static_cast<unsigned long>(handles), static_cast<unsigned long>(handles_after));
  // What the player does: the menu's key, the menu on the frame shown; the key again, and the frame bare.
  grace.set_panel(0);
  cursor_into(game.window());
  press(game.window(), VK_F5, kScanF5);
  const GraceUiTestMenu menu = menu_after(game, grace, 0);
  frame = game.frame_and_read(kPresent, PresentWith::present);
  const bool open = !untouched(frame, kPresent, why);
  press(game.window(), VK_F5, kScanF5);
  bool bare = false;
  for (int i = 0; i < 60 && !bare; ++i) {
    frame = game.frame_and_read(kPresent, PresentWith::present);
    bare = grace.menu().open == 0 && untouched(frame, kPresent, why);
  }
  check(menu.open == 1 && open && bare, "layers: F5", "the menu %s, %s on the frame shown; F5 again: %s",
        menu.open == 1 ? "opened" : "DID NOT OPEN", open ? "drawn" : "NOT DRAWN", bare ? "gone" : "STILL THERE");
  // The game's own changes: another size, then another swap chain, as a change of mode makes one.
  grace.set_panel(1);
  game.resize(800, 450);
  drawn = false;
  for (int i = 0; i < 60 && !drawn; ++i) {
    frame = game.frame_and_read(kResize, PresentWith::present);
    drawn = frame.width == 800 && panel_drawn(frame, kResize, why);
  }
  check(drawn, "layers: another size", "%u x %u: %s", frame.width, frame.height, why.c_str());
  game.destroy_swap_chain();
  game.create_swap_chain();
  drawn = false;
  for (int i = 0; i < 60 && !drawn; ++i) {
    frame = game.frame_and_read(kPresent, PresentWith::present);
    drawn = panel_drawn(frame, kPresent, why);
  }
  state = grace.state();
  check(drawn && state.hook_install_runs == 1 && state.queue_method == way && layers::let_go == 2,
        "layers: the next swap chain", "%s; present queue: %s; %u install run; %d swap chains let go at once", why.c_str(),
        method_name(state.queue_method), state.hook_install_runs, layers::let_go.load());
  // The device the next one's buffers name is the same, by the runtime's own name for it and no longer by the mod's.
  layers::leave_buffers();
  game.destroy_swap_chain();
  game.create_swap_chain();
  drawn = false;
  for (int i = 0; i < 60 && !drawn; ++i) {
    frame = game.frame_and_read(kPresent, PresentWith::present);
    drawn = panel_drawn(frame, kPresent, why);
  }
  state = grace.state();
  check(drawn && state.render_off == 0 && state.bound == 1, "layers: the same device by another name",
        "%s; the render path %s", why.c_str(), state.render_off == 0 ? "on" : "OFF");
  check(g_device_layer.strangers == 0 && g_device_layer.calls == games_calls && games_calls == 1 &&
            layers::made_by_other == 0 && grace.times_logged("the present queue is ") == 1,
        "layers: one layer's objects",
        "D3D12CreateDevice: %d call, the game's own; %d objects made by the device the buffers name",
        g_device_layer.calls.load(), layers::made_by_other.load());
  grace.print_log();
}

// The same mod, which hides DXGI's own from GraceUI altogether: GraceUI hooks nothing on the game's stand-in, where a menu
// would open unseen and hold the player's input, draws nothing, and says so.
void run_beside_hidden(const std::wstring& dll) {
  Game game(Game::WindowFirst{});
  lay_layers();
  GraceUi grace;
  if (!grace.load(dll)) {
    fatal("graceui.dll did not load, or lacks the test exports");
  }
  wait_beside(grace);
  game.start_graphics(false);
  grace.set_panel(1);
  Frame frame;
  std::string why;
  bool bare = true;
  const ULONGLONG until = GetTickCount64() + 3000;
  for (int i = 0; GetTickCount64() < until; ++i) {
    if (i == 60) {
      cursor_into(game.window());
      press(game.window(), VK_F5, kScanF5);
    }
    layers::generating = i / 30 % 2 == 1;
    frame = game.frame_and_read(kPresent, PresentWith::present);
    bare = bare && untouched(frame, kPresent, why);
  }
  const GraceUiTestState state = grace.state();
  check(bare && state.hooks_installed == 0 && state.presents == 0 && state.frames_drawn == 0 && grace.menu().open == 0 &&
            layers::made_by_other == 0 && g_device_layer.calls == 1,
        "hidden: the game untouched", "%s; %u hooks listed, %llu frames drawn, the menu %s after F5", why.c_str(),
        state.hooks_installed, static_cast<unsigned long long>(state.frames_drawn),
        grace.menu().open != 0 ? "OPEN" : "closed");
  check(grace.times_logged("; another mod's") >= 1 && grace.times_logged("; DXGI's own") == 0 &&
            grace.times_logged("none of DXGI's own was seen under it: GraceUI shows nothing in game") == 1,
        "hidden: said in the log", "once, after 2 s");
  const std::string told = compatibility_says(game, grace, "The menu in the game", "fail: Another mod shows");
  check(told.rfind("fail: Another mod shows the game's picture", 0) == 0, "hidden: said on GraceUI's Compatibility page",
        "%s", told.c_str());
  grace.print_log();
}

// ---- A wait handle for each mod's events (D212, ABI 1.5): set once when asked for, then whenever something is kept for
// the mod's poll, timed by a thread that waits on it while this one plays the game's part.
void run_wake(const std::wstring& dll) {
  Game game(false, 1280, 720);
  const HWND window = game.window();
  cursor_into(window);
  pump_messages();
  GraceUi grace;
  if (!grace.load(dll)) {
    fatal("graceui.dll did not load, or lacks the test exports");
  }
  const GraceUiApi1* table = grace.table();
  if (table == nullptr) {
    fatal("no table");
  }
  const Connected connected = connect(table, request_for("wake-mod", GRACEUI_VERSION_PACK(0, 2, 17), "Wake mod",
                                                         "hotkeys input holder-events display wake panels textures"));
  HarnessMod mod{table, connected.answer.consumer, 0};
  const std::uint32_t white_pixels[16] = {0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu,
                                          0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu,
                                          0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu};
  std::uint64_t field = 0;
  const bool made = mod.texture(4, 4, white_pixels, mod.white) == GRACEUI_OK &&
                    mod.panel(GRACEUI_LAYER_MODAL, GRACEUI_ANCHOR_TOP_LEFT, 200, 100, 300, 120, GRACEUI_PANEL_TAKES_INPUT,
                              field) == GRACEUI_OK;
  mod.quad(field, 300, 120, Colour{40, 60, 90});
  table->show_panel(mod.me, field);
  std::uint32_t f9 = 0;
  const GraceUiStatus hotkey = hotkey_of(table, mod.me, "wake-key", "Wake key", VK_F9, f9);
  const bool covers = GRACEUI_API1_COVERS(table, wake_event);
  const GraceUiStatus refused = covers ? table->wake_event(mod.me, nullptr) : GRACEUI_NOT_YET;
  void* handle = nullptr;
  const GraceUiStatus got = covers ? table->wake_event(mod.me, &handle) : GRACEUI_NOT_YET;
  const bool set_at_ask = handle != nullptr && WaitForSingleObject(handle, 0) == WAIT_OBJECT_0;
  const bool then_unset = handle != nullptr && WaitForSingleObject(handle, 0) == WAIT_TIMEOUT;  // auto-reset
  const bool cap = table->has_cap(GRACEUI_CAP_WAKE, std::strlen(GRACEUI_CAP_WAKE)) != 0;
  check(made && hotkey == GRACEUI_OK && covers && cap && refused == GRACEUI_REFUSED && got == GRACEUI_OK && set_at_ask &&
            then_unset && table->abi_minor >= 5u,
        "wake: the handle", "has_cap(\"%s\") %s, minor %u; a null place %s; asked %s, set once at once %s, then unset %s",
        GRACEUI_CAP_WAKE, cap ? "yes" : "NO", table->abi_minor, status_name(refused), status_name(got),
        set_at_ask ? "yes" : "NO", then_unset ? "yes" : "NO");
  if (handle == nullptr) {
    return;
  }
  start_host(game, grace);
  until_atlas(game, grace);
  frames(game, 30);

  // How long after `act` the waiting thread woke, in ms; -1 if it did not within 2 s. What waited before is taken first.
  const auto timed = [&](const std::function<void()>& act) {
    poll_holder(table, mod.me, sizeof(GraceUiEvent));
    while (WaitForSingleObject(handle, 0) == WAIT_OBJECT_0) {
    }
    std::atomic<std::int64_t> woke{0};
    std::thread waiter([&] {
      if (WaitForSingleObject(handle, 2000) == WAIT_OBJECT_0) {
        woke.store(std::chrono::steady_clock::now().time_since_epoch().count());
      }
    });
    const auto start = std::chrono::steady_clock::now();
    act();
    for (int i = 0; i < 200 && woke.load() == 0; ++i) {
      pump_messages();
      game.frame(kInputColour, PresentWith::present);
      Sleep(5);
    }
    waiter.join();
    const std::int64_t at = woke.load();
    if (at == 0) {
      return -1.0;
    }
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::duration(at) - start.time_since_epoch())
        .count();
  };
  const auto kinds = [&] {
    std::vector<std::uint32_t> out;
    for (const GraceUiEvent& e : poll_holder(table, mod.me, sizeof(GraceUiEvent))) {
      out.push_back(e.kind);
    }
    return out;
  };
  const auto has = [](const std::vector<std::uint32_t>& got_kinds, std::uint32_t kind) {
    return std::find(got_kinds.begin(), got_kinds.end(), kind) != got_kinds.end();
  };

  // 1. A hotkey's press.
  const double pressed_ms = timed([&] {
    post_key(window, VK_F9, 0x43, true, false);
    post_key(window, VK_F9, 0x43, false, false);
  });
  const std::vector<std::uint32_t> after_press = kinds();
  // 2. A holder's event, with the mod holding input.
  GraceUiStatus request_status = GRACEUI_FAULT;
  const bool holds = mod.request(field, GRACEUI_HOLDER_MODAL, request_status, GRACEUI_WANT_KEYBOARD | GRACEUI_WANT_MOUSE,
                                 GRACEUI_INPUT_EVENTS).answer == GRACEUI_INPUT_GRANTED;
  frames(game, 2);
  const double typed_ms = timed([&] {
    post_key(window, VK_LEFT, 0x4B, true, false);
    post_key(window, VK_LEFT, 0x4B, false, false);
  });
  const std::vector<std::uint32_t> after_typing = kinds();
  table->release_input(mod.me);
  frames(game, 3);
  // 3. The display.
  const double resized_ms = timed([&] { game.resize(1600, 900); });
  const std::vector<std::uint32_t> after_resize = kinds();
  // 4. Nothing: nothing wakes it.
  poll_holder(table, mod.me, sizeof(GraceUiEvent));
  while (WaitForSingleObject(handle, 0) == WAIT_OBJECT_0) {
  }
  for (int i = 0; i < 30; ++i) {
    pump_messages();
    game.frame(kInputColour, PresentWith::present);
    Sleep(10);
  }
  const bool quiet = WaitForSingleObject(handle, 0) == WAIT_TIMEOUT;
  check(pressed_ms >= 0 && pressed_ms < 50 && has(after_press, GRACEUI_EVENT_HOTKEY) && holds && typed_ms >= 0 &&
            typed_ms < 50 && has(after_typing, GRACEUI_EVENT_KEY) && resized_ms >= 0 &&
            has(after_resize, GRACEUI_EVENT_DISPLAY) && quiet,
        "wake: set for what the mod's poll has",
        "a hotkey's press woke the waiting thread in %.1f ms (polled: hotkey %s); a holder's key in %.1f ms (key "
        "%s); a resize in %.1f ms (display %s); with nothing to poll, it stayed unset %s",
        pressed_ms, has(after_press, GRACEUI_EVENT_HOTKEY) ? "yes" : "NO", typed_ms,
        has(after_typing, GRACEUI_EVENT_KEY) ? "yes" : "NO", resized_ms,
        has(after_resize, GRACEUI_EVENT_DISPLAY) ? "yes" : "NO", quiet ? "yes" : "NO");
  CloseHandle(handle);  // the mod's own; GraceUI keeps its event
}

// ---- ABI 1.8 (D259): a panel drawn in each frame by its mod's on_present callback, on the present thread.

enum class PresentMode : int { draw, keep, alternate, too_many, bad_clip, call_slot, slow, throws, linger };

// What a harness mod's callback draws and has seen, read by the harness's own thread between frames.
struct PresentProbe {
  const GraceUiApi1* table = nullptr;
  GraceUiConsumer me = 0;
  std::uint64_t white = 0;
  std::atomic<int> mode{static_cast<int>(PresentMode::draw)};
  std::atomic<std::uint32_t> colour{0};
  std::atomic<std::uint64_t> calls{0};
  std::atomic<std::uint64_t> last_frame{0};
  std::atomic<bool> ordered{true};       // each call's frame number above the one before
  std::atomic<std::uint32_t> frame_size{0};
  std::atomic<std::uint64_t> panel{0};
  std::atomic<float> x{0.0f};
  std::atomic<float> y{0.0f};
  std::atomic<float> width{0.0f};
  std::atomic<float> delta{0.0f};
  std::atomic<std::int64_t> time_us{0};
  std::atomic<bool> time_rose{true};
  std::atomic<std::uint32_t> flags{0};
  std::atomic<float> spent_us{-1.0f};
  std::atomic<float> spent_max{0.0f};
  std::atomic<std::uint32_t> slot_status{0xFFFFFFFFu};
  std::atomic<bool> inside{false};
  std::atomic<bool> returned{false};     // disconnect has returned (linger)
  std::atomic<bool> overlapped{false};   // ... while this callback was still running
  // The list's arrays: the callback's own, holding until it returns.
  GraceUiDrawVert vertices[4] = {};
  std::uint16_t indices[6] = {0, 1, 2, 0, 2, 3};
  GraceUiDrawCommand command{};
};

std::uint32_t present_probe(void* user, const GraceUiPresentFrame* frame, GraceUiDrawList* list) {
  PresentProbe& probe = *static_cast<PresentProbe*>(user);
  probe.calls.fetch_add(1);
  if (frame->frame <= probe.last_frame.load()) {
    probe.ordered.store(false);
  }
  probe.last_frame.store(frame->frame);
  if (frame->time_us < probe.time_us.load()) {
    probe.time_rose.store(false);
  }
  probe.time_us.store(frame->time_us);
  probe.frame_size.store(frame->size);
  probe.panel.store(frame->panel);
  probe.x.store(frame->x);
  probe.y.store(frame->y);
  probe.width.store(frame->width);
  probe.delta.store(frame->delta_seconds);
  probe.flags.store(frame->flags);
  probe.spent_us.store(frame->spent_us);
  if (frame->spent_us > probe.spent_max.load()) {
    probe.spent_max.store(frame->spent_us);
  }
  const PresentMode mode = static_cast<PresentMode>(probe.mode.load());
  switch (mode) {
    case PresentMode::keep: return GRACEUI_PRESENT_KEEP;
    case PresentMode::call_slot:
      probe.slot_status.store(probe.table->hide_panel(probe.me, frame->panel));  // refused from inside
      return GRACEUI_PRESENT_KEEP;
    case PresentMode::slow: {
      LARGE_INTEGER frequency{};
      LARGE_INTEGER start{};
      LARGE_INTEGER now{};
      QueryPerformanceFrequency(&frequency);
      QueryPerformanceCounter(&start);
      do {
        QueryPerformanceCounter(&now);
      } while ((now.QuadPart - start.QuadPart) * 1000000 / frequency.QuadPart < 1200);  // over 0.5 ms (EST budget)
      return GRACEUI_PRESENT_KEEP;
    }
    case PresentMode::throws: throw std::runtime_error("a harness callback's exception");
    case PresentMode::linger:
      probe.inside.store(true);
      Sleep(80);
      if (probe.returned.load()) {
        probe.overlapped.store(true);
      }
      probe.inside.store(false);
      return GRACEUI_PRESENT_KEEP;
    default: break;
  }
  const float w = frame->width;
  const float h = frame->height;
  std::uint32_t c = probe.colour.load();
  if (mode == PresentMode::alternate) {
    c = (frame->frame % 2) == 0 ? packed(Colour{200, 40, 40}) : packed(Colour{40, 200, 40});
  }
  probe.vertices[0] = {0.0f, 0.0f, 0.5f, 0.5f, c};
  probe.vertices[1] = {w, 0.0f, 0.5f, 0.5f, c};
  probe.vertices[2] = {w, h, 0.5f, 0.5f, c};
  probe.vertices[3] = {0.0f, h, 0.5f, 0.5f, c};
  probe.command = GraceUiDrawCommand{};
  probe.command.clip_x1 = mode == PresentMode::bad_clip ? w + 50.0f : w;  // outside the panel: refused
  probe.command.clip_y1 = h;
  probe.command.texture = probe.white;
  probe.command.vertex_count = 4;
  probe.command.index_count = 6;
  list->vertex_count = mode == PresentMode::too_many ? 5 : 4;  // over the hook's room of 4: refused
  list->index_count = 6;
  list->command_count = 1;
  list->vertices = probe.vertices;
  list->indices = probe.indices;
  list->commands = &probe.command;
  return GRACEUI_PRESENT_DRAW;
}

GraceUiPresentHook hook_of(PresentProbe& probe, std::uint32_t vertices = 4, std::uint32_t indices = 6,
                           std::uint32_t commands = 1) {
  GraceUiPresentHook hook{};
  hook.size = sizeof hook;
  hook.vertex_capacity = vertices;
  hook.index_capacity = indices;
  hook.command_capacity = commands;
  hook.callback = &present_probe;
  hook.user = &probe;
  return hook;
}

GraceUiStatus clear_hook(const GraceUiApi1* table, GraceUiConsumer me, std::uint64_t panel) {
  GraceUiPresentHook none{};
  none.size = sizeof none;
  return table->set_on_present(me, panel, &none);
}

void run_on_present(const std::wstring& dll) {
  Game game(false, 1280, 720);
  const HWND window = game.window();
  cursor_into(window);
  pump_messages();
  GraceUi grace;
  if (!grace.load(dll)) {
    fatal("graceui.dll did not load, or lacks the test exports");
  }
  const GraceUiApi1* table = grace.table();
  if (table == nullptr) {
    fatal("no table");
  }
  const std::uint32_t white_pixels[16] = {0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu,
                                          0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu,
                                          0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu};
  const auto mod_of = [&](const char* id, const char* name, std::uint64_t& panel, float x, float y) {
    const Connected connected = connect(table, request_for(id, GRACEUI_VERSION_PACK(0, 2, 0), name,
                                                           "panels textures on-present"));
    HarnessMod mod{table, connected.answer.consumer, 0};
    mod.texture(4, 4, white_pixels, mod.white);
    mod.panel(GRACEUI_LAYER_HUD, GRACEUI_ANCHOR_TOP_LEFT, x, y, 100, 60, 0, panel);
    return mod;
  };
  constexpr Colour kSubmitted{40, 60, 200};
  constexpr Colour kDrawn{220, 120, 30};
  std::uint64_t panel = 0;
  HarnessMod mod = mod_of("present-mod", "Present mod", panel, 40, 40);
  PresentProbe probe;
  probe.table = table;
  probe.me = mod.me;
  probe.white = mod.white;
  probe.colour.store(packed(kDrawn));

  // 1. The slot and its refusals.
  const bool covers = GRACEUI_API1_COVERS(table, set_on_present);
  const bool cap = table->has_cap(GRACEUI_CAP_ON_PRESENT, std::strlen(GRACEUI_CAP_ON_PRESENT)) != 0;
  const GraceUiStatus null_hook = covers ? table->set_on_present(mod.me, panel, nullptr) : GRACEUI_NOT_YET;
  GraceUiPresentHook roomless = hook_of(probe, 0);
  const GraceUiStatus no_room = covers ? table->set_on_present(mod.me, panel, &roomless) : GRACEUI_NOT_YET;
  GraceUiPresentHook too_big = hook_of(probe, GRACEUI_DRAW_VERTEX_BYTES_MAX / sizeof(GraceUiDrawVert) + 1);
  const GraceUiStatus over_bounds = covers ? table->set_on_present(mod.me, panel, &too_big) : GRACEUI_NOT_YET;
  GraceUiPresentHook hook = hook_of(probe);
  const GraceUiStatus not_mine = covers ? table->set_on_present(mod.me, panel + 256, &hook) : GRACEUI_NOT_YET;
  const GraceUiStatus no_mod = covers ? table->set_on_present(0, panel, &hook) : GRACEUI_NOT_YET;
  check(covers && cap && table->abi_minor >= 8u && null_hook == GRACEUI_REFUSED && no_room == GRACEUI_REFUSED &&
            over_bounds == GRACEUI_REFUSED && not_mine == GRACEUI_REFUSED && no_mod == GRACEUI_NOT_CONNECTED,
        "on_present: the slot",
        "covered %s, has_cap(\"%s\") %s, minor %u; a null hook %s, no room %s, over a submission's bounds %s, a panel "
        "not the mod's %s, no mod %s",
        covers ? "yes" : "NO", GRACEUI_CAP_ON_PRESENT, cap ? "yes" : "NO", table->abi_minor, status_name(null_hook),
        status_name(no_room), status_name(over_bounds), status_name(not_mine), status_name(no_mod));
  if (!covers) {
    return;
  }
  // The submitted list, then the callback; setting one closes the registration window, as a first submit does.
  const GraceUiStatus submitted = mod.quad(panel, 100, 60, kSubmitted);
  const GraceUiStatus set = table->set_on_present(mod.me, panel, &hook);
  std::uint64_t late = 0;
  const GraceUiStatus late_texture = mod.texture(4, 4, white_pixels, late);
  table->show_panel(mod.me, panel);
  start_host(game, grace);
  until_atlas(game, grace);
  frames(game, 20);

  // 2. Drawn in each frame from the callback's list, in place of the submitted one.
  std::string why;
  const std::uint64_t calls_before = probe.calls.load();
  const GraceUiTestState before = grace.state();
  frames(game, 30);
  const Frame drawn_shot = game.frame_and_read(kInputColour, PresentWith::present);
  const GraceUiTestState after = grace.state();
  const std::uint64_t calls = probe.calls.load() - calls_before;
  const bool drawn_pixel = pixel_is(drawn_shot, 90, 70, kDrawn, "inside the panel", why);
  const bool outside = !close_to(drawn_shot.at(160, 70), kDrawn, 3);
  check(submitted == GRACEUI_OK && set == GRACEUI_OK && late_texture == GRACEUI_TOO_LATE && calls >= 31 &&
            after.present_calls - before.present_calls >= 31 && after.present_drawn - before.present_drawn >= 31 &&
            after.present_hooks == 1 && drawn_pixel && outside && probe.ordered.load() && probe.time_rose.load() &&
            probe.frame_size.load() == sizeof(GraceUiPresentFrame) && probe.panel.load() == panel &&
            probe.x.load() == 40.0f && probe.y.load() == 40.0f && probe.width.load() == 100.0f &&
            probe.delta.load() > 0.0f,
        "on_present: drawn in each frame",
        "set %s after a submit %s (a texture after it %s); %llu calls in 31 frames, %llu lists drawn, %u set; %s; "
        "frames in order %s, time rising %s; the frame's size %u, its panel %s, its place %.0f,%.0f, width %.0f, "
        "delta %.4f s",
        status_name(set), status_name(submitted), status_name(late_texture), static_cast<unsigned long long>(calls),
        static_cast<unsigned long long>(after.present_drawn - before.present_drawn), after.present_hooks, why.c_str(),
        probe.ordered.load() ? "yes" : "NO", probe.time_rose.load() ? "yes" : "NO", probe.frame_size.load(),
        probe.panel.load() == panel ? "its own" : "ANOTHER", probe.x.load(), probe.y.load(), probe.width.load(),
        probe.delta.load());

  // 3. A list of its own in every frame, with no submit between: two frames running differ.
  probe.mode.store(static_cast<int>(PresentMode::alternate));
  const Frame one = game.frame_and_read(kInputColour, PresentWith::present);
  const Frame two = game.frame_and_read(kInputColour, PresentWith::present);
  const Colour red{200, 40, 40};
  const Colour green{40, 200, 40};
  const bool alternated = (close_to(one.at(90, 70), red, 3) && close_to(two.at(90, 70), green, 3)) ||
                          (close_to(one.at(90, 70), green, 3) && close_to(two.at(90, 70), red, 3));
  // KEEP: the submitted list.
  probe.mode.store(static_cast<int>(PresentMode::keep));
  why.clear();
  const Frame kept_shot = game.frame_and_read(kInputColour, PresentWith::present);
  const bool kept = pixel_is(kept_shot, 90, 70, kSubmitted, "kept", why);
  // Hidden: not called.
  table->hide_panel(mod.me, panel);
  frames(game, 2);
  const std::uint64_t hidden_from = probe.calls.load();
  frames(game, 15);
  const std::uint64_t hidden_calls = probe.calls.load() - hidden_from;
  table->show_panel(mod.me, panel);
  frames(game, 2);
  const std::uint64_t shown_from = probe.calls.load();
  frames(game, 5);
  const std::uint64_t shown_calls = probe.calls.load() - shown_from;
  check(alternated && kept && hidden_calls == 0 && shown_calls >= 5, "on_present: its own list, KEEP, hidden",
        "two frames running drew %s and %s (alternated %s); KEEP drew the submitted list: %s; hidden, %llu calls in 15 "
        "frames; shown again, %llu in 5",
        describe(one.at(90, 70)).c_str(), describe(two.at(90, 70)).c_str(), alternated ? "yes" : "NO", why.c_str(),
        static_cast<unsigned long long>(hidden_calls), static_cast<unsigned long long>(shown_calls));

  // What it is told of itself: the time its mod's callbacks took in the frame before, as the budget weighs it; and
  // whether GraceUI's menu is open (D259, for EldenNet's frame cost with the menu open and closed).
  probe.mode.store(static_cast<int>(PresentMode::draw));
  frames(game, 3);
  const float told_spent = probe.spent_us.load();
  const std::uint32_t closed_flags = probe.flags.load();
  press(window, VK_F5, kScanF5);
  const GraceUiTestMenu opened = menu_after(game, grace, 0);
  frames(game, 3);
  const std::uint32_t open_flags = probe.flags.load();
  press(window, VK_F5, kScanF5);
  for (int i = 0; i < 50 && grace.menu().open != 0; ++i) {
    game.frame(kInputColour, PresentWith::present);
    Sleep(10);
  }
  faded_out(game, grace);  // the menu's fade out (D271) over the panel, before its pixels are read below
  frames(game, 3);
  const std::uint32_t shut_flags = probe.flags.load();
  check(told_spent >= 0.0f && told_spent < static_cast<float>(GRACEUI_PRESENT_BUDGET_US) && closed_flags == 0 &&
            opened.open == 1 && open_flags == GRACEUI_PRESENT_MENU_OPEN && shut_flags == 0,
        "on_present: what it is told",
        "its mod's callbacks took %.1f us in the frame before; flags with the menu closed %u, open %u (the menu open: "
        "%s), closed again %u",
        told_spent, closed_flags, open_flags, opened.open == 1 ? "yes" : "NO", shut_flags);

  // 4. A list that does not fit or fails the check: not drawn (the submitted one is), logged once.
  const GraceUiTestState refusals_before = grace.state();
  probe.mode.store(static_cast<int>(PresentMode::too_many));
  frames(game, 5);
  probe.mode.store(static_cast<int>(PresentMode::bad_clip));
  frames(game, 5);
  why.clear();
  const Frame refused_shot = game.frame_and_read(kInputColour, PresentWith::present);
  const bool refused_pixel = pixel_is(refused_shot, 90, 70, kSubmitted, "a refused list's panel", why);
  const GraceUiTestState refusals_after = grace.state();
  const int refusal_lines = count_log_lines(grace, "on_present callback was not drawn");
  // A slot from inside a callback: refused, logged once; the panel stays shown.
  probe.mode.store(static_cast<int>(PresentMode::call_slot));
  frames(game, 3);
  const std::uint32_t inside_status = probe.slot_status.load();
  const int inside_lines = count_log_lines(grace, "called from inside an on_present callback");
  const std::uint32_t shown_after = grace.state().panels_shown;
  check(refused_pixel && refusals_after.present_refused - refusals_before.present_refused >= 11 &&
            refusal_lines == 1 && inside_status == GRACEUI_REFUSED && inside_lines == 1 && shown_after >= 1,
        "on_present: refusals",
        "over its room, then a clip outside the panel: %llu lists not drawn, %d log line(s); %s; hide_panel from "
        "inside a callback %s, %d log line(s), %u panel(s) still shown",
        static_cast<unsigned long long>(refusals_after.present_refused - refusals_before.present_refused),
        refusal_lines, why.c_str(), status_name(inside_status), inside_lines, shown_after);

  // 5. No allocation on the present thread with a callback drawing in each frame.
  probe.mode.store(static_cast<int>(PresentMode::draw));
  frames(game, 60);
  grace.reset_counters();
  frames(game, 300);
  const GraceUiTestState counted = grace.state();
  check(counted.allocations == 0 && counted.frees == 0, "on_present: allocations",
        "on the present thread over 300 frames drawn by a callback: %llu allocations, %llu frees",
        static_cast<unsigned long long>(counted.allocations), static_cast<unsigned long long>(counted.frees));

  // 6. Cleared: never called again, and the submitted list drawn.
  const GraceUiStatus cleared = clear_hook(table, mod.me, panel);
  const std::uint64_t cleared_at = probe.calls.load();
  frames(game, 10);
  why.clear();
  const Frame cleared_shot = game.frame_and_read(kInputColour, PresentWith::present);
  const bool cleared_pixel = pixel_is(cleared_shot, 90, 70, kSubmitted, "cleared", why);
  check(cleared == GRACEUI_OK && probe.calls.load() == cleared_at && cleared_pixel && grace.state().present_hooks == 0,
        "on_present: cleared", "cleared %s; %llu calls after it in 11 frames; %s", status_name(cleared),
        static_cast<unsigned long long>(probe.calls.load() - cleared_at), why.c_str());

  // 7. Disconnect while its callback runs: it returns only once the callback has ended.
  std::uint64_t linger_panel = 0;
  HarnessMod linger = mod_of("linger-mod", "Linger mod", linger_panel, 300, 40);
  PresentProbe lingering;
  lingering.table = table;
  lingering.me = linger.me;
  lingering.white = linger.white;
  lingering.mode.store(static_cast<int>(PresentMode::linger));
  GraceUiPresentHook linger_hook = hook_of(lingering);
  const GraceUiStatus linger_set = table->set_on_present(linger.me, linger_panel, &linger_hook);
  table->show_panel(linger.me, linger_panel);
  GraceUiStatus left = GRACEUI_FAULT;
  double waited_ms = 0;
  std::atomic<bool> gave_up{false};
  std::thread leaver([&] {
    for (int waited = 0; !lingering.inside.load(); ++waited) {
      if (waited > 5000 || gave_up.load()) {
        return;  // never called: the check below says so
      }
      Sleep(1);
    }
    const auto start = std::chrono::steady_clock::now();
    left = table->disconnect(linger.me);
    waited_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    lingering.returned.store(true);
  });
  for (int i = 0; i < 20 && !lingering.returned.load(); ++i) {
    game.frame(kInputColour, PresentWith::present);
  }
  gave_up.store(true);
  leaver.join();
  const std::uint64_t linger_calls = lingering.calls.load();
  frames(game, 5);
  check(linger_set == GRACEUI_OK && left == GRACEUI_OK && !lingering.overlapped.load() && waited_ms > 20.0 &&
            lingering.calls.load() == linger_calls,
        "on_present: disconnect waits",
        "set %s; disconnect from another thread during the callback %s after %.1f ms; returned while it ran: %s; "
        "%llu calls after it",
        status_name(linger_set), status_name(left), waited_ms, lingering.overlapped.load() ? "YES" : "no",
        static_cast<unsigned long long>(lingering.calls.load() - linger_calls));

  // 8. Over its budget in 120 frames running: suspended, named once, and so for the session.
  std::uint64_t slow_panel = 0;
  HarnessMod slow = mod_of("slow-mod", "Slow mod", slow_panel, 40, 200);
  PresentProbe slowing;
  slowing.table = table;
  slowing.me = slow.me;
  slowing.white = slow.white;
  slowing.mode.store(static_cast<int>(PresentMode::slow));
  GraceUiPresentHook slow_hook = hook_of(slowing);
  const GraceUiStatus slow_set = table->set_on_present(slow.me, slow_panel, &slow_hook);
  table->show_panel(slow.me, slow_panel);
  frames(game, 130);
  for (int i = 0; i < 50 && grace.state().present_suspended == 0; ++i) {
    Sleep(10);  // GraceUI's own thread names it
  }
  const std::uint64_t slow_calls = slowing.calls.load();
  frames(game, 10);
  const std::uint64_t slow_after = slowing.calls.load() - slow_calls;
  bool named_slow = false;
  for (const GraceUiTestNotice& n : grace.notices()) {
    named_slow = named_slow || std::strstr(n.text, "Slow mod slowed the game's frames") != nullptr;
  }
  const GraceUiStatus again = table->set_on_present(slow.me, slow_panel, &slow_hook);
  const GraceUiStatus cleared_suspended = clear_hook(table, slow.me, slow_panel);  // clearing one is taken
  table->disconnect(slow.me);
  const Connected back = connect(table, request_for("slow-mod", GRACEUI_VERSION_PACK(0, 2, 0), "Slow mod",
                                                    "panels on-present"));
  HarnessMod slow_back{table, back.answer.consumer, 0};
  std::uint64_t back_panel = 0;
  slow_back.panel(GRACEUI_LAYER_HUD, GRACEUI_ANCHOR_TOP_LEFT, 40, 200, 100, 60, 0, back_panel);
  const GraceUiStatus reconnected = table->set_on_present(slow_back.me, back_panel, &slow_hook);
  const float slow_told = slowing.spent_max.load();
  check(slow_set == GRACEUI_OK && slow_calls >= 120 && slow_calls <= 125 && slow_after == 0 && slow_told >= 1000.0f &&
            grace.state().present_suspended == 1 && named_slow && again == GRACEUI_REFUSED &&
            cleared_suspended == GRACEUI_OK && reconnected == GRACEUI_REFUSED && count_log_lines(grace, "slow-mod's on_present callbacks are suspended") == 1,
        "on_present: the budget",
        "set %s; 1.2 ms a frame (told %.0f us at most): %llu calls before it was suspended, %llu after; named %s; set "
        "again %s, cleared %s, and set after connecting again %s",
        status_name(slow_set), slow_told, static_cast<unsigned long long>(slow_calls),
        static_cast<unsigned long long>(slow_after),
        named_slow ? "yes" : "NO", status_name(again), status_name(cleared_suspended), status_name(reconnected));
  table->disconnect(slow_back.me);

  // 9. An exception out of a callback: suspended at once.
  std::uint64_t throw_panel = 0;
  HarnessMod thrower = mod_of("throw-mod", "Throw mod", throw_panel, 300, 200);
  PresentProbe throwing;
  throwing.table = table;
  throwing.me = thrower.me;
  throwing.white = thrower.white;
  throwing.mode.store(static_cast<int>(PresentMode::throws));
  GraceUiPresentHook throw_hook = hook_of(throwing);
  const GraceUiStatus throw_set = table->set_on_present(thrower.me, throw_panel, &throw_hook);
  table->show_panel(thrower.me, throw_panel);
  frames(game, 10);
  for (int i = 0; i < 50 && grace.state().present_suspended < 2; ++i) {
    Sleep(10);
  }
  bool named_throw = false;
  for (const GraceUiTestNotice& n : grace.notices()) {
    named_throw = named_throw || std::strstr(n.text, "Throw mod's drawing in each frame failed") != nullptr;
  }
  const GraceUiTestState last = grace.state();
  check(throw_set == GRACEUI_OK && throwing.calls.load() == 1 && last.present_suspended == 2 && named_throw &&
            last.host == GRACEUI_TEST_HOST_HOOKED && last.render_off == 0,
        "on_present: an exception", "set %s; %llu call(s); suspended %u in all; named %s; still drawing %s",
        status_name(throw_set), static_cast<unsigned long long>(throwing.calls.load()), last.present_suspended,
        named_throw ? "yes" : "NO", last.render_off == 0 ? "yes" : "NO");
  table->disconnect(thrower.me);
  table->disconnect(mod.me);
}

// ---- What GraceUI costs the game's frames, told in its log in every build (D487).

// The newest log line that holds `text`, or "".
std::string newest_line(const GraceUi& grace, const char* text) {
  std::string found;
  char line[200];
  for (std::uint32_t i = 0; grace.log_line(i, line, sizeof line) > 0; ++i) {
    if (std::strstr(line, text) != nullptr) {
      found = line;
    }
  }
  return found;
}

// The number that follows `what` in `line`; -1 without it.
double number_after(const std::string& line, const char* what) {
  const std::size_t at = line.find(what);
  return at == std::string::npos ? -1.0 : std::strtod(line.c_str() + at + std::strlen(what), nullptr);
}

void run_frame_times(const std::wstring& dll) {
  SetEnvironmentVariableW(L"GRACEUI_TEST_FRAME_TIMES_MS", L"1500");  // in a player's build after 1 minute, 3, 5, 10
  Game game(false);
  const HWND window = game.window();
  cursor_into(window);
  pump_messages();
  GraceUi grace;
  if (!grace.load(dll)) {
    fatal("graceui.dll did not load, or lacks the test exports");
  }
  const GraceUiApi1* table = grace.table();
  if (table == nullptr) {
    fatal("no table");
  }
  const std::uint32_t white_pixels[16] = {0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu,
                                          0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu,
                                          0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu};
  const Connected connected = connect(table, request_for("timed-mod", GRACEUI_VERSION_PACK(0, 2, 0), "Timed mod",
                                                         "panels textures on-present"));
  HarnessMod mod{table, connected.answer.consumer, 0};
  std::uint64_t panel = 0;
  mod.texture(4, 4, white_pixels, mod.white);
  mod.panel(GRACEUI_LAYER_HUD, GRACEUI_ANCHOR_TOP_LEFT, 40, 40, 100, 60, 0, panel);
  PresentProbe probe;
  probe.table = table;
  probe.me = mod.me;
  probe.white = mod.white;
  probe.colour.store(packed(Colour{220, 120, 30}));
  GraceUiPresentHook hook = hook_of(probe);
  const GraceUiStatus set = table->set_on_present(mod.me, panel, &hook);
  start_host(game, grace);
  until_atlas(game, grace);
  frames(game, 70);  // neither the menu nor a panel
  table->show_panel(mod.me, panel);
  frames(game, 120);
  const std::uint64_t lists = grace.menu().lists;
  press(window, VK_F5, kScanF5);
  const GraceUiTestMenu opened = menu_after(game, grace, lists);
  frames(game, 90);
  press(window, VK_F5, kScanF5);
  for (int i = 0; i < 50 && grace.menu().open != 0; ++i) {
    game.frame(kInputColour, PresentWith::present);
    Sleep(10);
  }
  faded_out(game, grace);
  frames(game, 30);

  // By itself, a while after the first frame.
  for (int i = 0; i < 300 && !grace.logged("frame times in"); ++i) {
    Sleep(10);
  }
  const bool by_itself = grace.logged("frame times in");
  Sleep(1700);  // what is due is told: only the end tells more
  const int told_before = count_log_lines(grace, "frame times in");
  Sleep(1700);
  const int told_idle = count_log_lines(grace, "frame times in") - told_before;
  frames(game, 70);

  // As the window ends: everything counted, each kind as the test build counts it frame by frame.
  std::vector<GraceUiTestFrameCost> samples(4096);
  const std::uint32_t menu_count = grace.menu_frame_costs(samples.data(), static_cast<std::uint32_t>(samples.size()));
  std::vector<std::uint32_t> own;
  for (std::uint32_t i = 0; i < menu_count; ++i) {
    own.push_back(samples[i].total_ns - std::min(samples[i].submit_ns, samples[i].total_ns));
  }
  std::sort(own.begin(), own.end());
  const double was_p99 = own.empty() ? 0.0 : own[(own.size() * 99 + 99) / 100 - 1] / 1e6;  // so many took no longer
  const std::uint32_t panel_count = panel_cost_frames(grace);
  const std::uint32_t all_count = frame_costs(grace).count;
  const int told_at_end = count_log_lines(grace, "frame times in");
  DestroyWindow(window);
  pump_messages();
  for (int i = 0; i < 100 && count_log_lines(grace, "frame times in") < told_at_end + 7; ++i) {
    Sleep(10);
  }
  const std::string start_line = newest_line(grace, ": the start: ");
  const std::string menu_line = newest_line(grace, ": the menu open: ");
  const std::string panel_line = newest_line(grace, ": panels alone: ");
  const std::string rest_line = newest_line(grace, ": neither: ");
  const std::string opening_line = newest_line(grace, ": the menu's openings: ");
  const std::string mods_line = newest_line(grace, ": the mods' own drawing: ");
  const std::string game_line = newest_line(grace, ": the game: ");
  const double told_start = number_after(start_line, "the start: ");
  const double told_menu = number_after(menu_line, "the menu open: ");
  const double told_panels = number_after(panel_line, "panels alone: ");
  const double told_rest = number_after(rest_line, "neither: ");
  check(set == GRACEUI_OK && opened.open == 1 && by_itself && told_idle == 0 && told_menu == menu_count &&
            told_panels == panel_count && told_start >= 1 &&
            told_start + told_menu + told_panels + told_rest == all_count && menu_count >= 90 &&
            panel_count >= 120 && told_rest >= 70,
        "frame times: every frame, by what it drew",
        "told by itself: %s, with no new frame %d line(s) more; as the window ended \"%s\", \"%s\", \"%s\", \"%s\"; the "
        "test "
        "build counted %u with the menu, %u with panels alone, %u in all",
        by_itself ? "yes" : "NO", told_idle, start_line.c_str(), menu_line.c_str(), panel_line.c_str(),
        rest_line.c_str(), menu_count, panel_count, all_count);
  const double told_p99 = number_after(menu_line, "ms median, ");
  const double driver_p99 = number_after(menu_line, "the driver ");
  check(told_p99 >= was_p99 - 0.006 && told_p99 <= was_p99 * 1.08 + 0.006 && driver_p99 > 0.0 &&
            number_after(opening_line, "openings: ") == 1.0 && number_after(mods_line, "drawing: ") >= 120.0 &&
            number_after(game_line, "the game: ") > 0.0 && game_line.find("with it open") != std::string::npos,
        "frame times: the numbers",
        "the menu's 99th in 100 told as %.2f ms, by the test build's own samples %.3f; \"%s\"; \"%s\"; \"%s\"", told_p99,
        was_p99, opening_line.c_str(), mods_line.c_str(), game_line.c_str());
  SetEnvironmentVariableW(L"GRACEUI_TEST_FRAME_TIMES_MS", nullptr);
}

// ---- EldenNet's S10.3.d (D240): a mod of EldenNet's kind (a panel, a hotkey, an input holder and a world-state
// provider) on the copy asked first, while the other is asked as a mod carrying a private copy would ask it. Two copies:
// the game's folder's, and one from beside-copy\ loaded before it. In order, the game's folder's is asked first; reversed,
// the other is, and the game's folder's idles. The idle one has no hooks and is named once; the mod's panel, holder,
// danger close and hotkey carry on; graceui-sys asked afresh, both loaded, answers the active copy's table (reversed,
// past the idle copy that holds the name graceui.dll); and every hook leads into the active copy.
void run_copy_beside_mod(const std::wstring& dll, bool reversed) {
  constexpr Colour kClear{18, 22, 30};
  constexpr Colour kGround{150, 70, 40};
  const std::wstring folder = folder_of_this_program() + L"beside-copy";
  CreateDirectoryW(folder.c_str(), nullptr);
  const std::wstring copy = folder + L"\\graceui.dll";
  GraceUi beside;
  if (!CopyFileW(dll.c_str(), copy.c_str(), FALSE) || !beside.load(copy)) {
    fatal("the second copy of graceui.dll did not load");
  }
  Game game(false);
  const HWND window = game.window();
  cursor_into(window);
  pump_messages();
  // Reversed, the game's folder's copy is GraceUI's own, GraceUI\graceui.dll (D83), so that its notice says so (D244);
  // the parent process takes the file away after this process ends (absent wants no GraceUI\ in the folder).
  std::wstring own = dll;
  if (reversed) {
    own = folder_of_this_program() + L"GraceUI\\graceui.dll";
    CreateDirectoryW((folder_of_this_program() + L"GraceUI").c_str(), nullptr);
    if (!CopyFileW(dll.c_str(), own.c_str(), FALSE)) {
      fatal("GraceUI\\graceui.dll could not be made in the harness's folder");
    }
  }
  GraceUi canonical;
  if (!canonical.load(own) || canonical.module == beside.module) {
    fatal("graceui.dll did not load as a module of its own");
  }
  GraceUi& grace = reversed ? beside : canonical;  // the copy asked first, which holds the mutex
  GraceUi& second = reversed ? canonical : beside;
  const GraceUiApi1* table = grace.table();  // the process's first request
  if (table == nullptr) {
    fatal("no table");
  }
  const Connected kin = connect(table, request_for("lantern-keeper", GRACEUI_VERSION_PACK(0, 2, 1), "Lantern Keeper",
                                                   "panels textures input world-state hotkeys holder-events"));
  HarnessMod mod{table, kin.answer.consumer, 0};
  const std::uint32_t white_pixels[16] = {0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu,
                                          0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu,
                                          0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu};
  std::uint64_t box = 0;
  std::uint32_t talk = 0;
  const bool made = kin.status == GRACEUI_OK && mod.texture(4, 4, white_pixels, mod.white) == GRACEUI_OK &&
                    mod.panel(GRACEUI_LAYER_MODAL, GRACEUI_ANCHOR_TOP_LEFT, 200, 100, 300, 120,
                              GRACEUI_PANEL_TAKES_INPUT, box) == GRACEUI_OK &&
                    hotkey_of(table, mod.me, "talk", "Talk", VK_F7, talk) == GRACEUI_OK;
  mod.quad(box, 300, 120, kGround);
  table->show_panel(mod.me, box);
  start_host(game, grace);
  frames(game, 30);
  until_atlas(game, grace);

  const auto drawn = [&](std::string& why) {
    Frame frame;
    for (int i = 0; i < 3; ++i) {
      frame = game.frame_and_read(kClear, PresentWith::present);
    }
    return pixel_is(frame, 350, 160, kGround, "the mod's panel", why);
  };
  const auto presses = [&]() {
    press(window, VK_F7, 0x41);
    frames(game, 3);
    std::uint32_t count = 0;
    for (const GraceUiEvent& e : poll_holder(table, mod.me)) {
      count += e.kind == GRACEUI_EVENT_HOTKEY && e.hotkey_id == talk ? e.count : 0;
    }
    return count;
  };
  const auto typed = [&]() {  // a key the holder gets as two events, which never reaches the game
    g_seen = Seen{};
    post_key(window, VK_LEFT, 0x4B, true, false);
    post_key(window, VK_LEFT, 0x4B, false, false);
    frames(game, 3);
    std::uint32_t keys = 0;
    for (const GraceUiEvent& e : poll_holder(table, mod.me)) {
      keys += e.kind == GRACEUI_EVENT_KEY && e.key == VK_LEFT ? 1 : 0;
    }
    return keys == 2 && g_seen.key_down[VK_LEFT] == 0;
  };

  // 1. Before the second copy is asked: the panel drawn, the hotkey once, the holder granted and given a key.
  std::string why_before;
  const bool drawn_before = drawn(why_before);
  const std::uint32_t pressed_before = presses();
  GraceUiStatus status = GRACEUI_FAULT;
  const GraceUiInputAnswer granted =
      mod.request(box, GRACEUI_HOLDER_MODAL, status, GRACEUI_WANT_KEYBOARD, GRACEUI_INPUT_EVENTS);
  frames(game, 2);
  const bool typed_before = typed();
  std::string hooks_before;
  const bool hooks_ok_before = hooks_as_expected(grace, 0, hooks_before);
  check(made && drawn_before && pressed_before == 1 && status == GRACEUI_OK &&
            granted.answer == GRACEUI_INPUT_GRANTED && typed_before && hooks_ok_before,
        reversed ? "beside a copy, reversed: the mod" : "beside a copy: the mod",
        "a mod of EldenNet's kind connected (%s): its panel %s; its hotkey pressed %u time; its holder %s and given a "
        "key (%s); %s",
        made ? "yes" : "NO", why_before.c_str(), pressed_before, answer_name(granted.answer),
        typed_before ? "yes, not the game" : "NO", hooks_before.c_str());

  // 2. The second copy asked, as a mod with a private copy asks: null, twice; it idles, with no hooks, named once.
  const void* asked = second.request_api(1);
  const void* asked_again = second.request_api(1);
  frames(game, 5);
  const GraceUiTestState idle = second.state();
  const std::size_t idle_leads = second.leads().size();
  const GraceUiTestState active = grace.state();
  const std::vector<GraceUiTestNotice> named = grace.notices();
  // In order, the second copy is named as idle; reversed, GraceUI's own is said to idle and the copy in use is named,
  // the one to remove (D244). Never a whole path.
  const std::string_view text = named.empty() ? std::string_view() : std::string_view(named[0].text);
  const bool words = reversed ? text.find("GraceUI's own copy is idle") != std::string_view::npos &&
                                    text.find("in use, beside-copy\\graceui.dll.") != std::string_view::npos
                              : text.find("is idle: beside-copy\\graceui.dll") != std::string_view::npos;
  const bool named_once = named.size() == 1 && named[0].owner == 0 && named[0].tone == GRACEUI_TONE_WARNING && words &&
                          text.find(":\\") == std::string_view::npos;
  check(asked == nullptr && asked_again == nullptr && idle.host == GRACEUI_TEST_HOST_IDLE_COPY &&
            idle.init_threads_started == 0 && idle.hook_install_runs == 0 && idle.hooks_installed == 0 &&
            idle_leads == 0 && active.copies_named == 1 && named_once,
        reversed ? "beside a copy, reversed: the other idles" : "beside a copy: the second idles",
        "asked twice, it answered %s and %s; idles (state %u) with %u init threads, %u install runs, %u hooks (%zu to "
        "read); the first named %u copy in %zu notice: \"%s\"",
        asked == nullptr ? "null" : "A TABLE", asked_again == nullptr ? "null" : "A TABLE", idle.host,
        idle.init_threads_started, idle.hook_install_runs, idle.hooks_installed, idle_leads, active.copies_named,
        named.size(), named.empty() ? "" : named[0].text);

  // 3. The mod carries on: its panel, its holder (a key, then danger ends it, and request_input answers not_now
  // while danger lasts), then its hotkey; graceui-sys asked afresh answers the first's table; every hook leads there.
  std::string why_after;
  const bool drawn_after = drawn(why_after);
  const bool still_held = grace.input().holder_owner != 0;
  const bool typed_after = typed();
  mod.world(GRACEUI_WORLD_DANGER);
  frames(game, 2);
  std::uint32_t ended = 0;
  std::uint32_t ended_why = 0;
  for (const GraceUiEvent& e : poll_holder(table, mod.me)) {
    ended += e.kind == GRACEUI_EVENT_INPUT_ENDED ? 1 : 0;
    ended_why = e.kind == GRACEUI_EVENT_INPUT_ENDED ? e.why : ended_why;
  }
  const GraceUiInputAnswer in_danger = mod.request(box, GRACEUI_HOLDER_MODAL, status, GRACEUI_WANT_KEYBOARD);
  const bool none_held = grace.input().holder_owner == 0;
  mod.world(0);
  frames(game, 2);
  const std::uint32_t pressed_after = presses();
  GraceUiSysFound found{};
  found.size = sizeof found;
  const GraceUiApi1* refound = graceui_sys_find(0, 0, &found);
  // Windows's GetModuleHandle may answer the idle copy for the name graceui.dll (Wine answered the active one): then
  // graceui-sys's scan runs, past that copy, and must answer the active copy's table.
  GraceUiSysFound scanned{};
  scanned.size = sizeof scanned;
  const GraceUiApi1* past_idle = graceui_sys_scan(second.module, &scanned);
  std::string hooks_after;
  const bool hooks_ok_after = hooks_as_expected(grace, 0, hooks_after);
  check(drawn_after && still_held && typed_after && ended == 1 && ended_why == GRACEUI_CLOSED_DANGER && none_held &&
            in_danger.answer == GRACEUI_INPUT_NOT_NOW && in_danger.why == GRACEUI_NOT_NOW_DANGER &&
            pressed_after == 1 && refound == table && found.module == grace.module && past_idle == table &&
            scanned.how == GRACEUI_SYS_BY_SCAN && scanned.module == grace.module && hooks_ok_after &&
            second.leads().empty(),
        reversed ? "beside a copy, reversed: the mod carries on" : "beside a copy: the mod carries on",
        "its panel %s; its holder %s and given a key (%s); danger ended it %u time (why %u, %u for danger), none held "
        "(%s), a request then %s (why %u); its hotkey pressed %u time after; graceui-sys found %s (how %u: %s), and its scan past the idle copy %s; %s",
        why_after.c_str(), still_held ? "still held" : "NOT HELD", typed_after ? "yes, not the game" : "NO", ended,
        ended_why, GRACEUI_CLOSED_DANGER, none_held ? "yes" : "NO", answer_name(in_danger.answer), in_danger.why,
        pressed_after, refound == table ? "the active copy's table" : "ANOTHER TABLE", found.how,
        found.how == GRACEUI_SYS_BY_NAME ? "by name" : found.how == GRACEUI_SYS_BY_SCAN ? "by its scan" : "by path",
        past_idle == table && scanned.how == GRACEUI_SYS_BY_SCAN && scanned.module == grace.module
            ? "the active copy's table"
            : "NOT THE ACTIVE COPY'S TABLE",
        hooks_after.c_str());
  table->disconnect(mod.me);
}

// ---- Pad chords (D204, proposal 0005), through GraceUI_Test_PadRead (Wine has no pad): what the game's XInputGetState
// returns read by read, and the mod's hotkey event. The times are the proposal's estimates, with margins for Wine's
// clock; S4's second round confirms them on a pad.
void run_chords(const std::wstring& dll) {
  Game game(false);
  cursor_into(game.window());
  pump_messages();
  GraceUi grace;
  if (!grace.load(dll)) {
    fatal("graceui.dll did not load, or lacks the test exports");
  }
  const GraceUiApi1* table = grace.table();
  if (table == nullptr) {
    fatal("no table");
  }
  constexpr std::uint32_t kUp = XINPUT_GAMEPAD_DPAD_UP;
  constexpr std::uint32_t kView = XINPUT_GAMEPAD_BACK;
  constexpr std::uint32_t kPacket = 40;  // the pad's own packet number, which these reads never change
  const Connected first = connect(table, request_for("chord-mod", GRACEUI_VERSION_PACK(0, 2, 14), "Chord mod",
                                                     "hotkeys input pad-chords"));
  const Connected second = connect(table, request_for("chord-two", GRACEUI_VERSION_PACK(0, 2, 14), "Chord two",
                                                      "hotkeys pad-chords"));
  GraceUiConnectRequest older_request = request_for("chord-older", GRACEUI_VERSION_PACK(0, 2, 2), "Chord older", "hotkeys");
  older_request.abi_minor = 2;  // built before ABI 1.3
  const Connected older = connect(table, older_request);
  const auto chord_of = [&](GraceUiConsumer mod, const char* action, std::uint32_t key, std::uint32_t pad_chord,
                            std::uint32_t& id) {
    GraceUiHotkeyDesc desc{};
    desc.size = sizeof desc;
    desc.key = key;
    desc.pad_chord = pad_chord;
    desc.action = action;
    desc.action_length = std::strlen(action);
    desc.name = action;
    desc.name_length = std::strlen(action);
    return table->register_hotkey(mod, &desc, &id);
  };
  std::uint32_t talk = 0;
  std::uint32_t unused = 0;
  std::uint32_t shout = 0;
  const GraceUiStatus talk_status = chord_of(first.answer.consumer, "talk", 0, GRACEUI_PAD_CHORD(kUp, kView), talk);
  const GraceUiStatus mask_status = chord_of(first.answer.consumer, "mask", 0, kUp | kView, unused);
  const GraceUiStatus same_status = chord_of(first.answer.consumer, "same", 0, GRACEUI_PAD_CHORD(kUp, kUp), unused);
  const GraceUiStatus taken_status =
      chord_of(second.answer.consumer, "shout", VK_F9, GRACEUI_PAD_CHORD(kUp, kView), shout);
  const GraceUiStatus older_status =
      chord_of(older.answer.consumer, "talk", 0, GRACEUI_PAD_CHORD(kUp, kView), unused);
  const bool taken_logged = grace.logged("hotkey shout is unbound: its default chord is taken");
  const bool cap = table->has_cap(GRACEUI_CAP_PAD_CHORDS, std::strlen(GRACEUI_CAP_PAD_CHORDS)) != 0;
  check(first.status == GRACEUI_OK && second.status == GRACEUI_OK && older.status == GRACEUI_OK && cap &&
            table->abi_minor >= 3u && talk_status == GRACEUI_OK && talk != 0 && mask_status == GRACEUI_REFUSED &&
            same_status == GRACEUI_REFUSED && taken_status == GRACEUI_UNBOUND && shout != 0 && taken_logged &&
            older_status == GRACEUI_NOT_YET,
        "chords: registered",
        "has_cap(\"%s\") %s, the table's minor %u; D-pad Up then View %s; as a mask %s; one button twice %s; the same "
        "chord by a second mod, with F9, %s (logged: %s); from a mod built before ABI 1.3 %s",
        GRACEUI_CAP_PAD_CHORDS, cap ? "yes" : "NO", table->abi_minor, status_name(talk_status),
        status_name(mask_status), status_name(same_status), status_name(taken_status), taken_logged ? "yes" : "NO",
        status_name(older_status));

  start_host(game, grace);
  frames(game, 30);
  until_atlas(game, grace);

  // The Hotkeys page's list (D206): the menu's key first, then each hotkey with its key, chord and state; the older
  // mod's chord was never registered.
  using grace::protocol::Json;
  const auto row_of = [](const Json& body, const char* mod) {
    if (body.is_object() && body.contains("rows") && body["rows"].is_array()) {
      for (const Json& row : body["rows"]) {
        if (row.is_object() && row.value("mod", std::string()) == mod) {
          return row;
        }
      }
    }
    return Json();
  };
  const Json listed = own_topic(game, grace, "graceui.hotkeys", [&](const Json& body) {
    return !row_of(body, "Chord two").is_null();
  });
  const Json menu_row = row_of(listed, "GraceUI");
  const Json talk_row = row_of(listed, "Chord mod");
  const Json shout_row = row_of(listed, "Chord two");
  const auto cell = [](const Json& row, const char* column) {
    return row.is_object() ? row.value(column, std::string()) : std::string();
  };
  check(cell(menu_row, "key") == "F5" && cell(talk_row, "action") == "talk" && cell(talk_row, "key") == "No key" &&
            cell(talk_row, "chord") == "D-pad Up, then View" && cell(talk_row, "state") == "Bound" &&
            cell(shout_row, "key") == "F9" &&
            cell(shout_row, "state") == "Chord unbound: Chord mod took its chord first" &&
            row_of(listed, "Chord older").is_null() && listed.contains("rows") && listed["rows"].size() == 3,
        "chords: the Hotkeys page",
        "graceui.hotkeys lists %zu row(s): the menu's key %s; talk: %s, %s, %s; shout: %s, %s",
        listed.contains("rows") ? listed["rows"].size() : std::size_t{0}, cell(menu_row, "key").c_str(),
        cell(talk_row, "key").c_str(), cell(talk_row, "chord").c_str(), cell(talk_row, "state").c_str(),
        cell(shout_row, "key").c_str(), cell(shout_row, "state").c_str());

  struct Seen {
    std::uint32_t buttons = 0;
    std::uint32_t packet = 0;
  };
  const auto read = [&](std::uint32_t buttons) {
    game.frame(kInputColour, PresentWith::present);  // the overlay stays ready: a request would be granted
    Seen seen;
    seen.packet = kPacket;
    seen.buttons = grace.pad_read(0, buttons, &seen.packet);
    return seen;
  };
  std::uint32_t last_by = 0;  // what pressed the hotkey, as the events presses() took said (ABI 1.7, D243)
  const auto presses = [&](GraceUiConsumer mod, std::uint32_t id) {
    std::uint32_t count = 0;
    last_by = 0;
    GraceUiEvent event{};
    event.size = sizeof event;
    for (int i = 0; i < 16 && table->poll(mod, &event) == GRACEUI_OK && event.kind != GRACEUI_EVENT_NONE; ++i) {
      if (event.kind == GRACEUI_EVENT_HOTKEY && event.hotkey_id == id) {
        count += event.count;
        last_by |= event.hotkey_by;
      }
    }
    return count;
  };
  const auto wait = [&](DWORD ms) {
    const DWORD start = GetTickCount();
    while (GetTickCount() - start < ms) {
      game.frame(kInputColour, PresentWith::present);
      Sleep(10);
    }
  };

  // 1. The anchor reaches the game; a key 250 ms later is held back; held 0.5 s more, the hotkey fires once and both
  // are hidden until released, the packet number changed so that the game reads it.
  read(0);
  const Seen anchor = read(kUp);
  wait(250);
  const Seen held = read(kUp | kView);
  wait(150);
  const Seen still = read(kUp | kView);
  wait(400);
  const Seen fired = read(kUp | kView);
  const std::uint32_t fired_presses = presses(first.answer.consumer, talk);
  const std::uint32_t fired_by = last_by;
  const Seen long_hold = read(kUp | kView);
  const Seen view_up = read(kUp);
  const Seen both_up = read(0);
  const Seen fresh = read(kUp);
  read(0);
  check(anchor.buttons == kUp && held.buttons == kUp && still.buttons == kUp && fired.buttons == 0 &&
            fired.packet != still.packet && fired_presses == 1 && long_hold.buttons == 0 && view_up.buttons == 0 &&
            both_up.buttons == 0 && fresh.buttons == kUp,
        "chords: complete",
        "the game read: the anchor %#x; the key 250 ms on %#x, then %#x; at 0.65 s %#x (packet %u, then %u), the "
        "hotkey %u time(s); held on %#x, View up %#x, both up %#x, Up afresh %#x",
        anchor.buttons, held.buttons, still.buttons, fired.buttons, still.packet, fired.packet, fired_presses,
        long_hold.buttons, view_up.buttons, both_up.buttons, fresh.buttons);

  // What pressed it (ABI 1.7, D243): the chord, above; a key, the second mod's F9 here.
  press(game.window(), VK_F9, 0x43);
  frames(game, 3);
  const std::uint32_t key_presses = presses(second.answer.consumer, shout);
  const bool by_cap = table->has_cap(GRACEUI_CAP_HOTKEY_BY, std::strlen(GRACEUI_CAP_HOTKEY_BY)) != 0;
  check(by_cap && table->abi_minor >= 7u && fired_by == GRACEUI_HOTKEY_BY_CHORD && key_presses == 1 &&
            last_by == GRACEUI_HOTKEY_BY_KEY,
        "chords: what pressed a hotkey",
        "has_cap(\"%s\") %s, the table's minor %u; the chord's press said %u (%u for the chord); F9's %u press said %u "
        "(%u for the key)",
        GRACEUI_CAP_HOTKEY_BY, by_cap ? "yes" : "NO", table->abi_minor, fired_by, GRACEUI_HOTKEY_BY_CHORD, key_presses,
        last_by, GRACEUI_HOTKEY_BY_KEY);

  // 2. A key released before 0.4 s: one tap, of two reads and 50 ms, the packet number changing at each step.
  const Seen up_again = read(kUp);
  wait(250);
  const Seen held_again = read(kUp | kView);
  wait(60);
  const Seen tap = read(kUp);
  const Seen tap_two = read(kUp);
  wait(80);
  const Seen tap_end = read(kUp);
  const Seen after_tap = read(kUp);
  read(0);
  const std::uint32_t tap_presses = presses(first.answer.consumer, talk);
  check(up_again.buttons == kUp && held_again.buttons == kUp && tap.buttons == (kUp | kView) &&
            tap.packet != held_again.packet && tap_two.buttons == (kUp | kView) && tap_end.buttons == kUp &&
            tap_end.packet != tap.packet && after_tap.buttons == kUp && tap_presses == 0,
        "chords: a tap",
        "held back %#x; released at 60 ms: the game read %#x (packet %u, then %u), %#x, and 80 ms on %#x (packet %u), "
        "then %#x; the hotkey %u time(s)",
        held_again.buttons, tap.buttons, held_again.packet, tap.packet, tap_two.buttons, tap_end.buttons,
        tap_end.packet, after_tap.buttons, tap_presses);

  // 3. In danger a request would be answered not_now: the key reaches the game at once, and nothing fires.
  grace.set_world(GRACEUI_TEST_WORLD_DANGER);
  read(kUp);
  wait(250);
  const Seen danger = read(kUp | kView);
  wait(500);
  const Seen danger_later = read(kUp | kView);
  read(0);
  grace.set_world(0);
  const std::uint32_t danger_presses = presses(first.answer.consumer, talk);

  // 4. A key within 150 ms of the anchor is not a chord.
  read(kUp);
  wait(40);
  const Seen quick = read(kUp | kView);
  wait(500);
  const Seen quick_later = read(kUp | kView);
  read(0);
  const std::uint32_t quick_presses = presses(first.answer.consumer, talk);

  // 5. While a holder has input it has the pad: the game sees it at rest, and nothing fires.
  const bool granted = take(grace, game, 1, kPanelKind);
  read(kUp);
  wait(250);
  const Seen holding = read(kUp | kView);
  wait(500);
  const Seen holding_later = read(kUp | kView);
  read(0);
  grace.release_input(1);
  frames(game, 2);
  read(0);
  wait(300);  // past the close's window, in which a press held is taken for the closing one (invariant 8)
  read(0);
  const std::uint32_t holder_presses = presses(first.answer.consumer, talk);
  check(danger.buttons == (kUp | kView) && danger_later.buttons == (kUp | kView) && danger_presses == 0 &&
            quick.buttons == (kUp | kView) && quick_later.buttons == (kUp | kView) && quick_presses == 0 && granted &&
            holding.buttons == 0 && holding_later.buttons == 0 && holder_presses == 0,
        "chords: standing aside",
        "in danger the game read %#x, then %#x, the hotkey %u time(s); a key 40 ms after the anchor %#x, then %#x, "
        "%u time(s); with a holder (%s) %#x, then %#x, %u time(s)",
        danger.buttons, danger_later.buttons, danger_presses, quick.buttons, quick_later.buttons, quick_presses,
        granted ? "granted" : "NOT GRANTED", holding.buttons, holding_later.buttons, holder_presses);

  // 6. A mod's chords go with it: the key then reaches the game. The second mod's chord stays unbound until the player
  // binds it (GraceUI 0.6's Hotkeys page), so nothing fires.
  table->disconnect(first.answer.consumer);
  read(kUp);
  wait(250);
  const Seen gone = read(kUp | kView);
  wait(500);
  read(0);
  const std::uint32_t second_presses = presses(second.answer.consumer, shout);
  check(gone.buttons == (kUp | kView) && second_presses == 0, "chords: a mod's go with it",
        "after the first mod's disconnect, the key 250 ms after the anchor reached the game (%#x); the second's "
        "unbound chord fired %u time(s)",
        gone.buttons, second_presses);
}

// ---- A mod's own hotkey paused and resumed (ABI 1.11, D280): paused, F11 and its pad chord are the game's and fire
// nothing, and the Hotkeys page says so; resumed, they are the hotkey's again; a press under way stays whole on the side
// that saw it begin, in DirectInput's reads, the window's messages and the pad.
void run_hotkey_pause(const std::wstring& dll) {
  Game game(false);
  const HWND window = game.window();
  cursor_into(window);
  pump_messages();
  GameInput reads;
  reads.open(window);
  GraceUi grace;
  if (!grace.load(dll)) {
    fatal("graceui.dll did not load, or lacks the test exports");
  }
  const GraceUiApi1* table = grace.table();
  if (table == nullptr) {
    fatal("no table");
  }
  constexpr std::uint32_t kUp = XINPUT_GAMEPAD_DPAD_UP;
  constexpr std::uint32_t kView = XINPUT_GAMEPAD_BACK;
  constexpr std::uint32_t kPacket = 40;
  const Connected mod = connect(table, request_for("pause-mod", GRACEUI_VERSION_PACK(0, 2, 72), "Pause mod",
                                                   "hotkeys pad-chords hotkey-pause"));
  const Connected other = connect(table, request_for("pause-other", GRACEUI_VERSION_PACK(0, 2, 72), "Pause other",
                                                     "hotkeys"));
  GraceUiHotkeyDesc desc{};
  desc.size = sizeof desc;
  desc.key = VK_F11;
  desc.pad_chord = GRACEUI_PAD_CHORD(kUp, kView);
  desc.action = "talk";
  desc.action_length = 4;
  desc.name = "Talk";
  desc.name_length = 4;
  std::uint32_t talk = 0;
  const GraceUiStatus added = table->register_hotkey(mod.answer.consumer, &desc, &talk);
  const bool cap = table->has_cap(GRACEUI_CAP_HOTKEY_PAUSE, std::strlen(GRACEUI_CAP_HOTKEY_PAUSE)) != 0;
  const bool covers = GRACEUI_API1_COVERS(table, set_hotkey_enabled);
  const GraceUiStatus foreign = covers ? table->set_hotkey_enabled(other.answer.consumer, talk, 0) : GRACEUI_FAULT;
  const GraceUiStatus no_id = covers ? table->set_hotkey_enabled(mod.answer.consumer, 0, 0) : GRACEUI_FAULT;
  const GraceUiStatus no_mod = covers ? table->set_hotkey_enabled(0, talk, 0) : GRACEUI_FAULT;
  check(mod.status == GRACEUI_OK && other.status == GRACEUI_OK && added == GRACEUI_OK && cap && covers &&
            table->abi_minor >= 11u && foreign == GRACEUI_REFUSED && no_id == GRACEUI_REFUSED && no_mod != GRACEUI_OK,
        "hotkey pause: the slot",
        "has_cap(\"%s\") %s, the table's minor %u, its size covers the slot: %s; F11 with D-pad Up then View %s; "
        "another mod's id %s; id 0 %s; no mod %s",
        GRACEUI_CAP_HOTKEY_PAUSE, cap ? "yes" : "NO", table->abi_minor, covers ? "yes" : "NO", status_name(added),
        status_name(foreign), status_name(no_id), status_name(no_mod));
  if (!covers) {
    return;
  }

  start_host(game, grace);
  frames(game, 30);
  until_atlas(game, grace);
  using grace::protocol::Json;
  const auto talk_state = [&](const char* want) {
    const Json body = own_topic(game, grace, "graceui.hotkeys", [&](const Json& b) {
      return hotkey_cell(b, "pause-mod/talk", "state") == want;
    });
    return hotkey_cell(body, "pause-mod/talk", "state");
  };
  const auto events = [&]() {
    std::uint32_t count = 0;
    GraceUiEvent event{};
    event.size = sizeof event;
    for (int i = 0; i < 16 && table->poll(mod.answer.consumer, &event) == GRACEUI_OK &&
                    event.kind != GRACEUI_EVENT_NONE;
         ++i) {
      if (event.kind == GRACEUI_EVENT_HOTKEY && event.hotkey_id == talk) {
        count += event.count;
      }
    }
    return count;
  };
  const auto pad = [&](std::uint32_t buttons) {
    game.frame(kInputColour, PresentWith::present);
    std::uint32_t packet = kPacket;
    return grace.pad_read(0, buttons, &packet);
  };
  const auto wait = [&](DWORD ms) {
    const DWORD start = GetTickCount();
    while (GetTickCount() - start < ms) {
      game.frame(kInputColour, PresentWith::present);
      Sleep(10);
    }
  };
  const auto f11_down = [&]() { return (reads.keys()[DIK_F11] & 0x80) != 0; };
  events();

  // 1. Paused: F11 reaches the game, by DirectInput and as messages; its chord's View is not held back; nothing fires.
  const GraceUiStatus paused = table->set_hotkey_enabled(mod.answer.consumer, talk, 0);
  const GraceUiStatus again = table->set_hotkey_enabled(mod.answer.consumer, talk, 0);
  const std::string paused_state = talk_state("Paused by its mod for now");
  cursor_into(window);
  reads.keys();
  g_seen = Seen{};
  inject_key(VK_F11, 0x57, true);
  settle();
  const bool paused_read = f11_down();
  inject_key(VK_F11, 0x57, false);
  settle();
  reads.keys();
  const int paused_messages = g_seen.key_down[VK_F11] + g_seen.key_up[VK_F11];
  pad(0);
  pad(kUp);
  wait(250);
  const std::uint32_t chord_held = pad(kUp | kView);
  wait(700);
  const std::uint32_t chord_later = pad(kUp | kView);
  pad(0);
  const std::uint32_t paused_events = events();
  check(paused == GRACEUI_OK && again == GRACEUI_OK && paused_state == "Paused by its mod for now" && paused_read &&
            paused_messages == 2 && chord_held == (kUp | kView) && chord_later == (kUp | kView) && paused_events == 0,
        "hotkey pause: paused",
        "paused %s, again %s; the Hotkeys page: \"%s\"; F11: DirectInput %s it, %d of its 2 messages reached the "
        "game; D-pad Up then View: the game saw %#x, then %#x; %u press(es) counted",
        status_name(paused), status_name(again), paused_state.c_str(), paused_read ? "read" : "DID NOT READ",
        paused_messages, chord_held, chord_later, paused_events);

  // 2. Resumed: F11 and its chord are the hotkey's again, kept from the game.
  const GraceUiStatus resumed = table->set_hotkey_enabled(mod.answer.consumer, talk, 1);
  const std::string resumed_state = talk_state("Bound");
  g_seen = Seen{};
  inject_key(VK_F11, 0x57, true);
  settle();
  const bool resumed_read = f11_down();
  inject_key(VK_F11, 0x57, false);
  settle();
  reads.keys();
  const int resumed_messages = g_seen.key_down[VK_F11] + g_seen.key_up[VK_F11];
  const std::uint32_t by_key = events();
  pad(0);
  pad(kUp);
  wait(250);
  const std::uint32_t chord_back = pad(kUp | kView);
  wait(700);
  const std::uint32_t chord_fired = pad(kUp | kView);
  pad(0);
  const std::uint32_t by_chord = events();
  check(resumed == GRACEUI_OK && resumed_state == "Bound" && !resumed_read && resumed_messages == 0 && by_key == 1 &&
            chord_back == kUp && chord_fired == 0 && by_chord == 1,
        "hotkey pause: resumed",
        "resumed %s; the Hotkeys page: \"%s\"; F11: DirectInput %s it, %d message(s) reached the game, %u press(es) "
        "counted; D-pad Up then View: the game saw %#x, then %#x, %u press(es) counted",
        status_name(resumed), resumed_state.c_str(), resumed_read ? "READ" : "did not read", resumed_messages, by_key,
        chord_back, chord_fired, by_chord);

  // 3. Under way. The hotkey's press, paused while held: hidden from the game to its release, counted once. The game's
  // press, resumed while held: the game's to its release, by DirectInput and as messages, and fires nothing.
  g_seen = Seen{};
  inject_key(VK_F11, 0x57, true);
  settle();
  const GraceUiStatus pause_held = table->set_hotkey_enabled(mod.answer.consumer, talk, 0);
  frames(game, 2);
  const bool hotkeys_held = f11_down();
  inject_key(VK_F11, 0x57, false);
  settle();
  reads.keys();
  const int hotkeys_messages = g_seen.key_down[VK_F11] + g_seen.key_up[VK_F11];
  const std::uint32_t hotkeys_press = events();
  g_seen = Seen{};
  inject_key(VK_F11, 0x57, true);
  settle();
  const bool games_before = f11_down();
  const GraceUiStatus resume_held = table->set_hotkey_enabled(mod.answer.consumer, talk, 1);
  frames(game, 2);
  const bool games_held = f11_down();
  inject_key(VK_F11, 0x57, false);
  settle();
  const bool games_after = f11_down();
  const int games_messages = g_seen.key_down[VK_F11] + g_seen.key_up[VK_F11];
  const std::uint32_t games_press = events();
  g_seen = Seen{};
  inject_key(VK_F11, 0x57, true);
  settle();
  const bool fresh_read = f11_down();
  inject_key(VK_F11, 0x57, false);
  settle();
  reads.keys();
  const std::uint32_t fresh_press = events();
  check(pause_held == GRACEUI_OK && !hotkeys_held && hotkeys_messages == 0 && hotkeys_press == 1 &&
            resume_held == GRACEUI_OK && games_before && games_held && !games_after && games_messages == 2 &&
            games_press == 0 && !fresh_read && fresh_press == 1,
        "hotkey pause: a press under way kept whole",
        "the hotkey's press, paused while held: DirectInput %s it, %d message(s) reached the game, %u press(es) "
        "counted; the game's press, resumed while held: DirectInput %s it before, %s it after, %s it released, %d of "
        "its 2 messages reached the game, %u press(es) counted; a fresh press then: DirectInput %s it, %u counted",
        hotkeys_held ? "READ" : "did not read", hotkeys_messages, hotkeys_press, games_before ? "read" : "DID NOT READ",
        games_held ? "read" : "DID NOT READ", games_after ? "STILL READ" : "no longer read", games_messages,
        games_press, fresh_read ? "READ" : "did not read", fresh_press);
  table->disconnect(other.answer.consumer);
  table->disconnect(mod.answer.consumer);
}

void run_display(const std::wstring& dll) {
  Game game(false, 1280, 720);
  const HWND window = game.window();
  cursor_into(window);
  GraceUi grace;
  if (!grace.load(dll)) {
    fatal("graceui.dll did not load, or lacks the test exports");
  }
  const GraceUiApi1* table = grace.table();
  if (table == nullptr) {
    fatal("no table");
  }
  // 1. Connect before the game's swap chain is bound: ui.scale and its default, no size yet. An answer of 1.0's size
  // is written no further than 1.0 reached.
  const Connected first = connect(table, request_for("display-mod", GRACEUI_VERSION_PACK(0, 2, 2), "Display mod",
                                                     "faces display"));
  GraceUiConnectRequest older_request = request_for("older-mod", GRACEUI_VERSION_PACK(0, 1, 0), "Older mod", "faces");
  GraceUiConnectAnswer older_answer{};
  older_answer.ui_scale = 7.0f;  // past a 1.0 answer's end: left alone
  older_answer.size = 32;
  const GraceUiStatus older_status = table->connect(&older_request, &older_answer);
  // An answer of 1.8's size (48 bytes) is written no further either: Plain text is past its end (D268).
  GraceUiConnectRequest request18 = request_for("mod-18", GRACEUI_VERSION_PACK(0, 2, 52), "Mod of 1.8", "display");
  GraceUiConnectAnswer answer18{};
  answer18.size = 48;
  answer18.plain_text = 7;
  const GraceUiStatus status18 = table->connect(&request18, &answer18);
  check(first.status == GRACEUI_OK && close_to(first.answer.ui_scale, 1.25f) &&
            close_to(first.answer.ui_scale_default, 1.25f) && first.answer.display_width == 0 &&
            first.answer.display_height == 0 && table->has_cap(GRACEUI_CAP_DISPLAY, std::strlen(GRACEUI_CAP_DISPLAY)) &&
            older_status == GRACEUI_OK && older_answer.ui_scale == 7.0f && GRACEUI_ABI1_MINOR >= 2u &&
            status18 == GRACEUI_OK && answer18.plain_text == 7 && close_to(answer18.ui_scale, 1.25f),
        "display: at connect",
        "ui.scale %.2f, its default %.2f, the size %ux%u (no swap chain bound yet); has_cap(\"display\") %s; a 1.0 "
        "answer's bytes past its end %s; a 1.8 answer's (Plain text) %s",
        first.answer.ui_scale, first.answer.ui_scale_default, first.answer.display_width,
        first.answer.display_height, table->has_cap(GRACEUI_CAP_DISPLAY, 7) != 0 ? "yes" : "NO",
        older_answer.ui_scale == 7.0f ? "untouched" : "WRITTEN", answer18.plain_text == 7 ? "untouched" : "WRITTEN");

  // 2. Before warm-up: a scaled face of 16 px and a plain one; nothing to poll yet.
  const std::vector<unsigned char> noto = read_file(folder_of_this_program() + L"fonts\\NotoSans-Regular.ttf");
  std::uint32_t scaled_id = 0;
  std::uint32_t plain_id = 0;
  std::uint32_t unknown_id = 0;
  const GraceUiStatus scaled_status = face_of(table, first.answer.consumer, noto, 16, GRACEUI_FACE_SCALED, scaled_id);
  const GraceUiStatus plain_status = face_of(table, first.answer.consumer, noto, 16, 0, plain_id);
  const GraceUiStatus unknown_flag = face_of(table, older_answer.consumer, noto, 16, 4u, unknown_id);
  // EB Garamond Italic from GraceUI's own fonts\ folder (D241), as a mod reads Regular there for its lines: scaled, at
  // 30 px at 1080 lines, by a mod of its own (each mod but EldenNet has two faces).
  const std::vector<unsigned char> italic = read_file(folder_of_this_program() + L"fonts\\EBGaramond-Italic.ttf");
  const Connected verse = connect(table, request_for("verse-mod", GRACEUI_VERSION_PACK(0, 2, 2), "Verse mod",
                                                     "faces display"));
  std::uint32_t italic_id = 0;
  const GraceUiStatus italic_status =
      italic.empty() ? GRACEUI_FAULT : face_of(table, verse.answer.consumer, italic, 30, GRACEUI_FACE_SCALED, italic_id);
  const std::vector<GraceUiEvent> early = displays_of(table, first.answer.consumer);
  start_host(game, grace);
  for (int i = 0; i < 150 && grace.state().atlas_generation == 0; ++i) {
    frames(game, 1);
    Sleep(20);
  }
  until_atlas(game, grace);

  // 3. After warm-up: one display event, 1280 by 720 at the default (content 720 / 1080 = 0.667), the scaled face baked
  // at 16 x 0.667 to a whole pixel (11) and the plain one at 16; a second poll finds nothing; a poll of 1.1's size never gets it.
  const std::vector<GraceUiEvent> warm = displays_of(table, first.answer.consumer);
  const std::vector<GraceUiEvent> again = displays_of(table, first.answer.consumer);
  const std::vector<GraceUiEvent> older_events = displays_of(table, older_answer.consumer, 104);
  GraceUiGlyphTable scaled_table{};
  scaled_table.size = sizeof scaled_table;
  GraceUiGlyphTable plain_table{};
  plain_table.size = sizeof plain_table;
  const GraceUiStatus scaled_glyphs = table->glyph_table(first.answer.consumer, scaled_id, &scaled_table);
  const GraceUiStatus plain_glyphs = table->glyph_table(first.answer.consumer, plain_id, &plain_table);
  const bool warm_ok = warm.size() == 1 && warm[0].display_width == 1280 && warm[0].display_height == 720 &&
                       close_to(warm[0].ui_scale, 1.25f) && close_to(warm[0].ui_scale_default, 1.25f) &&
                       close_to(warm[0].scale, 720.0f / 1080.0f * 1.25f) && close_to(warm[0].content_scale, 720.0f / 1080.0f) &&
                       close_to(warm[0].faces_scale, 720.0f / 1080.0f);
  check(scaled_status == GRACEUI_OK && plain_status == GRACEUI_OK && unknown_flag == GRACEUI_REFUSED && early.empty() &&
            warm_ok && again.empty() && older_events.empty() && scaled_glyphs == GRACEUI_OK &&
            plain_glyphs == GRACEUI_OK && std::fabs(scaled_table.pixel_height - std::round(16.0f * 720.0f / 1080.0f)) < 0.05f &&
            std::fabs(plain_table.pixel_height - 16.0f) < 0.05f,
        "display: after warm-up",
        "faces: scaled %s, plain %s, an unknown flag %s; before warm-up %s; after it: %s; again: %s; at 1.1's size: %s; "
        "the scaled face baked at %.2f px, the plain one at %.2f",
        status_name(scaled_status), status_name(plain_status), status_name(unknown_flag), display_text(early).c_str(),
        display_text(warm).c_str(), display_text(again).c_str(), display_text(older_events).c_str(),
        scaled_table.pixel_height, plain_table.pixel_height);

  GraceUiGlyphTable italic_table{};
  italic_table.size = sizeof italic_table;
  const GraceUiStatus italic_glyphs =
      italic_status == GRACEUI_OK ? table->glyph_table(verse.answer.consumer, italic_id, &italic_table) : GRACEUI_FAULT;
  check(!italic.empty() && verse.status == GRACEUI_OK && italic_status == GRACEUI_OK && italic_glyphs == GRACEUI_OK &&
            std::fabs(italic_table.pixel_height - std::round(30.0f * 720.0f / 1080.0f)) < 0.05f &&
            italic_table.glyph_count >= 95,
        "display: the italic face",
        "fonts\\EBGaramond-Italic.ttf beside graceui.dll (%zu bytes) registered as a scaled face of 30 px: %s; its glyph "
        "table %s, %u glyphs baked at %.2f px",
        italic.size(), status_name(italic_status), status_name(italic_glyphs), italic_table.glyph_count,
        italic_table.pixel_height);

  // 4. ui.scale changed in the menu (1.25 to 1.30): one event, the faces' scale as they were baked.
  press(window, VK_F5, kScanF5);
  GraceUiTestMenu menu = menu_after(game, grace, 0);
  press(window, VK_RIGHT, 0x4D);
  menu = menu_after(game, grace, menu.lists);
  press(window, VK_F5, kScanF5);
  frames(game, 3);
  std::vector<GraceUiEvent> scaled;
  for (int i = 0; i < 50 && scaled.empty(); ++i) {
    scaled = displays_of(table, first.answer.consumer);
    if (scaled.empty()) {
      frames(game, 1);
      Sleep(20);
    }
  }
  check(scaled.size() == 1 && close_to(scaled[0].ui_scale, 1.3f) && close_to(scaled[0].scale, 720.0f / 1080.0f * 1.3f) &&
            close_to(scaled[0].content_scale, 720.0f / 1080.0f * 1.3f / 1.25f) &&
            close_to(scaled[0].faces_scale, 720.0f / 1080.0f),
        "display: a new ui.scale", "→ on Menu size: %s", display_text(scaled).c_str());

  // 4b. Plain text turned on in the menu (D268): one event, with plain_text, the rest as it was. Off at connect, and
  // has_cap("plain-text").
  press(window, VK_F5, kScanF5);
  menu = menu_after(game, grace, menu.lists);
  for (int i = 0; i < 8 && std::strcmp(menu.focused, "setting:ui.menu.plain_text") != 0; ++i) {
    press(window, VK_DOWN, 0x50);
    menu = menu_after(game, grace, menu.lists);
  }
  const bool on_plain = std::strcmp(menu.focused, "setting:ui.menu.plain_text") == 0;
  press(window, VK_RETURN, 0x1C);
  for (int i = 0; i < 150 && grace.setting("ui.menu.plain_text") != "true"; ++i) {
    frames(game, 1);
    Sleep(20);
  }
  press(window, VK_F5, kScanF5);
  frames(game, 3);
  std::vector<GraceUiEvent> plain;
  for (int i = 0; i < 50 && plain.empty(); ++i) {
    plain = displays_of(table, first.answer.consumer);
    if (plain.empty()) {
      frames(game, 1);
      Sleep(20);
    }
  }
  check(first.answer.plain_text == 0 && table->has_cap(GRACEUI_CAP_PLAIN_TEXT, std::strlen(GRACEUI_CAP_PLAIN_TEXT)) != 0 &&
            on_plain && plain.size() == 1 && plain[0].plain_text == 1 && close_to(plain[0].ui_scale, 1.3f) &&
            GRACEUI_ABI1_MINOR >= 9u,
        "display: Plain text for mods",
        "off at connect (%u), has_cap(\"plain-text\") %s; Enter on Plain text (%s): %s", first.answer.plain_text,
        table->has_cap(GRACEUI_CAP_PLAIN_TEXT, std::strlen(GRACEUI_CAP_PLAIN_TEXT)) != 0 ? "yes" : "NO",
        on_plain ? "found" : "NOT FOUND", display_text(plain).c_str());

  // 5. The game resizes its swap chain: one event with the new size.
  game.resize(1600, 900);
  frames(game, 3);
  std::vector<GraceUiEvent> resized;
  for (int i = 0; i < 50 && resized.empty(); ++i) {
    resized = displays_of(table, first.answer.consumer);
    if (resized.empty()) {
      frames(game, 1);
      Sleep(20);
    }
  }
  check(resized.size() == 1 && resized[0].display_width == 1600 && resized[0].display_height == 900 &&
            close_to(resized[0].scale, 900.0f / 1080.0f * 1.3f) &&
            close_to(resized[0].content_scale, 900.0f / 1080.0f * 1.3f / 1.25f),
        "display: a resize", "to 1600x900: %s", display_text(resized).c_str());

  // 6. A mod that connects now: the size in its answer, and the display at its first poll (no scaled face: 0).
  const Connected late = connect(table, request_for("late-mod", GRACEUI_VERSION_PACK(0, 2, 2), "Late mod", "display"));
  const std::vector<GraceUiEvent> late_events = displays_of(table, late.answer.consumer);
  check(late.status == GRACEUI_OK && late.answer.display_width == 1600 && late.answer.display_height == 900 &&
            close_to(late.answer.ui_scale, 1.3f) && late.answer.plain_text == 1 && late_events.size() == 1 &&
            late_events[0].faces_scale == 0.0f && late_events[0].display_width == 1600 &&
            late_events[0].plain_text == 1,
        "display: a mod that connects later",
        "its answer: %ux%u, ui.scale %.2f, Plain text %u; its first poll: %s", late.answer.display_width,
        late.answer.display_height, late.answer.ui_scale, late.answer.plain_text, display_text(late_events).c_str());
  DeleteFileW(settings_file_of(dll).c_str());  // the menu kept ui.scale: the next scenario starts from the defaults
}

// ---- A face's soft edges (ABI 1.25, D491): their glyph table beside the face's own, and words drawn with them over a
// ground as bright as a sunlit wall: dark at the letters, and no step on the way out.

// Text as a mod lays it out from a glyph table: quads of the shared atlas, the pen at (x, y) at the top of the line. The
// room its pairs need, and fi and fl joined, unless `apart` is off (ABI 1.26, D493).
struct AtlasText {
  std::vector<GraceUiDrawVert> vertices;
  std::vector<std::uint16_t> indices;
  std::uint32_t others = 0;  // every second character's colour, if not 0

  void line(const GraceUiGlyphTable& face, const char* text, float x, float y, float scale, std::uint32_t first_colour,
            float tracking = 0.0f, bool apart = true) {
    for (const char* c = text; *c != '\0'; ++c) {
      const std::uint32_t colour = others != 0 && (c - text) % 2 != 0 ? others : first_colour;
      auto point = static_cast<std::uint32_t>(*c);
      const GraceUiPair* pair = apart ? graceui::glyph_pair(face, point, static_cast<std::uint32_t>(c[1])) : nullptr;
      if (pair != nullptr && pair->joined != 0 && tracking <= 0.0f) {
        point = pair->joined;
        ++c;
        pair = graceui::glyph_pair(face, point, static_cast<std::uint32_t>(c[1]));
      }
      const GraceUiGlyph* const end = face.glyphs + face.glyph_count;
      const GraceUiGlyph* const glyph =
          std::lower_bound(face.glyphs, end, point, [](const GraceUiGlyph& g, std::uint32_t code_point) {
            return g.code_point < code_point;
          });
      if (glyph == end || glyph->code_point != point) {
        continue;
      }
      if (glyph->x1 > glyph->x0) {
        const auto first = static_cast<std::uint16_t>(vertices.size());
        const float x0 = x + glyph->x0 * scale;
        const float y0 = y + glyph->y0 * scale;
        const float x1 = x + glyph->x1 * scale;
        const float y1 = y + glyph->y1 * scale;
        vertices.push_back({x0, y0, glyph->u0, glyph->v0, colour});
        vertices.push_back({x1, y0, glyph->u1, glyph->v0, colour});
        vertices.push_back({x1, y1, glyph->u1, glyph->v1, colour});
        vertices.push_back({x0, y1, glyph->u0, glyph->v1, colour});
        for (const int corner : {0, 1, 2, 0, 2, 3}) {
          indices.push_back(static_cast<std::uint16_t>(first + corner));
        }
      }
      x += glyph->advance * scale + tracking;
      if (pair != nullptr) {
        x += std::max(0.0f, pair->room * scale - tracking);
      }
    }
  }

  GraceUiStatus submit(const GraceUiApi1* table, GraceUiConsumer me, std::uint64_t panel, const GraceUiGlyphTable& face,
                       float width, float height) const {
    GraceUiDrawCommand command{};
    command.clip_x1 = width;
    command.clip_y1 = height;
    command.texture = face.atlas;
    command.vertex_count = static_cast<std::uint32_t>(vertices.size());
    command.index_count = static_cast<std::uint32_t>(indices.size());
    GraceUiDrawList list{};
    list.size = sizeof list;
    list.vertex_count = command.vertex_count;
    list.index_count = command.index_count;
    list.command_count = 1;
    list.command_size = sizeof command;
    list.vertices = vertices.data();
    list.indices = indices.data();
    list.commands = &command;
    list.atlas_generation = face.generation;
    return table->submit(me, panel, &list);
  }
};

void run_face_edges(const std::wstring& dll) {
  Game game(false, 1920, 1080);
  cursor_into(game.window());
  GraceUi grace;
  if (!grace.load(dll)) {
    fatal("graceui.dll did not load, or lacks the test exports");
  }
  const GraceUiApi1* table = grace.table();
  if (table == nullptr) {
    fatal("no table");
  }
  // 1. Before warm-up: a scaled face of 52 px with edges, as words over the game are drawn from, and one without.
  const Connected mod = connect(table, request_for("edge-mod", GRACEUI_VERSION_PACK(0, 2, 181), "Edge mod",
                                                   "faces panels display"));
  const GraceUiConsumer me = mod.answer.consumer;
  const std::vector<unsigned char> bold = read_file(folder_of_this_program() + L"fonts\\EBGaramond-SemiBold.ttf");
  std::uint32_t edged_id = 0;
  std::uint32_t plain_id = 0;
  const GraceUiStatus edged_status =
      bold.empty() ? GRACEUI_FAULT : face_of(table, me, bold, 52, GRACEUI_FACE_SCALED | GRACEUI_FACE_EDGE, edged_id);
  const GraceUiStatus plain_status = bold.empty() ? GRACEUI_FAULT : face_of(table, me, bold, 26, 0, plain_id);
  // Another mod, with the same lettering in its lighter cut, so that the two can be compared.
  const Connected light_mod = connect(table, request_for("thin-mod", GRACEUI_VERSION_PACK(0, 2, 181), "Thin mod",
                                                         "faces panels display"));
  const GraceUiConsumer other = light_mod.answer.consumer;
  const std::vector<unsigned char> regular = read_file(folder_of_this_program() + L"fonts\\EBGaramond-Regular.ttf");
  std::uint32_t thin_id = 0;
  const GraceUiStatus thin_status =
      regular.empty() ? GRACEUI_FAULT
                      : face_of(table, other, regular, 52, GRACEUI_FACE_SCALED | GRACEUI_FACE_EDGE, thin_id);
  constexpr float kWidth = 850.0f;
  constexpr float kHeight = 520.0f;
  GraceUiPanelDesc desc{};
  desc.size = sizeof desc;
  desc.layer = GRACEUI_LAYER_HUD;
  desc.anchor = GRACEUI_ANCHOR_TOP_LEFT;
  desc.x = 100.0f;
  desc.y = 300.0f;
  desc.width = kWidth;
  desc.height = kHeight;
  std::uint64_t panel = 0;
  const GraceUiStatus panel_status = table->create_panel(me, &desc, &panel);
  desc.x += kWidth;
  std::uint64_t thin_panel = 0;
  const GraceUiStatus thin_panel_status = table->create_panel(other, &desc, &thin_panel);
  start_host(game, grace);
  for (int i = 0; i < 300 && grace.state().atlas_generation == 0; ++i) {
    frames(game, 1);
    Sleep(20);
  }
  until_atlas(game, grace);

  // 2. The two tables: the same glyphs, advances and measures, each edge's quad round its glyph's by 0.16 of the height
  // or a little more; none for the face without the flag, or for an id that is no face's.
  const auto table_of = [&](std::uint32_t id, GraceUiGlyphTable& out) {
    out = GraceUiGlyphTable{};
    out.size = sizeof out;
    return table->glyph_table(me, id, &out);
  };
  GraceUiGlyphTable face{};
  GraceUiGlyphTable edge{};
  GraceUiGlyphTable none{};
  const GraceUiStatus face_glyphs = table_of(edged_id, face);
  const GraceUiStatus edge_glyphs = table_of(GRACEUI_FACE_EDGES_OF(edged_id), edge);
  const GraceUiStatus plain_edges = table_of(GRACEUI_FACE_EDGES_OF(plain_id), none);
  const GraceUiStatus no_edges = table_of(GRACEUI_FACE_EDGES_OF(9999u), none);
  bool paired = face_glyphs == GRACEUI_OK && edge_glyphs == GRACEUI_OK && face.glyph_count == edge.glyph_count &&
                face.glyph_count >= 95 && face.pixel_height == edge.pixel_height && face.ascent == edge.ascent &&
                face.descent == edge.descent && face.generation == edge.generation && face.atlas == edge.atlas &&
                edge.face_id == GRACEUI_FACE_EDGES_OF(edged_id);
  std::uint32_t drawn = 0;
  for (std::uint32_t i = 0; paired && i < face.glyph_count; ++i) {
    const GraceUiGlyph& g = face.glyphs[i];
    const GraceUiGlyph& e = edge.glyphs[i];
    paired = g.code_point == e.code_point && g.advance == e.advance;
    if (g.x1 <= g.x0) {
      paired = paired && e.x1 <= e.x0;
      continue;
    }
    ++drawn;
    const float reach = 0.16f * face.pixel_height;
    const float slack = 4.0f * face.pixel_height / 32.0f;
    paired = paired && g.x0 - e.x0 >= reach && g.x0 - e.x0 <= reach + slack && e.x1 - g.x1 >= reach &&
             e.x1 - g.x1 <= reach + slack && g.y0 - e.y0 >= reach && g.y0 - e.y0 <= reach + slack &&
             e.y1 - g.y1 >= reach && e.y1 - g.y1 <= reach + slack && e.u1 > e.u0 && e.v1 > e.v0;
  }
  const GraceUiTestState state = grace.state();
  check(table->has_cap(GRACEUI_CAP_FACE_EDGES, std::strlen(GRACEUI_CAP_FACE_EDGES)) == 1 && edged_status == GRACEUI_OK &&
            plain_status == GRACEUI_OK && panel_status == GRACEUI_OK && paired && plain_edges == GRACEUI_REFUSED &&
            no_edges == GRACEUI_REFUSED && state.faces_baked == 4 && thin_status == GRACEUI_OK &&
            thin_panel_status == GRACEUI_OK &&
            grace.logged("the atlas holds the soft edges of 2 of the mods' faces"),
        "face edges: their table",
        "the face %s, one without the flag %s; the edges' table %s: %u glyphs for %u, %u drawn, %s; for the face without "
        "them %s, for no face %s; %u faces counted in an atlas of %ux%u",
        status_name(edged_status), status_name(plain_status), status_name(edge_glyphs), edge.glyph_count,
        face.glyph_count, drawn, paired ? "each round its glyph's quad" : "NOT PAIRED", status_name(plain_edges),
        status_name(no_edges), state.faces_baked, state.atlas_width, state.atlas_height);
  if (!paired) {
    grace.print_log();
    return;
  }

  // 3. A capital I alone, twice as large as the face is baked, over a ground as bright as a sunlit wall: from its stem
  // outwards the ground is darkest at the letter and comes back evenly, to the ground itself where the edge ends.
  constexpr Colour kWall{186, 126, 102};
  const std::uint32_t ink = packed(Colour{232, 226, 208});
  const std::uint32_t gold = packed(Colour{200, 178, 122});
  const std::uint32_t black = 0xCC000000u;  // an alpha of 0.8
  const float twice = 104.0f / face.pixel_height;
  AtlasText alone;
  alone.line(edge, "I", 200.0f, 200.0f, twice, black);
  alone.line(face, "I", 200.0f, 200.0f, twice, ink);
  const GraceUiStatus alone_status = alone.submit(table, me, panel, face, kWidth, kHeight);
  table->show_panel(me, panel);
  frames(game, 4);
  const Frame lone = game.frame_and_read(kWall, PresentWith::present);
  const auto light = [](std::uint32_t c) {
    return static_cast<int>((299 * (c & 0xFF) + 587 * ((c >> 8) & 0xFF) + 114 * ((c >> 16) & 0xFF)) / 1000);
  };
  const UINT row = static_cast<UINT>(300.0f + 200.0f + (face.ascent - 0.33f * face.pixel_height) * twice);
  const int wall = light(packed(kWall));
  UINT stem = 300;
  while (stem < 500 && light(lone.at(stem, row)) < 215) {
    ++stem;  // the first column of the stem's own ink
  }
  UINT dark = stem;
  while (dark > 300 && light(lone.at(dark - 1, row)) < light(lone.at(dark, row))) {
    --dark;  // past the ink's own soft side, to the darkest
  }
  const int darkest = light(lone.at(dark, row));
  int back = 0;   // the most it went back on the way out
  int step = 0;   // its largest step
  UINT end = dark;
  for (UINT x = dark; x > 200 && end == dark; --x) {
    const int here = light(lone.at(x, row));
    const int next = light(lone.at(x - 1, row));
    back = std::max(back, here - next);
    step = std::max(step, next - here);
    if (std::abs(next - wall) <= 1) {
      end = x - 1;
    }
  }
  const float reach = 0.16f * 104.0f;
  check(alone_status == GRACEUI_OK && stem < 500 && stem > 300 && darkest * 100 < wall * 40 && back <= 1 &&
            step * 100 <= (wall - darkest) * 20 && static_cast<float>(dark - end) > reach * 0.6f &&
            static_cast<float>(stem - end) < reach + 6.0f,
        "face edges: even",
        "a capital I of 104 px (%s) over a ground of light %d: beside its ink %d, back to the ground over %u px (the "
        "edge's reach %.1f), the largest step from one pixel to the next %d, and %d the other way",
        status_name(alone_status), wall, darkest, dark - end, reach, step, back);

  // 4. Letters and signs that reach into each other by their advances alone stand apart (ABI 1.26, D493): the first in
  // red and the second in blue, no pixel holds much of both and none of the one stands beside one of the other, at the
  // size the face is baked at and at half of it, in both cuts; without the room most of them meet. And fl is the font's
  // own joined letter.
  GraceUiGlyphTable thin{};
  GraceUiGlyphTable thin_edge{};
  thin.size = thin_edge.size = sizeof thin;
  const bool thin_there = table->glyph_table(other, thin_id, &thin) == GRACEUI_OK &&
                          table->glyph_table(other, GRACEUI_FACE_EDGES_OF(thin_id), &thin_edge) == GRACEUI_OK;
  constexpr const char* kPairs[] = {"f!", "f?", "f)", "f]", "f'", "fb", "fh", "fk", "Qg"};
  constexpr float kCell = 90.0f;
  const auto lay_pairs = [&](const GraceUiGlyphTable& letters, bool apart) {
    AtlasText out;
    out.others = packed(Colour{0, 0, 255});
    for (std::size_t i = 0; i < std::size(kPairs); ++i) {
      for (const float size : {52.0f, 26.0f}) {
        out.line(letters, kPairs[i], 20.0f + kCell * static_cast<float>(i), size > 30.0f ? 20.0f : 120.0f,
                 size / letters.pixel_height, packed(Colour{255, 0, 0}), 0.0f, apart);
      }
    }
    return out;
  };
  const auto meet = [](const Frame& frame, UINT left, UINT top, UINT wide, UINT high) {
    const auto red = [&](UINT x, UINT y) { return frame.at(x, y) & 0xFF; };
    const auto blue = [&](UINT x, UINT y) { return (frame.at(x, y) >> 16) & 0xFF; };
    for (UINT y = top; y < top + high; ++y) {
      for (UINT x = left; x < left + wide; ++x) {
        if ((red(x, y) > 80 && blue(x, y) > 80) || (red(x, y) > 128 && (blue(x + 1, y) > 128 || blue(x, y + 1) > 128)) ||
            (blue(x, y) > 128 && (red(x + 1, y) > 128 || red(x, y + 1) > 128))) {
          return true;
        }
      }
    }
    return false;
  };
  std::string wrong;
  int merged = 0;  // of the pairs drawn without their room
  GraceUiStatus pairs_status = thin_there ? GRACEUI_OK : GRACEUI_FAULT;
  table->show_panel(other, thin_panel);
  for (const bool apart : {false, true}) {
    if (!thin_there || pairs_status != GRACEUI_OK) {
      break;
    }
    pairs_status = lay_pairs(face, apart).submit(table, me, panel, face, kWidth, kHeight);
    if (pairs_status == GRACEUI_OK) {
      pairs_status = lay_pairs(thin, apart).submit(table, other, thin_panel, thin, kWidth, kHeight);
    }
    frames(game, 4);
    const Frame shot = game.frame_and_read(Colour{0, 0, 0}, PresentWith::present);
    save_shot(shot, apart ? "letter-room-1920x1080.bmp" : "letter-room-none-1920x1080.bmp");
    for (const bool heavy : {true, false}) {
      for (std::size_t i = 0; i < std::size(kPairs); ++i) {
        for (const bool large : {true, false}) {
          const auto left = static_cast<UINT>(110.0f + (heavy ? 0.0f : kWidth) + kCell * static_cast<float>(i));
          if (!meet(shot, left, large ? 315u : 415u, static_cast<UINT>(kCell), large ? 80u : 45u)) {
            continue;
          }
          if (!apart) {
            ++merged;
          } else {
            wrong += std::string(wrong.empty() ? "" : ", ") + kPairs[i] + (heavy ? " SemiBold" : " Regular") +
                     (large ? " 52 px" : " 26 px");
          }
        }
      }
    }
  }
  const GraceUiPair* const fl = graceui::glyph_pair(face, 'f', 'l');
  const GraceUiPair* const fi = graceui::glyph_pair(face, 'f', 'i');
  const auto has_glyph = [&](std::uint32_t point) {
    return std::any_of(face.glyphs, face.glyphs + face.glyph_count,
                       [&](const GraceUiGlyph& g) { return g.code_point == point && g.x1 > g.x0; });
  };
  GraceUiGlyphTable older{};
  older.size = offsetof(GraceUiGlyphTable, pair_count);  // a mod built before 1.26: not a byte past its own table
  older.pair_count = 77;
  const GraceUiStatus older_status = table->glyph_table(me, edged_id, &older);
  check(pairs_status == GRACEUI_OK && wrong.empty() && merged >= 20 &&
            table->has_cap(GRACEUI_CAP_GLYPH_PAIRS, std::strlen(GRACEUI_CAP_GLYPH_PAIRS)) == 1 && face.pair_count > 0 &&
            edge.pairs == face.pairs && edge.pair_count == face.pair_count && fl != nullptr && fl->joined == 0xFB02 &&
            fi != nullptr && fi->joined == 0xFB01 && has_glyph(0xFB01) && has_glyph(0xFB02) &&
            older_status == GRACEUI_OK && older.pair_count == 77 && older.pairs == nullptr &&
            grace.logged("pairs of characters that would run into each other are set apart"),
        "letters apart",
        "%zu pairs in two cuts at two sizes (%s): %s; without their room %d of %zu do; %u pairs in the face's "
        "table, the edges' %s, fi and fl %s; an older mod's table %s",
        std::size(kPairs), status_name(pairs_status), wrong.empty() ? "none meets the other" : ("STILL MEETING: " + wrong).c_str(),
        merged, std::size(kPairs) * 4, face.pair_count, edge.pairs == face.pairs ? "the same" : "NOT THE SAME",
        fl != nullptr && fl->joined != 0 && fi != nullptr && fi->joined != 0 ? "joined" : "NOT JOINED",
        older.pair_count == 77 ? "left as long as it is" : "WRITTEN PAST ITS END");

  // 5. Words as they stand over somebody's head, near and far, with the name above them, in both cuts and on grounds of
  // every kind: for the eye.
  const auto words_in = [&](const GraceUiGlyphTable& letters, const GraceUiGlyphTable& edges) {
    AtlasText words;
    for (const bool under : {true, false}) {
      const GraceUiGlyphTable& from = under ? edges : letters;
      float y = 20.0f;
      for (const float size : {52.0f, 35.0f, 26.0f}) {
        const float scale = size / letters.pixel_height;
        words.line(from, "BRINE KEEPER", 40.0f, y, scale * 0.72f, under ? black : gold, size * 0.72f * 0.08f);
        words.line(from, "They say the river took the bridge", 40.0f, y + size * 0.86f, scale, under ? black : ink);
        words.line(from, "and kept the toll for itself!", 40.0f, y + size * 1.98f, scale, under ? black : ink);
        y += size * 3.6f;
      }
    }
    return words;
  };
  const AtlasText words = words_in(face, edge);
  const GraceUiStatus words_status = words.submit(table, me, panel, face, kWidth, kHeight);
  const GraceUiStatus thin_words =
      thin_there ? words_in(thin, thin_edge).submit(table, other, thin_panel, thin, kWidth, kHeight) : GRACEUI_FAULT;
  frames(game, 4);
  constexpr struct {
    Colour ground;
    const char* name;
  } kGrounds[] = {{kWall, "face-edges-1920x1080.bmp"},
                  {{214, 218, 224}, "face-edges-snow-1920x1080.bmp"},
                  {{24, 28, 38}, "face-edges-night-1920x1080.bmp"}};
  for (const auto& on : kGrounds) {
    save_shot(game.frame_and_read(on.ground, PresentWith::present), on.name);
  }
  check(words_status == GRACEUI_OK && thin_words == GRACEUI_OK && words.vertices.size() < 2000 && state.render_off == 0,
        "face edges: words", "three sizes of a name and two lines, %zu vertices: in SemiBold %s, in Regular %s",
        words.vertices.size(), status_name(words_status), status_name(thin_words));
  grace.print_log();
}

void run_absent() {
  GraceUiSysFound found{};
  found.size = sizeof found;
  const ULONGLONG start = GetTickCount64();
  const GraceUiApi1* api = graceui_sys_find(GRACEUI_SYS_LOAD | GRACEUI_SYS_STOP_IF_ABSENT, 30000, &found);
  const ULONGLONG took = GetTickCount64() - start;
  GraceUiSysFound without{};
  without.size = sizeof without;
  const ULONGLONG start_without = GetTickCount64();
  graceui_sys_find(GRACEUI_SYS_LOAD, 700, &without);  // without the flag: it looks until its time is up
  const ULONGLONG took_without = GetTickCount64() - start_without;
  check(api == nullptr && found.installed == 0 && found.attempts == 1 && took < 1000 && without.attempts >= 3 &&
            took_without >= 650,
        "not installed",
        "with GraceUI absent: %s, installed %u, after %u look(s) and %llu ms; without the flag, %u looks in %llu ms",
        api == nullptr ? "nothing found" : "A TABLE", found.installed, found.attempts,
        static_cast<unsigned long long>(took), without.attempts, static_cast<unsigned long long>(took_without));
}

void run_found_by_scan(const std::wstring& dll) {
  const std::wstring folder = folder_of_this_program() + L"renamed";
  CreateDirectoryW(folder.c_str(), nullptr);
  const std::wstring renamed = folder + L"\\grace-renamed.dll";
  CopyFileW(dll.c_str(), renamed.c_str(), FALSE);
  GraceUi grace;
  if (!grace.load(renamed)) {
    fatal("the renamed copy of graceui.dll did not load");
  }
  if (LoadLibraryW(example_path().c_str()) == nullptr) {
    fatal("hello-notice.dll did not load");
  }
  std::string text;
  std::uint32_t owner = 0;
  const bool seen = present_until(nullptr, kAbiColour, 10000, [&] { return example_connected(grace, text, owner); });
  check(seen && GetModuleHandleW(L"graceui.dll") == nullptr &&
            text.find("found by a scan of the loaded modules at look 1") != std::string::npos &&
            grace.state().init_threads_started == 1,
        "found by scan",
        "with no module named graceui.dll, the example %s through a copy named grace-renamed.dll; its notice: \"%s\"",
        seen ? "connected" : "DID NOT CONNECT", text.c_str());
  grace.print_log();
}

// The example loads GraceUI from GraceUI\graceui.dll in the folder of the game's executable (D70). This process runs
// from a folder of its own, which the main process made: the harness, the example and that copy.
void run_found_by_path() {
  if (LoadLibraryW(example_path().c_str()) == nullptr) {
    fatal("hello-notice.dll did not load");
  }
  HMODULE loaded = nullptr;
  present_until(nullptr, kAbiColour, 10000, [&] { return (loaded = GetModuleHandleW(L"graceui.dll")) != nullptr; });
  GraceUi grace;
  if (loaded == nullptr || !grace.attach(loaded)) {
    fatal("the example did not load GraceUI from its folder");
  }
  std::string text;
  std::uint32_t owner = 0;
  const bool seen = present_until(nullptr, kAbiColour, 10000, [&] { return example_connected(grace, text, owner); });
  wchar_t path[MAX_PATH];
  const DWORD length = GetModuleFileNameW(loaded, path, MAX_PATH);
  const std::wstring expected = folder_of_this_program() + L"GraceUI\\graceui.dll";
  const bool from_folder = length != 0 && CompareStringOrdinal(path, static_cast<int>(length), expected.c_str(),
                                                               static_cast<int>(expected.size()), TRUE) == CSTR_EQUAL;
  check(seen && from_folder && text.find("found in its own folder at look 1") != std::string::npos,
        "found by path",
        "with no copy loaded, the example loaded GraceUI\\graceui.dll from the game's folder (%s) and %s; its notice: "
        "\"%s\"",
        from_folder ? "yes" : "NO", seen ? "connected" : "DID NOT CONNECT", text.c_str());
  grace.print_log();
}

// GraceUI's folder against its graceui.toml (U9, §2.9's table, D335), from a copy of the build's GraceUI folder: whole,
// every file it lists matching, nothing is said and GraceUI › Compatibility passes its folder; half-copied, a font
// changed and NOTICE.txt gone, one notice of GraceUI's own and its Compatibility line name both by relative name,
// never a path, the changed font left out, and the log says so for each.
void run_folder_check(const std::wstring& dll, bool damaged) {
  using grace::protocol::Json;
  Game game(false);
  GraceUi grace;
  if (!grace.load(dll)) {
    fatal("graceui.dll did not load, or lacks the test exports");
  }
  (void)start_host(game, grace);
  const Json body = own_topic(game, grace, "graceui.compatibility", [](const Json& b) {
    return b.is_object() && b.contains("checks") && b["checks"].is_array() && !b["checks"].empty() &&
           b["checks"][0].value("state", "wait") != "wait";
  });
  const Json first = body.is_object() && body.contains("checks") && body["checks"].is_array() && !body["checks"].empty()
                         ? body["checks"][0]
                         : Json::object();
  const std::string state = first.value("state", "");
  const std::string detail = first.value("detail", "");
  std::string said;
  for (const GraceUiTestNotice& notice : grace.notices()) {
    if (notice.owner == 0 && std::strstr(notice.text, "GraceUI's folder") != nullptr) {
      said = notice.text;
    }
  }
  if (!damaged) {
    check(said.empty() && state == "pass" && grace.logged("graceui.toml lists outside web/ match it"),
          "a whole folder", "every file graceui.toml lists matching: no notice (%s), GraceUI › Compatibility's folder "
          "line %s (\"%s\"), and the log %s",
          said.empty() ? "none" : said.c_str(), state.c_str(), detail.c_str(),
          grace.logged("match it") ? "says they match" : "SAYS NOTHING");
    return;
  }
  const std::string expected =
      "GraceUI's folder is damaged or half-copied: NOTICE.txt and fonts/Cinzel-Bold.ttf do not match its graceui.toml, "
      "so GraceUI does not use them. Install GraceUI again.";
  const bool no_path = said.find('\\') == std::string::npos && said.find(':') == said.find(": ");
  const bool logged = grace.logged("fonts/Cinzel-Bold.ttf does not match graceui.toml") &&
                      grace.logged("NOTICE.txt does not match graceui.toml");
  check(said == expected && no_path && state == "fail" && detail == expected && logged, "a half-copied folder",
        "a font changed and NOTICE.txt gone: GraceUI's own notice \"%s\"%s; GraceUI › Compatibility's folder line %s "
        "(\"%s\"); the log names %s",
        said.c_str(), no_path ? "" : " (NAMES A PATH)", state.c_str(), detail.c_str(), logged ? "both" : "NOT BOTH");
  check(!grace.logged("Cinzel-Bold.ttf is missing or not a font"), "a half-copied folder's font",
        "the changed font is left out by the folder's check, never read as a font (%s)",
        grace.logged("Cinzel-Bold.ttf is missing or not a font") ? "IT WAS READ" : "it was not");
}

// GraceUI's folder without its fonts, as a player's was who had put a package without them in its place (D484): the menu
// cannot open, and that is said wherever they may look. The start's own notice, which has its time from the first frame
// on; a press of the menu key; GraceUI › Compatibility; and the log.
void run_no_fonts(const std::wstring& dll) {
  using grace::protocol::Json;
  Game game(false);
  const HWND window = game.window();
  GraceUi grace;
  if (!grace.load(dll)) {
    fatal("graceui.dll did not load, or lacks the test exports");
  }
  (void)start_host(game, grace);
  for (int k = 0; k < 400 && !grace.logged("the atlas holds"); ++k) {
    frames(game, 1);
    Sleep(5);
  }
  frames(game, 5);
  const auto own_notice = [&](const char* part) {
    std::string text;
    for (const GraceUiTestNotice& notice : grace.notices()) {
      if (notice.owner == 0 && std::strstr(notice.text, part) != nullptr) {
        text = notice.text;
      }
    }
    return text;
  };
  const std::string folder = own_notice("GraceUI's folder");
  const bool names_menu = folder.find("and its menu cannot open. Install GraceUI again.") != std::string::npos;
  const bool logged = grace.logged("the menu cannot open this session: fonts/NotoSans-Regular.ttf");
  check(names_menu && logged, "no fonts: the start says so", "GraceUI's own notice: \"%s\"; the log %s", folder.c_str(),
        logged ? "says it too" : "SAYS NOTHING");
  press(window, VK_F5, kScanF5);
  std::string why;
  for (int k = 0; k < 100 && why.empty(); ++k) {
    frames(game, 1);
    Sleep(5);
    why = own_notice("cannot open: its fonts are missing");
  }
  const bool shut = grace.menu().open == 0 && grace.input().holder_kind == 0;
  const bool pressed = grace.logged("the menu was asked for and did not open: its fonts are missing or damaged");
  check(!why.empty() && shut && pressed, "no fonts: a press of the menu key",
        "the menu %s; the notice: \"%s\"; the log %s", shut ? "stays shut" : "OPENED", why.c_str(),
        pressed ? "tells of the press" : "SAYS NOTHING OF IT");
  const auto line = [](const Json& body) {
    if (body.is_object() && body.contains("checks") && body["checks"].is_array()) {
      for (const Json& one : body["checks"]) {
        if (one.value("label", "") == "The menu in the game") {
          return one;
        }
      }
    }
    return Json(Json::object());
  };
  const Json body = own_topic(game, grace, "graceui.compatibility", [&](const Json& b) {
    return line(b).value("state", "wait") != "wait";
  });
  const std::string state = line(body).value("state", "");
  const std::string detail = line(body).value("detail", "");
  check(state == "fail" && detail.starts_with("GraceUI's fonts are missing or damaged, so its menu cannot open."),
        "no fonts: Compatibility", "its line on the menu: %s, \"%s\"", state.c_str(), detail.c_str());
  grace.print_log();
}

// A simulated anti-cheat hit by the module clause (D88, D133): a module of the harness's own, whose name the test build
// is told to look for, is loaded before GraceUI's first request.
void run_anti_cheat(const std::wstring& dll) {
  Game game(false);
  const HWND window = game.window();
  cursor_into(window);
  pump_messages();
  GameInput reads;
  reads.open(window);
  GraceUi grace;
  if (!grace.load(dll)) {
    fatal("graceui.dll did not load, or lacks the test exports");
  }
  grace.set_anti_cheat_names(L"grace-harness-shield", nullptr);
  if (LoadLibraryW((folder_of_this_program() + L"grace-harness-shield.dll").c_str()) == nullptr ||
      LoadLibraryW(example_path().c_str()) == nullptr) {
    fatal("grace-harness-shield.dll or hello-notice.dll did not load");
  }
  const GraceUiApi1* table = start_host(game, grace);
  std::string example_text;
  std::uint32_t example_owner = 0;
  const bool example_seen = present_until(&game, kAntiCheatColour, 10000,
                                          [&] { return example_connected(grace, example_text, example_owner); });
  GraceUiTestState state = grace.state();
  GraceUiTestInput input = grace.input();
  std::string hooks_why;
  const bool hooks_ok = hooks_as_expected(grace, 0, hooks_why);
  const std::vector<GraceUiTestNotice> notices = grace.notices();
  const bool own_notice = !notices.empty() && notices[0].owner == 0 && notices[0].tone == GRACEUI_TONE_WARNING &&
                          std::strstr(notices[0].text, "Anti-cheat is running") != nullptr;
  check(state.notice_only == 1 && state.anti_cheat == GRACEUI_TEST_ANTI_CHEAT_MODULE && hooks_ok &&
            input.input_off == 1 && own_notice && grace.logged("GraceUI shows notices only this session"),
        "anti-cheat hit",
        "a module named as the check was told: notice-only %u, by the %s clause; input off %u; the hooks as usual: %s; "
        "GraceUI's own notice: \"%s\"",
        state.notice_only, state.anti_cheat == GRACEUI_TEST_ANTI_CHEAT_MODULE ? "module" : "WRONG", input.input_off,
        hooks_why.c_str(), notices.empty() ? "" : notices[0].text);

  // connect answers inactive (anti-cheat) with a handle; notice works; nothing else does.
  const Connected banner = connect(table, request_for("abi-banner"));
  const GraceUiStatus banner_notice =
      post(table, banner.answer.consumer, "An invented banner: notices still show.", GRACEUI_TONE_DANGER, 1);
  const std::vector<GraceUiStatus> others = unbuilt_answers(table, banner.answer.consumer);
  check(banner.status == GRACEUI_INACTIVE && banner.answer.reason == GRACEUI_INACTIVE_ANTI_CHEAT &&
            banner.answer.consumer != 0 && banner_notice == GRACEUI_OK && all_answer(others, GRACEUI_INACTIVE) &&
            example_seen && graceui::Api(table).has_cap(GRACEUI_CAP_NOTICES),
        "inactive (anti-cheat)",
        "connect answered %s (reason %u) with %s handle; notice: %s; the other slots: %s; the example connected and "
        "posted \"%s\"",
        status_name(banner.status), banner.answer.reason, banner.answer.consumer != 0 ? "a" : "NO",
        status_name(banner_notice), answers_text(others).c_str(), example_text.c_str());

  // Notices only: the test panel is on, and only the notices are drawn, GraceUI's own first.
  grace.set_panel(1);
  Frame frame;
  std::string why;
  bool only = false;
  int frames_until_seen = 0;
  for (int i = 1; i <= 60 && !only; ++i) {
    frame = game.frame_and_read(kAntiCheatColour, PresentWith::present);
    only = notices_drawn(frame, kAntiCheatColour, {GRACEUI_TONE_WARNING, GRACEUI_TONE_NORMAL, GRACEUI_TONE_DANGER},
                         false, why);
    frames_until_seen = i;
  }
  for (int i = 0; i < 5 && only; ++i) {  // and so it stays: the panel never comes
    frame = game.frame_and_read(kAntiCheatColour, PresentWith::present);
    only = notices_drawn(frame, kAntiCheatColour, {GRACEUI_TONE_WARNING, GRACEUI_TONE_NORMAL, GRACEUI_TONE_DANGER},
                         false, why);
  }
  check(only, "notices only", "the test panel on, in frame %d and the five after it: %s", frames_until_seen,
        why.c_str());

  // Pure pass-through: F5 and every other key reach the game, and no holder can take input.
  g_seen = Seen{};
  cursor_into(window);
  inject_key(VK_F5, kScanF5, true);
  inject_key('A', kScanA, true);
  settle();
  const std::array<std::uint8_t, 256> keys = reads.keys();
  const bool both_read = (keys[DIK_F5] & 0x80) != 0 && (keys[DIK_A] & 0x80) != 0;
  inject_key('A', kScanA, false);
  inject_key(VK_F5, kScanF5, false);
  settle();
  const GraceUiTestAnswer refused = grace.request(1, kPanelKind, GRACEUI_TEST_WANT_ALL);
  frames(game, 3);
  input = grace.input();
  check(both_read && g_seen.key_down[VK_F5] == 1 && g_seen.key_down['A'] == 1 &&
            refused.answer == GRACEUI_TEST_NOT_NOW && refused.why == GRACEUI_TEST_NOT_NOW_NOT_READY &&
            input.holder_owner == 0,
        "pure pass-through",
        "DirectInput read F5 and A %s; the window got F5 %d and A %d times; a holder's request answered %u (why %u), "
        "and nobody holds input",
        both_read ? "down" : "NOT DOWN", g_seen.key_down[VK_F5], g_seen.key_down['A'], refused.answer, refused.why);
  state = grace.state();
  check(state.render_off == 0 && state.frames_drawn > 0, "notice-only render path",
        "on after every check; %llu frames drawn", static_cast<unsigned long long>(state.frames_drawn));
  grace.print_log();
}

// A simulated anti-cheat hit by the parent clause: this process's parent is the harness's main process, whose image
// name the test build is told to look for.
void run_anti_cheat_parent(const std::wstring& dll) {
  GraceUi grace;
  if (!grace.load(dll)) {
    fatal("graceui.dll did not load, or lacks the test exports");
  }
  grace.set_anti_cheat_names(nullptr, L"grace-harness.exe");
  const GraceUiApi1* table = grace.table();
  const GraceUiTestState state = grace.state();
  const Connected banner = table != nullptr ? connect(table, request_for("abi-banner")) : Connected{};
  const GraceUiStatus noticed =
      table != nullptr ? post(table, banner.answer.consumer, "Notices still show.", GRACEUI_TONE_DANGER, 1)
                       : GRACEUI_FAULT;
  check(table != nullptr && state.notice_only == 1 && state.anti_cheat == GRACEUI_TEST_ANTI_CHEAT_PARENT &&
            banner.status == GRACEUI_INACTIVE && banner.answer.reason == GRACEUI_INACTIVE_ANTI_CHEAT &&
            noticed == GRACEUI_OK,
        "anti-cheat parent",
        "started by a process named as the check was told: notice-only %u, by the %s clause; connect answered %s "
        "(reason %u); notice: %s",
        state.notice_only, state.anti_cheat == GRACEUI_TEST_ANTI_CHEAT_PARENT ? "parent" : "WRONG",
        status_name(banner.status), banner.answer.reason, status_name(noticed));
  grace.print_log();
}

// A list of the modules Windows refuses (D401): for a moment, as it can while a module loads, and it is asked for
// again; or for good, and GraceUI keeps to its notices, for it could not rule an anti-cheat out.
void run_anti_cheat_refused(const std::wstring& dll, bool for_good) {
  GraceUi grace;
  if (!grace.load(dll)) {
    fatal("graceui.dll did not load, or lacks the test exports");
  }
  grace.refuse_module_lists(for_good ? UINT32_MAX : 5);
  const DWORD start = GetTickCount();
  const GraceUiApi1* table = grace.table();
  const DWORD took = GetTickCount() - start;
  const GraceUiTestState state = grace.state();
  const std::vector<GraceUiTestNotice> notices = grace.notices();
  const bool said = !notices.empty() && notices[0].owner == 0 && notices[0].tone == GRACEUI_TONE_WARNING &&
                    std::strstr(notices[0].text, "could not check for anti-cheat") != nullptr;
  const Connected mod = table != nullptr ? connect(table, request_for("abi-banner")) : Connected{};
  const bool logged = grace.logged("could not list the process's modules (error 299)");
  const bool kept_off = state.notice_only == 1 && state.anti_cheat == GRACEUI_TEST_ANTI_CHEAT_UNKNOWN && said &&
                        logged && mod.status == GRACEUI_INACTIVE &&
                        mod.answer.reason == GRACEUI_INACTIVE_ANTI_CHEAT && took >= 200;
  const bool went_on = state.notice_only == 0 && state.anti_cheat == GRACEUI_TEST_ANTI_CHEAT_NONE && !said && !logged &&
                       mod.status == GRACEUI_OK && took >= 50;
  check(table != nullptr && (for_good ? kept_off : went_on),
        for_good ? "anti-cheat not ruled out" : "anti-cheat asked again",
        "the module list refused %s: the first request took %lu ms, notice-only %u (clause %u), connect answered %s; "
        "GraceUI's own notice: \"%s\"",
        for_good ? "every time" : "5 times", static_cast<unsigned long>(took), state.notice_only, state.anti_cheat,
        status_name(mod.status), notices.empty() ? "" : notices[0].text);
  grace.print_log();
}

std::wstring this_program() {
  wchar_t program[MAX_PATH];
  const DWORD length = GetModuleFileNameW(nullptr, program, MAX_PATH);
  return std::wstring(program, length);
}

// Runs `program` (this one, unless named) for one scenario, in a process of its own; answers its exit code.
int run_child(const std::wstring& dll, const wchar_t* scenario, std::wstring program) {
  std::wstring command = L"\"" + program + L"\" --dll \"" + dll + L"\" --scenario " + scenario;
  STARTUPINFOW startup{};
  startup.cb = sizeof startup;
  PROCESS_INFORMATION process{};
  if (!CreateProcessW(program.c_str(), command.data(), nullptr, nullptr, TRUE, 0, nullptr, nullptr, &startup,
                      &process)) {
    return -1;
  }
  WaitForSingleObject(process.hProcess, 300000);
  DWORD code = 1;
  GetExitCodeProcess(process.hProcess, &code);
  CloseHandle(process.hThread);
  CloseHandle(process.hProcess);
  return static_cast<int>(code);
}

// ---- D473: nothing kept from what is over. The same round played again and again, and the blocks GraceUI holds (the
// test build's heap guard counts them, D235) read at rest after each: the menu opened, paged through and closed; a
// browser that loads the page, joins, watches every topic and goes; a mod's states, a notice and a quick list. A long
// session is then as light as a short one (EldenNet's soak of 2026-12-25 grew by a megabyte an hour, over both DLLs).

struct Held {
  std::uint64_t blocks = 0;
  std::uint64_t bytes = 0;
};

// The least held over a third of a second of the game's frames: GraceUI's threads work a little now and then.
Held held_at_rest(Game& game, const GraceUi& grace) {
  frames(game, 5);
  Sleep(150);
  Held least{UINT64_MAX, UINT64_MAX};
  for (int i = 0; i < 20; ++i) {
    frames(game, 1);
    Sleep(15);
    if (const GraceUiTestHeapGuard now = grace.heap_guard(); now.stats_read == 1 && now.live_blocks < least.blocks) {
      least = {now.live_blocks, now.live_bytes};
    }
  }
  return least;
}

// Who made the blocks held since block `after`, the commonest first: size, how many, and the makers' places in the DLL.
void tell_makers(const GraceUi& grace, std::uint64_t after, const std::wstring& dll) {
  std::vector<GraceUiTestHeapFound> held(256);
  held.resize(grace.heap_guard_held(after, held.data(), static_cast<std::uint32_t>(held.size())));
  // SAFETY: the module's base as a number, taken from an address in it for the log.
  const auto base = reinterpret_cast<std::uintptr_t>(GetModuleHandleW(dll.c_str()));
  std::map<std::string, int> makers;
  for (const GraceUiTestHeapFound& block : held) {
    char line[160];
    std::snprintf(line, sizeof line, "%llu bytes by +0x%llx, +0x%llx, +0x%llx", static_cast<unsigned long long>(block.size),
                  static_cast<unsigned long long>(block.maker[0] - base),
                  static_cast<unsigned long long>(block.maker[1] - base),
                  static_cast<unsigned long long>(block.maker[2] - base));
    ++makers[line];
  }
  std::vector<std::pair<int, std::string>> order;
  for (const auto& [line, count] : makers) {
    order.emplace_back(count, line);
  }
  std::sort(order.rbegin(), order.rend());
  for (std::size_t i = 0; i < order.size() && i < 12; ++i) {
    std::printf("  held since: %d of %s\n", order[i].first, order[i].second.c_str());
  }
}

void run_nothing_kept(const std::wstring& dll) {
  namespace io = grace::serve::iotest;
  using grace::protocol::Json;
  SetEnvironmentVariableW(L"GRACEUI_TEST_HEAP_GUARD", L"on");  // it counts the blocks; a full run has it off
  Game game(false, 1280, 720);
  const HWND window = game.window();
  cursor_into(window);
  GraceUi grace;
  if (!grace.load(dll)) {
    fatal("graceui.dll did not load, or lacks the test exports");
  }
  const GraceUiApi1* table = start_host(game, grace);
  until_atlas(game, grace);
  const Connected demo = connect(table, request_for("demo", GRACEUI_VERSION_PACK(0, 1, 0), "The demo space", "notices"));
  register_browser_demo(table, demo.answer.consumer);
  const GraceUiConsumer mod = demo.answer.consumer;
  for (int i = 0; i < 150 && grace.server().running == 0; ++i) {
    frames(game, 1);
    Sleep(20);
  }
  io::start_client_network();
  const auto port = static_cast<std::uint16_t>(grace.server().port);
  std::uint64_t rev = 0;
  const auto polled = [&] {  // the mod takes what waits for it, as every mod does
    for (int i = 0; i < 400 && poll_space(table, mod).kind != GRACEUI_EVENT_NONE; ++i) {
    }
  };
  const auto menu = [&] {
    press(window, VK_F5, kScanF5);
    menu_after(game, grace, 0);
    for (int i = 0; i < 20; ++i) {  // every page of both spaces
      const std::uint64_t lists = grace.menu().lists;
      press(window, VK_NEXT, 0x51);
      menu_after(game, grace, lists);
    }
    press(window, VK_F5, kScanF5);
    for (int i = 0; i < 100 && grace.menu().open != 0; ++i) {
      frames(game, 1);
      Sleep(10);
    }
    polled();
  };
  int joins = 0;
  int states = 0;
  const auto browser = [&] {
    const std::string cookie = io::cookie_from(io::request(port, io::page_load(port)));
    const std::string ticket = cookie.empty() ? std::string() : io::fetch_ticket(port, cookie);
    io::WsClient view;
    if (ticket.empty() || !view.join(port, cookie, ticket)) {
      return;
    }
    ++joins;
    std::uint32_t id = 0;
    for (const char* own : {"graceui.mods", "graceui.log", "graceui.compatibility", "graceui.hotkeys", "graceui.about"}) {
      view.send_json({{"v", 1}, {"t", "sub"}, {"space", "graceui"}, {"id", ++id}, {"topic", own}});
      states += view.next_of("state", std::chrono::milliseconds(2000)) ? 1 : 0;
    }
    view.send_json({{"v", 1}, {"t", "sub"}, {"space", "demo"}, {"id", ++id}, {"topic", "lantern.status"}});
    frames(game, 3);
    Sleep(60);
    polled();
  };
  const auto states_and_notice = [&] {
    for (int i = 0; i < 10; ++i) {
      ++rev;
      publish_state(table, mod, "lantern.status", rev,
                    R"({"sentence":"The lamps burn, round )" + std::to_string(rev % 10) + R"(."})");
      publish_state(table, mod, "lantern.lamp/round-" + std::to_string(rev), rev, R"({"name":"A lamp of one round"})");
      frames(game, 1);
      Sleep(5);
    }
    post(table, mod, "The lamps are lit.", GRACEUI_TONE_NORMAL, 0, 1000);
    frames(game, 5);
    Sleep(1100);
    frames(game, 5);
    polled();
  };
  // The Log page keeps the last 500 lines (D328): filled first, by mods that say all they may at once, so that a line
  // more takes the place of one.
  int lines = 0;
  for (int i = 0; i < 40 && lines < 560; ++i) {
    const std::string id = "teller-" + std::to_string(i);
    const Connected teller = connect(table, request_for(id.c_str()));
    for (int k = 0; k < 64; ++k) {
      const std::string line = "an invented line of the keepers' book, number " + std::to_string(lines);
      if (table->log(teller.answer.consumer, GRACEUI_LOG_INFO, line.data(), line.size()) != GRACEUI_OK) {
        break;
      }
      ++lines;
      if (lines % 16 == 0) {  // GraceUI's own ring holds 64 until its thread has read them
        frames(game, 1);
        Sleep(60);
      }
    }
  }
  struct Round {
    const char* name;
    std::function<void()> play;
    int before;  // rounds before the first reading: caches and rings fill
    int rounds;
  };
  for (const Round& round : {Round{"nothing kept: the menu paged through", menu, 2, 3},
                             Round{"nothing kept: a browser's visits", browser, 3, 8},
                             Round{"nothing kept: a mod's states and a notice", states_and_notice, 1, 3}}) {
    for (int i = 0; i < round.before; ++i) {
      round.play();
    }
    const Held first = held_at_rest(game, grace);
    const std::uint64_t made = grace.heap_guard().made;
    std::string each;
    Held last = first;
    for (int i = 0; i < round.rounds; ++i) {
      round.play();
      const Held now = held_at_rest(game, grace);
      each += (each.empty() ? "" : " ") + std::to_string(static_cast<long long>(now.blocks) - static_cast<long long>(last.blocks));
      last = now;
    }
    const long long blocks = static_cast<long long>(last.blocks) - static_cast<long long>(first.blocks);
    const long long bytes = static_cast<long long>(last.bytes) - static_cast<long long>(first.bytes);
    check(grace.heap_guard().on == 1 && first.blocks > 1000 && first.blocks != UINT64_MAX && blocks < round.rounds,
          round.name, "%d rounds: %lld blocks more (%lld bytes) of %llu; round by round %s", round.rounds,
          blocks, bytes, static_cast<unsigned long long>(first.blocks), each.c_str());
    if (blocks >= round.rounds) {
      tell_makers(grace, made, dll);
    }
  }
  std::printf("%d lines in the log first; %d browser visits, %d of GraceUI's states read\n", lines, joins, states);
  grace.print_log();
}

// ---- D470: the process's end. Windows stops every other thread where it stands, then tells each DLL. A file that a
// thread of GraceUI's was just opening is half made then, and the C++ runtime inside graceui.dll, closing its files,
// took that for a fault: the game, closed as usual, ended as if it had crashed (0xC0000409). GraceUI's own entry
// (entry.cpp) leaves the runtime out at the process's end.

constexpr DWORD kEndsWith = 7;   // what each process says it ends with
constexpr int kEnds = 40;        // how many: before entry.cpp, more than half of them ended in the fault

void run_process_end_child(const std::wstring& dll) {
  GraceUi grace;
  if (!grace.load(dll)) {
    fatal("graceui.dll did not load, or lacks the test exports");
  }
  if (grace.open_files(dll.c_str()) != 1) {
    fatal("no thread opens files");
  }
  Sleep(20);
  ExitProcess(kEndsWith);
}

void run_process_end(const std::wstring& dll) {
  int others = 0;
  DWORD other = 0;
  std::fflush(stdout);
  for (int i = 0; i < kEnds; ++i) {
    const auto status = static_cast<DWORD>(run_child(dll, L"process-end-child", this_program()));
    if (status != kEndsWith) {
      ++others;
      other = status;
    }
  }
  check(others == 0, "process end: with a file half opened, the process ends as it says",
        "%d of %d processes ended with another code%s%#lx", others, kEnds, others == 0 ? "; " : ", the last ",
        static_cast<unsigned long>(others == 0 ? kEndsWith : other));
}

// ---- D283: the fourth example mod, hello-space: a space of its own, its pages compiled from its space.toml by
// GraceUI's page tool at its build, in both views. Its count's step is changed in the in-game menu, its count in the
// browser; it refuses in its own words a step out of its bounds, and its log keeps each change.

std::wstring hello_space_path() { return folder_of_this_program() + L"hello-space.dll"; }

void run_hello_space(const std::wstring& dll) {
  namespace io = grace::serve::iotest;
  using grace::protocol::Json;
  DeleteFileW(settings_file_of(dll).c_str());  // GraceUI's own settings as a first session's
  Game game(false, 1920, 1080);
  const HWND window = game.window();
  cursor_into(window);
  GraceUi grace;
  if (!grace.load(dll)) {
    fatal("graceui.dll did not load, or lacks the test exports");
  }
  start_host(game, grace);
  until_atlas(game, grace);

  // 1. The example, loaded once the hooks are in, finds GraceUI, connects and registers its space for both views:
  // GraceUI's server starts for it.
  if (LoadLibraryW(hello_space_path().c_str()) == nullptr) {
    fatal("hello-space.dll did not load");
  }
  bool connected = false;
  GraceUiTestServer server = grace.server();
  // (A port the scenario before still held for a moment is tried again by GraceUI, seconds later.)
  for (int i = 0; i < 1000 && !(connected && server.running == 1 && server.spaces == 1); ++i) {
    frames(game, 1);
    Sleep(20);
    for (const GraceUiTestConsumer& consumer : grace.consumers()) {
      connected = connected || std::string_view(consumer.id) == HELLO_SPACE_ID;
    }
    server = grace.server();
  }
  check(connected && server.running == 1 && server.spaces == 1, "hello-space: connects and registers its space",
        "the example %s; the server %s on port %u with %u space(s)", connected ? "connected" : "DID NOT CONNECT",
        server.running != 0 ? "runs" : "DOES NOT RUN", server.port, server.spaces);
  if (!connected || server.running == 0) {
    grace.print_log();
    return;
  }

  // 2. F5 opens the menu on its page; the mod builds its status once the menu watches it, and the page draws it.
  press(window, VK_F5, kScanF5);
  GraceUiTestMenu menu = menu_after(game, grace, 0);
  const bool first = until_shows(game, grace, HELLO_SPACE_FIRST_SENTENCE);
  menu = grace.menu();
  check(menu.open == 1 && std::strcmp(menu.page, HELLO_SPACE_PAGE) == 0 && first && menu_says(grace, "None yet"),
        "hello-space: its page in game", "F5: the menu %s on %s; its status %s", menu.open == 1 ? "open" : "NOT OPEN",
        menu.page, first ? "drawn" : "NOT DRAWN");

  // 3. In game, → on Step: the mod takes the game's settings.set, checks it and keeps it, and its sentence follows.
  const bool on_step = down_to(game, grace, window, "setting:" HELLO_SPACE_STEP);
  const std::uint64_t lists = grace.menu().lists;
  press(window, VK_RIGHT, 0x4D);
  menu_after(game, grace, lists);
  const bool stepped = until_shows(game, grace, "Add puts 2 on it.");
  check(on_step && stepped, "hello-space: its setting changed in game",
        "↓ to Step %s; →: the mod's sentence %s", on_step ? "focused" : "NOT FOCUSED",
        stepped ? "says \"Add puts 2 on it.\"" : "DID NOT FOLLOW");
  press(window, VK_F5, kScanF5);
  faded_out(game, grace);

  // 4. The browser: its status as the game left it; Add, as the mod's own command, answered and published.
  io::start_client_network();
  const auto port = static_cast<std::uint16_t>(server.port);
  const io::Reply page = io::request(port, io::page_load(port));
  const std::string cookie = io::cookie_from(page);
  const std::string ticket = cookie.empty() ? std::string() : io::fetch_ticket(port, cookie);
  io::WsClient view;
  const bool joined = !ticket.empty() && view.join(port, cookie, ticket);
  // One reader for both: until the result of command `id` (none for 0) and the status sentence `want` (none for "")
  // have come, at most 5 s. The mod publishes its status before it answers, so a state may come before its result.
  std::string sentence;  // the newest status sentence the view was sent
  const auto await = [&](int id, std::string_view want) {
    Json result;
    const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (std::chrono::steady_clock::now() < end && ((id != 0 && result.is_null()) || (!want.empty() && sentence != want))) {
      const std::optional<Json> frame = view.next_json(std::chrono::milliseconds(500));
      if (!frame || !frame->is_object()) {
        continue;
      }
      const std::string kind = frame->value("t", "");
      if (kind == "result" && frame->value("id", -1) == id) {
        result = *frame;
      } else if (kind == "state" && frame->value("topic", "") == HELLO_SPACE_STATUS && frame->contains("body") &&
                 (*frame)["body"].is_object() && (*frame)["body"].value("sentence", Json()).is_string()) {
        sentence = (*frame)["body"]["sentence"].get<std::string>();
      }
    }
    return result;
  };
  const auto member = [](const Json& result, const char* name) {  // "" for a result that never came, or has none
    return result.is_object() && result.contains(name) && result[name].is_string() ? result[name].get<std::string>()
                                                                                    : std::string();
  };
  const auto ok = [](const Json& result) { return result.is_object() && result.value("ok", false); };
  const auto words = [](const Json& result) { return result.is_null() ? std::string("NOTHING") : result.dump(); };
  if (joined) {
    view.send_json({{"v", 1}, {"t", "sub"}, {"space", HELLO_SPACE_ID}, {"id", 1}, {"topic", HELLO_SPACE_STATUS}});
  }
  const std::string want_first = "The count is 0, and nothing has changed it yet. Add puts 2 on it.";
  await(0, want_first);
  const std::string as_left = sentence;
  view.send_json({{"v", 1}, {"t", "cmd"}, {"space", HELLO_SPACE_ID}, {"id", 2}, {"name", HELLO_SPACE_ADD},
                  {"args", Json::object()}});
  const std::string want_added = "The count is 2, last changed in the browser. Add puts 2 on it.";
  const Json added = await(2, want_added);
  const std::string after_add = sentence;
  check(joined && as_left == want_first && ok(added) && after_add == want_added,
        "hello-space: its command from the browser",
        "the WebSocket %s; its status \"%s\"; Add answered %s, then \"%s\"", joined ? "joined" : "REFUSED",
        as_left.c_str(), words(added).c_str(), after_add.c_str());

  // 5. Its own refusal: a step of 11 from the browser, which GraceUI passes on, since a setting's bounds are the space's
  // to check; refused in the mod's words, the step kept. Reset with no confirm: refused by GraceUI itself, the mod never
  // hearing of it, as the page marks Reset destructive; confirmed, done.
  view.send_json({{"v", 1}, {"t", "cmd"}, {"space", HELLO_SPACE_ID}, {"id", 3}, {"name", "settings.set"},
                  {"args", {{"key", HELLO_SPACE_STEP}, {"value", 11}}}});
  const Json too_big = await(3, "");
  view.send_json({{"v", 1}, {"t", "cmd"}, {"space", HELLO_SPACE_ID}, {"id", 4}, {"name", HELLO_SPACE_RESET},
                  {"args", Json::object()}});
  const Json unconfirmed = await(4, "");
  view.send_json({{"v", 1}, {"t", "cmd"}, {"space", HELLO_SPACE_ID}, {"id", 5}, {"name", HELLO_SPACE_RESET},
                  {"args", {{"confirm", true}}}});
  const std::string want_reset = "The count is 0, last changed in the browser. Add puts 2 on it.";
  const Json reset = await(5, want_reset);
  const std::string after_reset = sentence;
  check(member(too_big, "error") == "invalid_value" && member(too_big, "detail") == HELLO_SPACE_STEP_REFUSED &&
            member(unconfirmed, "error") == "confirm_required" && unconfirmed.is_object() &&
            !unconfirmed.contains("detail") && ok(reset) && after_reset == want_reset,
        "hello-space: its own refusal, GraceUI's, then a confirmed reset",
        "a step of 11: %s; Reset with no confirm: %s; confirmed: %s, then \"%s\"", words(too_big).c_str(),
        words(unconfirmed).c_str(), words(reset).c_str(), after_reset.c_str());

  // 6. Its log, watched from the start: a line for each change, the mod's own words, as rows of its stream.
  view.send_json({{"v", 1}, {"t", "sub"}, {"space", HELLO_SPACE_ID}, {"id", 6}, {"topic", HELLO_SPACE_LOG}, {"since", 0}});
  std::vector<std::string> lines;
  const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(5);
  while (lines.size() < 2 && std::chrono::steady_clock::now() < end) {
    const std::optional<Json> rows = view.next_of("rows", std::chrono::milliseconds(500));
    if (rows && (*rows)["topic"] == HELLO_SPACE_LOG && (*rows)["rows"].is_array()) {
      for (const Json& row : (*rows)["rows"]) {
        const std::string line = row.value("line", "");
        if (std::find(lines.begin(), lines.end(), line) == lines.end()) {
          lines.push_back(line);
        }
      }
    }
  }
  std::string said;
  for (const std::string& line : lines) {
    said += (said.empty() ? "\"" : ", \"") + line + "\"";
  }
  check(lines == std::vector<std::string>{"Added 2 in the browser: 2.", "Reset in the browser."},
        "hello-space: its log", "its rows: %s", said.empty() ? "NONE" : said.c_str());
  grace.print_log();
  DeleteFileW(settings_file_of(dll).c_str());
}

// ---- S10.4.d: two example mods at once, each way round (D156): hello-notice and hello-debug-view, the one loaded
// before GraceUI and the other after it, then the other way round in a second process. The debug view is EldenNet's
// banner and F11 view in miniature: a banner notice under its own key, and a panel on its own headless Dear ImGui that
// GraceUI's hotkey F11 opens and closes, its presses taken through poll.

constexpr Colour kExamplesColour{28, 34, 30};
constexpr Colour kDebugGround{HELLO_DEBUG_GROUND_R, HELLO_DEBUG_GROUND_G, HELLO_DEBUG_GROUND_B};

std::wstring debug_view_path() { return folder_of_this_program() + L"hello-debug-view.dll"; }

// The debug view's connection and banner as GraceUI holds them ("" if it has none).
bool debug_view_connected(const GraceUi& grace, std::string& banner) {
  for (const GraceUiTestConsumer& consumer : grace.consumers()) {
    if (std::string_view(consumer.id) != HELLO_DEBUG_ID) {
      continue;
    }
    for (const GraceUiTestNotice& notice : grace.notices()) {
      if (notice.owner == consumer.owner) {
        banner = notice.text;
        return true;
      }
    }
  }
  return false;
}

void run_examples(const std::wstring& dll, bool notice_first) {
  Game game(false);
  const HWND window = game.window();
  const char* first_name = notice_first ? "hello-notice" : HELLO_DEBUG_ID;
  const char* second_name = notice_first ? HELLO_DEBUG_ID : "hello-notice";
  const std::wstring first_path = notice_first ? example_path() : debug_view_path();
  const std::wstring second_path = notice_first ? debug_view_path() : example_path();
  const auto connected = [&](const GraceUi& grace, const char* name) {
    std::string text;
    std::uint32_t owner = 0;
    return std::string_view(name) == "hello-notice" ? example_connected(grace, text, owner)
                                                    : debug_view_connected(grace, text);
  };

  // The first, loaded before GraceUI: it looks for GraceUI every 250 ms and finds it once it is loaded, and its request
  // starts the host. The second, loaded once the hooks are in, finds GraceUI at its first look.
  if (LoadLibraryW(first_path.c_str()) == nullptr) {
    fatal("the first example did not load");
  }
  present_until(&game, kExamplesColour, 600, [] { return false; });
  GraceUi grace;
  if (!grace.load(dll)) {
    fatal("graceui.dll did not load, or lacks the test exports");
  }
  const bool first_seen = present_until(&game, kExamplesColour, 10000, [&] { return connected(grace, first_name); });
  start_host(game, grace);
  if (LoadLibraryW(second_path.c_str()) == nullptr) {
    fatal("the second example did not load");
  }
  const bool second_seen = present_until(&game, kExamplesColour, 10000, [&] { return connected(grace, second_name); });
  std::string banner;
  std::string notice_text;
  std::uint32_t notice_owner = 0;
  debug_view_connected(grace, banner);
  example_connected(grace, notice_text, notice_owner);
  const std::vector<GraceUiTestConsumer> consumers = grace.consumers();
  check(first_seen && second_seen && consumers.size() == 2 && banner == HELLO_DEBUG_BANNER_CLOSED &&
            notice_text.find("GraceUI " + version_words(kBuildVersion)) != std::string::npos,
        "two examples",
        "%s, loaded before GraceUI, %s; %s, loaded after the hooks, %s; %zu mods connected; the debug view's banner "
        "\"%s\"; hello-notice's notice \"%s\"",
        first_name, first_seen ? "connected" : "DID NOT CONNECT", second_name,
        second_seen ? "connected" : "DID NOT CONNECT", consumers.size(), banner.c_str(), notice_text.c_str());

  // Both notices are drawn, and nothing else: the debug view's panel stays hidden until F11.
  Frame frame;
  std::string why;
  bool both = false;
  for (int i = 0; i < 60 && !both; ++i) {
    frame = game.frame_and_read(kExamplesColour, PresentWith::present);
    both = notices_drawn(frame, kExamplesColour, {GRACEUI_TONE_NORMAL, GRACEUI_TONE_NORMAL}, false, why);
  }
  check(both, "both notices", "the banner and hello-notice's notice, the view still closed: %s", why.c_str());

  // F11 opens the view: GraceUI's hotkey, the press kept from the game; the mod takes it through poll, shows its panel,
  // anchored at the bottom left, and replaces its banner's text in place.
  cursor_into(window);
  GameInput reads;
  reads.open(window);
  reads.keys();
  g_seen = Seen{};
  inject_key(VK_F11, 0x57, true);
  settle();
  const bool f11_read = (reads.keys()[DIK_F11] & 0x80) != 0;
  inject_key(VK_F11, 0x57, false);
  settle();
  bool opened = false;
  for (int i = 0; i < 100 && !opened; ++i) {
    frame = game.frame_and_read(kExamplesColour, PresentWith::present);
    debug_view_connected(grace, banner);
    opened = frame.height > HELLO_DEBUG_Y + 20 &&
             close_to(frame.at(HELLO_DEBUG_X + 240, frame.height - HELLO_DEBUG_Y - 10), kDebugGround, 3) &&
             banner == HELLO_DEBUG_BANNER_OPEN;
    Sleep(10);
  }
  const UINT top = frame.height - HELLO_DEBUG_Y - HELLO_DEBUG_HEIGHT;
  const int ground = count_near(frame, HELLO_DEBUG_X, top, HELLO_DEBUG_X + HELLO_DEBUG_WIDTH,
                                frame.height - HELLO_DEBUG_Y, kDebugGround, 3);
  const int ink = count_near(frame, HELLO_DEBUG_X, top, HELLO_DEBUG_X + HELLO_DEBUG_WIDTH,
                             frame.height - HELLO_DEBUG_Y, Colour{255, 255, 255}, 40);
  const bool outside_clear = close_to(frame.at(HELLO_DEBUG_X - 2, top + 10), kExamplesColour, 0) &&
                             close_to(frame.at(HELLO_DEBUG_X + 10, top - 2), kExamplesColour, 0) &&
                             close_to(frame.at(HELLO_DEBUG_X + HELLO_DEBUG_WIDTH + 1, top + 10), kExamplesColour, 0);
  const std::size_t boxes_open = notice_boxes(frame).size();
  const int f11_messages = g_seen.key_down[VK_F11] + g_seen.key_up[VK_F11];
  check(opened && ground >= HELLO_DEBUG_WIDTH * HELLO_DEBUG_HEIGHT / 2 && ink >= 100 && outside_clear &&
            boxes_open == 2 && !f11_read && f11_messages == 0,
        "debug view opened",
        "F11 injected: the game's DirectInput %s it, its messages reaching the game %d; the panel %s at the bottom "
        "left (%d pixels of its ground, %d of its text's ink, the edges outside it %s); the banner \"%s\"; %zu "
        "notices drawn",
        f11_read ? "SAW" : "did not see", f11_messages, opened ? "drawn" : "NOT DRAWN", ground, ink,
        outside_clear ? "clear" : "NOT CLEAR", banner.c_str(), boxes_open);

  // F11 again closes it: the panel gone, the banner as it was, both notices drawn and nothing else.
  g_seen = Seen{};
  inject_key(VK_F11, 0x57, true);
  settle();
  inject_key(VK_F11, 0x57, false);
  settle();
  bool closed = false;
  for (int i = 0; i < 100 && !closed; ++i) {
    frame = game.frame_and_read(kExamplesColour, PresentWith::present);
    debug_view_connected(grace, banner);
    closed = banner == HELLO_DEBUG_BANNER_CLOSED &&
             notices_drawn(frame, kExamplesColour, {GRACEUI_TONE_NORMAL, GRACEUI_TONE_NORMAL}, false, why);
    Sleep(10);
  }
  check(closed && g_seen.key_down[VK_F11] == 0, "debug view closed",
        "F11 again: the banner \"%s\"; %s; F11's messages reaching the game %d", banner.c_str(), why.c_str(),
        g_seen.key_down[VK_F11]);
  grace.print_log();
}

}  // namespace

int wmain(int argc, wchar_t** argv) {
  if (argc == 4 && std::wcscmp(argv[1], L"--opened-as-browser") == 0) {
    return opened_as_browser(argv[2], argv[3]);  // Windows started it for an address (the open-browser scenario, D492)
  }
  std::wstring dll = folder_of_this_program() + L"graceui.dll";
  std::wstring scenario;
  bool heap_guard = false;
  for (int i = 1; i + 1 < argc; i += 2) {
    if (std::wcscmp(argv[i], L"--dll") == 0) {
      dll = argv[i + 1];
    } else if (std::wcscmp(argv[i], L"--scenario") == 0) {
      scenario = argv[i + 1];
    } else if (std::wcscmp(argv[i], L"--heap-guard") == 0) {
      heap_guard = std::wcscmp(argv[i + 1], L"on") == 0;
    }
  }
  // D235: the regression run times GraceUI's warm-up, so it makes GraceUI's blocks as a release build does; with
  // --heap-guard on (the breach sweep), every scenario runs with the guard. Children inherit what the first process set.
  wchar_t inherited[8] = {};
  if (GetEnvironmentVariableW(L"GRACEUI_TEST_HEAP_GUARD", inherited, 8) == 0) {
    SetEnvironmentVariableW(L"GRACEUI_TEST_HEAP_GUARD", heap_guard ? L"on" : L"off");
  }
  if (scenario == L"two-queues") {
    std::printf("-- scenario: two direct queues\n");
    run_two_queues(dll);
  } else if (scenario == L"input") {
    std::printf("-- scenario: the input half\n");
    run_input(dll);
  } else if (scenario == L"input-ansi") {
    std::printf("-- scenario: the input half on an ANSI window\n");
    run_input_ansi(dll);
  } else if (scenario == L"abi") {
    std::printf("-- scenario: ABI 1's table, connect, notices and the example mod\n");
    run_abi(dll);
  } else if (scenario == L"panels") {
    std::printf("-- scenario: panels, draw lists, textures, faces, input through ABI 1 and providers\n");
    run_panels(dll);
  } else if (scenario == L"copies") {
    std::printf("-- scenario: two copies asked at once\n");
    run_copies(dll);
  } else if (scenario == L"menu-pad") {
    std::printf("-- scenario: the menu by pad alone (D242)\n");
    run_menu_pad(dll);
  } else if (scenario == L"copy-beside-mod") {
    std::printf("-- scenario: a mod of EldenNet's kind beside a second copy\n");
    run_copy_beside_mod(dll, false);
  } else if (scenario == L"copy-beside-mod-reversed") {
    std::printf("-- scenario: a mod of EldenNet's kind on the other copy, the game's folder's idling\n");
    run_copy_beside_mod(dll, true);
  } else if (scenario == L"found-by-scan") {
    std::printf("-- scenario: the example finds a renamed copy\n");
    run_found_by_scan(dll);
  } else if (scenario == L"found-by-path") {
    std::printf("-- scenario: the example loads GraceUI from the game's folder\n");
    run_found_by_path();
  } else if (scenario == L"no-fonts") {
    std::printf("-- scenario: GraceUI's folder without its fonts (D484)\n");
    run_no_fonts(dll);
  } else if (scenario == L"whole-folder" || scenario == L"half-copied") {
    std::printf("-- scenario: GraceUI's folder against its graceui.toml, %s (U9, D335)\n",
                scenario == L"whole-folder" ? "whole" : "half-copied");
    run_folder_check(dll, scenario == L"half-copied");
  } else if (scenario == L"anti-cheat") {
    std::printf("-- scenario: an anti-cheat hit by the module clause\n");
    run_anti_cheat(dll);
  } else if (scenario == L"anti-cheat-parent") {
    std::printf("-- scenario: an anti-cheat hit by the parent clause\n");
    run_anti_cheat_parent(dll);
  } else if (scenario == L"anti-cheat-asked-again" || scenario == L"anti-cheat-unknown") {
    std::printf("-- scenario: Windows refuses the list of the modules, %s (D401)\n",
                scenario == L"anti-cheat-unknown" ? "every time" : "5 times");
    run_anti_cheat_refused(dll, scenario == L"anti-cheat-unknown");
  } else if (scenario == L"decoy-window") {
    std::printf("-- scenario: a larger window found first, then the swap chain's\n");
    run_decoy_window(dll);
  } else if (scenario == L"atlas-full") {
    std::printf("-- scenario: the shared atlas runs out of room\n");
    run_atlas_full(dll);
  } else if (scenario == L"slow-first") {
    std::printf("-- scenario: a request while the first is still running\n");
    run_slow_first(dll);
  } else if (scenario == L"device-change") {
    std::printf("-- scenario: the game moves to a new device\n");
    run_device_change(dll);
  } else if (scenario == L"menu") {
    std::printf("-- scenario: the in-game menu, GraceUI's own space drawn by the host on F5 (D167)\n");
    run_menu(dll);
  } else if (scenario == L"pages") {
    std::printf("-- scenario: a mod's space across the ABI and the browser view's server (D169)\n");
    run_pages(dll);
  } else if (scenario == L"page-shots") {
    std::printf("-- scenario: a space's pages in game, for a look review (GRACE_SPACE_DIR, GRACE_SHOTS)\n");
    run_page_shots(dll);
  } else if (scenario == L"anti-cheat-flag") {
    std::printf("-- scenario: a provider's anti-cheat flag closes the browser view for the session (§7.2 item 1)\n");
    run_anti_cheat_later(dll, Later::flag);
  } else if (scenario == L"anti-cheat-recheck") {
    std::printf("-- scenario: the module re-check closes the browser view for the session (§7.2 item 1)\n");
    run_anti_cheat_later(dll, Later::recheck);
  } else if (scenario == L"anti-cheat-recheck-refused") {
    std::printf("-- scenario: a module re-check with no answer closes the browser view for the session (D401)\n");
    run_anti_cheat_later(dll, Later::recheck_refused);
  } else if (scenario == L"menu-away") {
    std::printf("-- scenario: the menu across an Alt+Tab, and Tab in it (G40, G41)\n");
    run_menu_away(dll);
  } else if (scenario == L"beside-mod" || scenario == L"beside-mod-late" || scenario == L"beside-mod-queues") {
    std::printf("-- scenario: beside a mod that stands in D3D12CreateDevice%s (G50, D457)\n",
                scenario == L"beside-mod"        ? ""
                : scenario == L"beside-mod-late" ? ", the game's swap chain made before GraceUI starts"
                                                 : ", with a second direct queue, as a frame generator has");
    run_beside_mod(dll, scenario == L"beside-mod-late", scenario == L"beside-mod-queues");
  } else if (scenario == L"beside-generator" || scenario == L"beside-generator-factory" ||
             scenario == L"beside-generator-under" || scenario == L"beside-generator-told" ||
             scenario == L"beside-generator-hidden") {
    const bool hidden = scenario == L"beside-generator-hidden";
    layers::on = true;
    layers::own_factory = scenario != L"beside-generator";
    layers::factory_tells = scenario == L"beside-generator-under";
    layers::tells = layers::factory_tells || scenario == L"beside-generator-told";
    layers::factory_adapters = scenario != L"beside-generator-told" && !hidden;
    layers::overlay = scenario == L"beside-generator-told";
    std::printf("-- scenario: beside a frame generator, whose swap chain is the one shown (D459)%s%s%s\n",
                layers::own_factory ? "; with a factory of its own" : "",
                layers::factory_tells ? ", which says what it stands before" : "",
                hidden                      ? ", which hides DXGI's, and nothing says what it stands before"
                : !layers::factory_adapters ? ", which hides DXGI's; its swap chain says what it stands before"
                                            : "");
    if (hidden) {
      run_beside_hidden(dll);
    } else {
      run_beside_layers(dll);
    }
  } else if (scenario == L"menu-recentred") {
    std::printf("-- scenario: the menu's pointer in a game that recentres its cursor (D232)\n");
    run_menu_recentred(dll);
  } else if (scenario == L"menu-cursor") {
    std::printf("-- scenario: the game's own cursor while the menu is open (D442)\n");
    run_menu_cursor(dll);
  } else if (scenario == L"menu-mouse") {
    std::printf("-- scenario: the in-game menu by mouse (§5.5)\n");
    run_menu_mouse(dll);
  } else if (scenario == L"typing") {
    std::printf("-- scenario: GraceUI's own text field in game (G38 (a), D57)\n");
    run_typing(dll);
  } else if (scenario == L"master") {
    std::printf("-- scenario: master and detail in game (G38, D215)\n");
    run_master(dll);
  } else if (scenario == L"slow") {
    std::printf("-- scenario: a slow command in game (G38, D216)\n");
    run_slow(dll);
  } else if (scenario == L"editor") {
    std::printf("-- scenario: the editor block in game (G38, D217)\n");
    run_editor(dll);
  } else if (scenario == L"game-space" || scenario == L"game-space-generator") {
    layers::on = scenario == L"game-space-generator";
    std::printf("-- scenario: the game's picture in SDR or HDR10 by its own word, on a display in HDR%s (D463)\n",
                layers::on ? ", beside a frame generator" : "");
    run_game_space(dll);
  } else if (scenario == L"game-space-start" || scenario == L"game-space-start-hdr" || scenario == L"game-space-soon" ||
             scenario == L"game-space-by-mod" || scenario == L"game-space-by-mod-soon") {
    const bool by_mod = scenario.find(L"by-mod") != std::wstring::npos;
    std::printf("-- scenario: the game's swap chain made as GraceUI starts%s (G52, D468)\n",
                by_mod ? ", in HDR10 by a mod that makes it for the game" : "");
    run_game_space_start(dll, scenario.ends_with(L"soon") ? MadeWhile::hooked : MadeWhile::reading,
                         by_mod || scenario == L"game-space-start-hdr", by_mod);
  } else if (scenario == L"game-space-beside" || scenario == L"game-space-beside-hdr" ||
             scenario == L"game-space-beside-generator" || scenario == L"game-space-beside-generator-hdr") {
    const bool generator = scenario.find(L"generator") != std::wstring::npos;
    std::printf("-- scenario: the game's first swap chain beside %s (D471)\n",
                generator ? "a frame generator" : "a mod in D3D12CreateDevice");
    run_game_space_beside(dll, generator, scenario.ends_with(L"-hdr"));
  } else if (scenario == L"hdr-generator") {
    layers::on = true;
    std::printf("-- scenario: the HDR path on the swap chain a frame generator shows (D459)\n");
    run_hdr(dll, false);
  } else if (scenario == L"hdr") {
    std::printf("-- scenario: the HDR path, composited into float and 10-bit buffers (D321)\n");
    run_hdr(dll, false);
  } else if (scenario == L"hdr-auto") {
    std::printf("-- scenario: the HDR path on auto, float buffers drawn as on their display (D324)\n");
    run_hdr(dll, true);
  } else if (scenario == L"pictures") {
    std::printf("-- scenario: a mod's pictures, captures of the game's frame (D369)\n");
    run_pictures(dll);
  } else if (scenario == L"panel-picture") {
    std::printf("-- scenario: a mod's kept picture in its own panels (ABI 1.23, D434)\n");
    run_panel_picture(dll);
  } else if (scenario == L"menu-map") {
    std::printf("-- scenario: the in-game map composed from a mod's tiles (D301 to D304, G26)\n");
    run_menu_map(dll);
  } else if (scenario == L"menu-graph") {
    std::printf("-- scenario: the graph in game, drawn and explored (D362)\n");
    run_menu_graph(dll);
  } else if (scenario == L"desktop") {
    std::printf("-- scenario: two mods' windows in GraceUI's desktop (G46)\n");
    run_desktop(dll);
  } else if (scenario == L"desktop-kept") {
    std::printf("-- scenario: the desktop's places across a restart, the pad's pointer, Reset window positions\n");
    run_desktop_kept(dll);
  } else if (scenario == L"menu-space") {
    std::printf("-- scenario: the in-game menu on mods' spaces, with GraceUI's at the rail's foot (D171)\n");
    run_menu_space(dll);
  } else if (scenario == L"menu-flow") {
    std::printf("-- scenario: a mod's flow in game, landed on once at the opening (D278)\n");
    run_menu_flow(dll);
  } else if (scenario == L"spike") {
    std::printf("-- scenario: the spike observer and the stand-in overlay, loaded before GraceUI (D175)\n");
    run_spike(dll, true);
  } else if (scenario == L"spike-after") {
    std::printf("-- scenario: the spike observer and the stand-in overlay, loaded after GraceUI's hooks (D175)\n");
    run_spike(dll, false);
  } else if (scenario == L"pointer") {
    std::printf("-- scenario: the holder's pointer: its start, the mouse dropped and taken back, its shapes (D374)\n");
    run_pointer(dll);
  } else if (scenario == L"open-page") {
    std::printf("-- scenario: a mod opens GraceUI's menu on one of its pages, its holder handing input over (D375)\n");
    run_open_page(dll);
  } else if (scenario == L"holder-events") {
    std::printf("-- scenario: a holder's events for its mod through ABI 1.1 (D176)\n");
    run_holder_events(dll);
  } else if (scenario == L"settings") {
    std::printf("-- scenario: GraceUI's settings kept between sessions (D179)\n");
    run_settings(dll);
  } else if (scenario == L"settings-write") {
    std::printf("-- scenario: the menu changes GraceUI's settings, which are kept (D179)\n");
    run_settings_write(dll);
  } else if (scenario == L"settings-read") {
    std::printf("-- scenario: GraceUI starts from the settings an earlier session kept (D179)\n");
    run_settings_read(dll);
  } else if (scenario == L"settings-bad") {
    std::printf("-- scenario: a settings file that is not GraceUI's (D179)\n");
    run_settings_bad(dll);
  } else if (scenario == L"deck") {
    std::printf("-- scenario: a first run on a Steam Deck sets the Menu size to 1.35 (G6, D289)\n");
    run_deck(dll);
  } else if (scenario == L"deck-steam") {
    std::printf("-- scenario: Steam says it is a Deck, once it is started (D289)\n");
    run_deck_steam(dll);
  } else if (scenario == L"deck-variable") {
    std::printf("-- scenario: Steam's SteamDeck variable says it is a Deck, with no library (D289)\n");
    run_deck_variable(dll);
  } else if (scenario == L"deck-kept") {
    std::printf("-- scenario: a run that kept settings asks nothing (D289)\n");
    run_deck_kept(dll);
  } else if (scenario == L"open-browser") {
    std::printf("-- scenario: the menu's Open in browser, and the address beside it (D492)\n");
    run_open_browser(dll);
  } else if (scenario == L"free-port") {
    std::printf("-- scenario: a test build's free port for the browser view (D234)\n");
    run_free_port(dll);
  } else if (scenario == L"held-port") {
    std::printf("-- scenario: the browser view's port held by another program, then let go (D403)\n");
    run_held_port(dll);
  } else if (scenario == L"held-port-changed") {
    std::printf("-- scenario: another port chosen while one is held, and an anti-cheat before a late start (D405)\n");
    run_held_port_changed(dll);
  } else if (scenario == L"serve-only") {
    std::printf("-- scenario: a program that is not the game: the pages served alone, a tab, its end (D408)\n");
    run_serve_only(dll);
  } else if (scenario == L"serve-only-refused") {
    run_serve_only_refused(dll);
  } else if (scenario == L"closed-program") {
    run_closed_program(dll);
  } else if (scenario == L"closed-then-game") {
    std::printf("-- scenario: the game started while the closed game's program serves (D408)\n");
    run_closed_then_game(dll);
  } else if (scenario == L"heap-guard") {
    std::printf("-- scenario: the test build's heap guard (D235)\n");
    run_heap_guard(dll);
    run_heap_guard_observer(dll);
  } else if (scenario == L"heap-guard-spike") {
    run_heap_guard_spike(dll);
  } else if (scenario == L"menu-focus-ring") {
    std::printf("-- scenario: the menu's focus ring after a key, not with the mouse (G42)\n");
    run_menu_focus_ring(dll);
  } else if (scenario == L"heap-guard-off") {
    std::printf("-- scenario: the test build's heap guard turned off (D235)\n");
    run_heap_guard_off(dll);
  } else if (scenario == L"process-end") {
    std::printf("-- scenario: the process ends while a file is being opened (D470)\n");
    run_process_end(dll);
  } else if (scenario == L"nothing-kept") {
    std::printf("-- scenario: the same round again and again, and what GraceUI holds after each (D473)\n");
    run_nothing_kept(dll);
  } else if (scenario == L"process-end-child") {
    run_process_end_child(dll);
  } else if (scenario == L"heap-guard-seen") {
    run_heap_guard_child(dll, true);
  } else if (scenario == L"heap-guard-end") {
    run_heap_guard_child(dll, false);
  } else if (scenario == L"pairing") {
    std::printf("-- scenario: another device at home, paired with a code shown in game (G9)\n");
    run_pairing(dll);
  } else if (scenario == L"pairing-write") {
    std::printf("-- scenario: Pair a device, a device's rights, Forget, and the switch (G9)\n");
    run_pairing_write(dll);
  } else if (scenario == L"pairing-read") {
    std::printf("-- scenario: the next session keeps the paired device (G9)\n");
    run_pairing_read(dll);
  } else if (scenario == L"quiet") {
    std::printf("-- scenario: a mod's notices quieted from the Mods page (G32, D181)\n");
    run_quiet(dll);
  } else if (scenario == L"quiet-write") {
    std::printf("-- scenario: the Mods page's switch quiets a mod's notices, which are kept (D181)\n");
    run_quiet_write(dll);
  } else if (scenario == L"quiet-read") {
    std::printf("-- scenario: the next session keeps the switch (D181)\n");
    run_quiet_read(dll);
  } else if (scenario == L"hotkey-pause") {
    std::printf("-- scenario: a mod's own hotkey paused and resumed through ABI 1.11 (D280)\n");
    run_hotkey_pause(dll);
  } else if (scenario == L"bindings") {
    std::printf("-- scenario: hotkeys rebound in the menu and kept, in two processes of their own (G37, D208 to D210)\n");
    run_bindings(dll);
  } else if (scenario == L"bindings-write") {
    std::printf("-- scenario: a key captured, a taken one moved, the menu's key moved, all kept (D208)\n");
    run_bindings_write(dll);
  } else if (scenario == L"bindings-read") {
    std::printf("-- scenario: the next session keeps them; every hotkey reset (D208)\n");
    run_bindings_read(dll);
  } else if (scenario == L"wake") {
    std::printf("-- scenario: a wait handle for each mod's events through ABI 1.5 (D212)\n");
    run_wake(dll);
  } else if (scenario == L"on-present") {
    std::printf("-- scenario: a panel drawn in each frame by its mod's callback through ABI 1.8 (D259)\n");
    run_on_present(dll);
  } else if (scenario == L"frame-times") {
    std::printf("-- scenario: what GraceUI costs a frame, told in its log (D487)\n");
    run_frame_times(dll);
  } else if (scenario == L"chords") {
    std::printf("-- scenario: pad chords for mods' hotkeys through ABI 1.3 (D204)\n");
    run_chords(dll);
  } else if (scenario == L"display") {
    std::printf("-- scenario: the display at connect and in its event, and scaled faces (D180)\n");
    run_display(dll);
  } else if (scenario == L"face-edges") {
    std::printf("-- scenario: a face's soft edges, for words over a bright ground, through ABI 1.25 (D491)\n");
    run_face_edges(dll);
  } else if (scenario == L"absent") {
    std::printf("-- scenario: graceui-sys with GraceUI not installed\n");
    run_absent();
  } else if (scenario == L"hello-space") {
    std::printf("-- scenario: the fourth example mod's space, in game and in the browser (D283)\n");
    run_hello_space(dll);
  } else if (scenario == L"examples") {
    std::printf("-- scenario: hello-notice before GraceUI, hello-debug-view after\n");
    run_examples(dll, true);
  } else if (scenario == L"examples-reversed") {
    std::printf("-- scenario: hello-debug-view before GraceUI, hello-notice after\n");
    run_examples(dll, false);
  } else if (scenario == L"long-name") {
    std::printf("-- scenario: a second copy with a long name\n");
    run_long_name(dll);
  } else {
    std::printf("-- scenario: one direct queue\n");
    run_main(dll);
    if (scenario.empty()) {
      const auto run = [&](const wchar_t* child_scenario, const std::wstring& child_dll, const std::wstring& program) {
        std::fflush(stdout);
        await_port(8642);
        const int child = run_child(child_dll, child_scenario, program);
        char name[64];
        std::snprintf(name, sizeof name, "%ls scenario", child_scenario);
        check(child == 0, name, "its process ended with %d", child);
      };
      for (const wchar_t* child_scenario :
           {L"two-queues", L"input", L"input-ansi", L"abi", L"panels", L"copies", L"copy-beside-mod", L"copy-beside-mod-reversed",
            L"found-by-scan", L"anti-cheat",
            L"anti-cheat-parent", L"anti-cheat-asked-again", L"anti-cheat-unknown",
            L"decoy-window", L"beside-mod", L"beside-mod-late", L"beside-mod-queues", L"beside-generator", L"beside-generator-factory", L"beside-generator-under", L"beside-generator-told", L"beside-generator-hidden", L"atlas-full", L"slow-first", L"long-name", L"device-change",
            L"examples", L"examples-reversed", L"absent", L"menu", L"menu-mouse", L"menu-recentred", L"menu-cursor", L"menu-focus-ring", L"menu-pad", L"menu-away", L"menu-space", L"desktop", L"desktop-kept", L"menu-map", L"menu-graph", L"pictures", L"panel-picture", L"hdr", L"hdr-auto", L"hdr-generator", L"game-space", L"game-space-generator", L"game-space-start", L"game-space-start-hdr", L"game-space-soon",
            L"game-space-by-mod", L"game-space-by-mod-soon", L"game-space-beside", L"game-space-beside-hdr", L"game-space-beside-generator",
            L"game-space-beside-generator-hdr", L"menu-flow", L"typing", L"master", L"slow", L"editor", L"spike", L"spike-after",
            L"holder-events", L"pointer", L"open-page", L"settings", L"deck", L"display", L"face-edges", L"quiet", L"chords", L"bindings", L"hotkey-pause", L"wake", L"on-present", L"frame-times", L"heap-guard", L"heap-guard-off", L"process-end"}) {
        run(child_scenario, dll, this_program());
        if (std::wstring_view(child_scenario) == L"copy-beside-mod-reversed") {
          DeleteFileW((folder_of_this_program() + L"GraceUI\\graceui.dll").c_str());  // its GraceUI\ copy (D244)
          RemoveDirectoryW((folder_of_this_program() + L"GraceUI").c_str());
        }
      }
      // pages runs GraceUI from the build's GraceUI folder, whose graceui.toml lists the web page the browser loads.
      run(L"pages", folder_of_this_program() + L"..\\GraceUI\\graceui.dll", this_program());
      run(L"nothing-kept", folder_of_this_program() + L"..\\GraceUI\\graceui.dll", this_program());
      run(L"anti-cheat-flag", folder_of_this_program() + L"..\\GraceUI\\graceui.dll", this_program());
      run(L"anti-cheat-recheck", folder_of_this_program() + L"..\\GraceUI\\graceui.dll", this_program());
      run(L"anti-cheat-recheck-refused", folder_of_this_program() + L"..\\GraceUI\\graceui.dll", this_program());
      run(L"pairing", folder_of_this_program() + L"..\\GraceUI\\graceui.dll", this_program());  // G9: the app's page
      run(L"free-port", folder_of_this_program() + L"..\\GraceUI\\graceui.dll", this_program());  // D234
      run(L"open-browser", folder_of_this_program() + L"..\\GraceUI\\graceui.dll", this_program());  // D492
      run(L"held-port", folder_of_this_program() + L"..\\GraceUI\\graceui.dll", this_program());  // D403
      run(L"held-port-changed", folder_of_this_program() + L"..\\GraceUI\\graceui.dll", this_program());  // D405
      run(L"serve-only", folder_of_this_program() + L"..\\GraceUI\\graceui.dll", this_program());  // D408
      run(L"closed-then-game", folder_of_this_program() + L"..\\GraceUI\\graceui.dll", this_program());  // D408
      run(L"hello-space", folder_of_this_program() + L"..\\GraceUI\\graceui.dll", this_program());  // D283
      // whole-folder, half-copied (U9, D335) and no-fonts (D484): GraceUI from a copy of the build's GraceUI folder, whole;
      // with a font changed (its size kept) and NOTICE.txt gone; and with its fonts folder gone.
      for (const wchar_t* kind : {L"whole-folder", L"half-copied", L"no-fonts"}) {
        const bool damaged = std::wcscmp(kind, L"half-copied") == 0;
        const std::filesystem::path built = std::filesystem::path(folder_of_this_program()) / L".." / L"GraceUI";
        const std::filesystem::path copy = std::filesystem::path(folder_of_this_program()) / kind;
        std::error_code error;
        std::filesystem::remove_all(copy, error);
        error.clear();
        std::filesystem::copy(built, copy, std::filesystem::copy_options::recursive, error);
        if (!error && damaged) {
          std::fstream font(copy / L"fonts" / L"Cinzel-Bold.ttf", std::ios::in | std::ios::out | std::ios::binary);
          char byte = 0;
          font.seekg(1000);
          font.read(&byte, 1);
          byte = static_cast<char>(byte ^ 0x5A);
          font.seekp(1000);
          font.write(&byte, 1);
          font.close();
          std::filesystem::remove(copy / L"NOTICE.txt", error);
        }
        if (!error && std::wcscmp(kind, L"no-fonts") == 0) {
          std::filesystem::remove_all(copy / L"fonts", error);
        }
        if (error) {
          check(false, "GraceUI's folder copied", "%ls: its folder could not be made", kind);
        } else {
          run(kind, (copy / L"graceui.dll").wstring(), this_program());
        }
        std::filesystem::remove_all(copy, error);
      }
      DeleteFileW(settings_file_of(folder_of_this_program() + L"..\\GraceUI\\graceui.dll").c_str());  // D179: none left
      // found-by-path runs from a folder of its own, as a game's folder: the harness, the example, and GraceUI in
      // GraceUI\graceui.dll, which nothing else loads.
      const std::wstring folder = folder_of_this_program() + L"by-path";
      CreateDirectoryW(folder.c_str(), nullptr);
      CreateDirectoryW((folder + L"\\GraceUI").c_str(), nullptr);
      const std::wstring program = folder + L"\\grace-harness.exe";
      const std::wstring copy = folder + L"\\GraceUI\\graceui.dll";
      if (!CopyFileW(this_program().c_str(), program.c_str(), FALSE) ||
          !CopyFileW(example_path().c_str(), (folder + L"\\hello-notice.dll").c_str(), FALSE) ||
          !CopyFileW(dll.c_str(), copy.c_str(), FALSE)) {
        check(false, "found-by-path scenario", "its folder could not be made (error %lu)",
              static_cast<unsigned long>(GetLastError()));
      } else {
        run(L"found-by-path", copy, program);
      }
    }
  }
  std::printf("-- %d passed, %d failed\n", g_passed, g_failed);
  return g_failed == 0 ? 0 : 1;
}
