// The depth trial (D552, G59 (d)): for a test the owner asked for, GraceUI listens to two of Direct3D 12's functions,
// CreateDepthStencilView and ResourceBarrier, and writes to its log which depth pictures the game has, how large they
// are, in which order it writes and reads them, and in which state a frame leaves each. That is what a later menu that
// stands behind the game's own objects would have to go by, and no more: nothing is changed, copied, read or drawn,
// every call goes on to Direct3D as it came, and no address is logged.
//
// Off until the player turns on "Listen to the depth picture" on GraceUI › Compatibility. The two hooks are made when
// it is first on and a frame is shown, stay like every hook of GraceUI's (invariant 16), and only pass calls on once
// the trial is over: after ten minutes, or as the switch goes off. Never beside another mod that stands in
// D3D12CreateDevice (D457). The book they keep is grace-draw's DepthWatch, pure and tested by itself.
#pragma once

#include <windows.h>

#include <d3d12.h>

#include <atomic>
#include <cstdint>

#include "grace/draw/depth.h"

namespace grace::host::hooks_depth {

inline constinit std::atomic<bool> listening{false};     // the detours and the frames hear while it is true
inline constinit std::atomic<bool> wants_device{false};  // the trial begins with the next frame's device

// ---- GraceUI's own thread.
// The switch as it stands, and whether the depth test's is on, which listens too. Each turned on begins a trial anew if
// the last is over.
void want(bool on, bool reading) noexcept;
// The depth test (D560) runs, or is over: it goes by what is heard, so that while it runs the listening goes on past its
// own end.
void for_reading(bool on) noexcept;
// The device the last frame was drawn with, with a reference of the caller's, once the trial has asked for it; else null.
ID3D12Device* take_device() noexcept;
void begin(const char* refused) noexcept;  // the hooks are in place, or why they are not: said, and listened to
DWORD wait_ms() noexcept;
void serve() noexcept;  // the lines when they are due
// A text of any length in the log, as `what`'s, broken into lines at its spaces.
void say(const char* what, const char* text) noexcept;

// ---- The presenting thread, within a frame of the bound swap chain and before it is shown. No wait, no allocation
// (invariant 10).
void frame(ID3D12Device* device) noexcept;

// The game's own depth picture as the frame just told leaves it, for the depth test (D560, depth_read.h): right after
// frame(), on the same thread. Only if there is no doubt about it: this frame was told whole; so many frames have left it
// alike, every change of it in all of them heard, following on the last and handed in by this thread and to this queue, so
// that nobody can have another word meanwhile; and none of the next frame's has been handed in.
inline constexpr std::uint64_t kSure = 30;  // frames
enum class Why : std::uint8_t {
  sure,
  not_listening,
  in_use,         // another thread had the book at this moment, or as the frame was to be told
  none_like_it,   // no picture is like the game's own
  not_in_frame,   // this frame didn't change it
  not_ours,       // its changes came by another thread or another queue, or the next frame's have begun
  not_alike,      // its last frames didn't all leave it alike and by one hand, or something about it went unheard
  other_use,      // it is left neither to be written nor to be read by a pixel's shader: who uses it next nobody knows
  not_held,       // the game hasn't named it since it was chosen
};
struct Own {
  Why why = Why::not_listening;
  ID3D12Resource* picture = nullptr;  // the one to read, with a reference this file keeps until let_go
  bool stale = false;                 // it keeps another than the game's own, or one the game no longer uses: let_go
  grace::draw::DepthOwn is;
};
// On a display of this size; `after`: not that one but so many further on (DepthWatch::own).
Own own(ID3D12CommandQueue* queue, std::uint32_t width, std::uint32_t height, int after) noexcept;
// The picture kept, which is the caller's to release once the GPU is done with it; null if there is none. None is kept
// from here on until own() chooses again.
ID3D12Resource* let_go() noexcept;

// ---- Any thread, inside ExecuteCommandLists, before the call goes on.
void submitted(ID3D12CommandQueue* queue, UINT count, ID3D12CommandList* const* lists) noexcept;

// ---- The detours, and where their originals go (hooks.cpp's table).
using CreateDepthStencilViewFn = void(STDMETHODCALLTYPE*)(ID3D12Device*, ID3D12Resource*,
                                                          const D3D12_DEPTH_STENCIL_VIEW_DESC*,
                                                          D3D12_CPU_DESCRIPTOR_HANDLE);
using ResourceBarrierFn = void(STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*, UINT, const D3D12_RESOURCE_BARRIER*);
extern CreateDepthStencilViewFn create_depth_stencil_view;
extern ResourceBarrierFn resource_barrier;
void STDMETHODCALLTYPE create_depth_stencil_view_detour(ID3D12Device* device, ID3D12Resource* picture,
                                                        const D3D12_DEPTH_STENCIL_VIEW_DESC* desc,
                                                        D3D12_CPU_DESCRIPTOR_HANDLE where) noexcept;
void STDMETHODCALLTYPE resource_barrier_detour(ID3D12GraphicsCommandList* list, UINT count,
                                               const D3D12_RESOURCE_BARRIER* barriers) noexcept;

}  // namespace grace::host::hooks_depth
