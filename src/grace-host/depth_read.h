// The depth test (D560, G60 (a)'s first step, which the owner allowed on 2027-01-02): a few points of the game's own depth
// picture, read by the GPU at the end of a frame and written to the log, beside the distances GraceUI knows for them from
// the place a mod gives a screen in the world. It answers one question: whether that picture, as the frame leaves it, is
// the scene's own, of this frame and through this camera. Only then could a floating menu be hidden by what stands
// before it. Nothing is drawn by it, and nothing stands among the game's own commands: its one list is GraceUI's own,
// handed to the queue the game presents on, after everything the game handed in for the frame.
//
// Off until the player turns on "Read the depth picture" on GraceUI › Compatibility, which turns the listening on too
// (hooks_depth.h): that alone knows which picture is the game's, and in which state a frame leaves it. The picture goes
// back into that very state. While anything about it is in doubt nothing is read, and the log says why. It ends after ten
// minutes, as the switch goes off, or for good at the first thing Direct3D refuses. The points and the sums are
// grace-draw's (depth_points.h), pure and tested by themselves.
#pragma once

#include <windows.h>

#include <d3d12.h>

#include <cstdint>

#include "grace/draw/world.h"

namespace grace::host::depth_read {

// ---- GraceUI's own thread.
void want(bool on) noexcept;  // the switch as it stands
DWORD wait_ms() noexcept;
void serve() noexcept;  // its objects when they are asked for, what was read, and the lines when they are due

// ---- The presenting thread. No wait, no allocation (invariant 10).
// A screen in the world is drawn in this frame, on a display of this size.
void seen(const grace::draw::WorldScreen& screen, float display_width, float display_height) noexcept;
// After the frame is drawn and told to hooks_depth, before it is shown.
void frame(ID3D12Device* device, ID3D12CommandQueue* queue, std::uint32_t width, std::uint32_t height) noexcept;

}  // namespace grace::host::depth_read
