// The depth trial (D552, G59 (d)): for a test the owner asked for, GraceUI listens to two of Direct3D 12's functions,
// CreateDepthStencilView and ResourceBarrier, and writes to its log which depth pictures the game has, how large they
// are, in which order it writes and reads them, and in which state a frame leaves each. That is what a later menu that
// stands behind the game's own objects would have to go by, and no more: nothing is changed, copied, read or drawn,
// every call goes on to Direct3D as it came, and no address is logged.
//
// Off until the player turns on "Listen to the depth picture" on GraceUI › Compatibility. The two hooks are made when
// it is first on and a frame is shown, stay like every hook of GraceUI's (invariant 16), and only pass calls on once
// the trial is over: after ten minutes of frames, or as the switch goes off. Never beside another mod that stands in
// D3D12CreateDevice (D457). The book they keep is grace-draw's DepthWatch, pure and tested by itself.
#pragma once

#include <windows.h>

#include <d3d12.h>

#include <atomic>

namespace grace::host::hooks_depth {

inline constinit std::atomic<bool> listening{false};     // the detours and the frames hear while it is true
inline constinit std::atomic<bool> wants_device{false};  // the trial begins with the next frame's device

// ---- GraceUI's own thread.
void want(bool on) noexcept;  // the switch as it stands
// The device the last frame was drawn with, with a reference of the caller's, once the trial has asked for it; else null.
ID3D12Device* take_device() noexcept;
void begin(const char* refused) noexcept;  // the hooks are in place, or why they are not: said, and listened to
DWORD wait_ms() noexcept;
void serve() noexcept;  // the lines when they are due

// ---- The presenting thread, within a frame of the bound swap chain and before it is shown. No wait, no allocation
// (invariant 10).
void frame(ID3D12Device* device) noexcept;
// ---- Any thread, inside ExecuteCommandLists, before the call goes on.
void submitted(UINT count, ID3D12CommandList* const* lists) noexcept;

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
