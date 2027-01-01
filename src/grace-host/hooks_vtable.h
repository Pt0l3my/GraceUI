/* hooks_vtable.h: the C helper that reads the render half's hook targets from the vtables (hooks_vtable.c). */
#ifndef GRACE_HOST_HOOKS_VTABLE_H
#define GRACE_HOST_HOOKS_VTABLE_H

#ifdef __cplusplus
extern "C" {
#endif

/* One function type for every target: each is only ever handed to MinHook, never called through it. */
typedef void (*grace_host_fn)(void);

/* The render half's hooks, in hooks.cpp's order (D102's published list). */
enum {
  GRACE_HOST_HOOK_PRESENT = 0,
  GRACE_HOST_HOOK_PRESENT1 = 1,
  GRACE_HOST_HOOK_RESIZE_BUFFERS = 2,
  GRACE_HOST_HOOK_RESIZE_BUFFERS1 = 3,
  GRACE_HOST_HOOK_EXECUTE_COMMAND_LISTS = 4,
  GRACE_HOST_HOOK_SET_COLOR_SPACE1 = 5, /* only listened to (G51, D463) */
  GRACE_HOST_RENDER_HOOKS = 6
};

/* The two of the DXGI factory's, hooked only beside another mod that stands in D3D12CreateDevice (G50, D457). */
enum {
  GRACE_HOST_HOOK_CREATE_SWAP_CHAIN = 0,
  GRACE_HOST_HOOK_CREATE_SWAP_CHAIN_FOR_HWND = 1,
  GRACE_HOST_FACTORY_HOOKS = 2
};

/* Binds CreateDXGIFactory1, D3D12CreateDevice and D3DCompile from the modules the game has loaded, or else System32's
 * (D170): graceui.dll imports no Direct3D DLL. Answers 1 if all three are bound. The init thread, once the game's window
 * exists, before grace_host_read_hook_targets. */
int grace_host_bind_d3d(void);
/* Fills `targets` and answers 1, or answers 0 and fills nothing it could not read. Runs on the init thread only. */
int grace_host_read_hook_targets(grace_host_fn targets[GRACE_HOST_RENDER_HOOKS]);
/* What it did last and, in `result`, the HRESULT that got: where a 0 from it came from. */
const char* grace_host_probe_step(long* result);

/* D3D12CreateDevice and CreateDXGIFactory1 as bound, never called through this: for where they lead (hooks_lead.h). */
grace_host_fn grace_host_create_device_function(void);
grace_host_fn grace_host_create_factory_function(void);
/* A DXGI factory, which needs no device: an IDXGIFactory2 the caller releases, or NULL. GraceUI's own thread only. */
void* grace_host_make_factory(void);
/* Where in the vtable of `factory`, an IDXGIFactory2, the addresses of its two functions stand. */
void grace_host_factory_entries(void* factory, const grace_host_fn* entries[GRACE_HOST_FACTORY_HOOKS]);
/* The factory that `factory`'s first adapter names as its parent, an IDXGIFactory2 the caller releases, or NULL: DXGI's
 * own, where `factory` is another mod's that hands out DXGI's adapters. */
void* grace_host_adapters_factory(void* factory);
/* What `object`, any interface pointer, stands before, as far down as it says so by the id NVIDIA publishes for overlays
 * (D459); `object` itself where it does not. An IUnknown the caller releases; `layers` gets how many were passed. */
void* grace_host_under(void* object, unsigned* layers);
/* The render half's targets from a swap chain just made, `chain`, and what it was made with, `device`: the queue, for
 * Direct3D 12. Both are interface pointers (IUnknown), used within the call. Answers 1, or 0 for a swap chain of another
 * API or one without IDXGISwapChain3. Runs on the thread that made it, inside the factory's detour. */
int grace_host_targets_of(void* device, void* chain, grace_host_fn targets[GRACE_HOST_RENDER_HOOKS]);
/* The SetColorSpace1 that a call on `chain`, any interface pointer of a swap chain's, goes to; NULL for one without
 * IDXGISwapChain3 (D468). On the thread that made it, inside the factory's detour. */
grace_host_fn grace_host_set_color_space1_of(void* chain);

/* The depth trial's two functions, which only listen (D552). */
enum {
  GRACE_HOST_HOOK_CREATE_DEPTH_STENCIL_VIEW = 0,
  GRACE_HOST_HOOK_RESOURCE_BARRIER = 1,
  GRACE_HOST_DEPTH_HOOKS = 2
};
/* Theirs from `device`, an ID3D12Device, and from a command list of GraceUI's own, made with it, never recorded into and
 * released here. Answers 1, or 0 if the list could not be made. GraceUI's own thread only. */
int grace_host_read_depth_targets(void* device, grace_host_fn targets[GRACE_HOST_DEPTH_HOOKS]);

/* DirectInput's GetDeviceState as the keyboard and the mouse have it (D69): `create` is DirectInput8Create, found by
 * name in the dinput8.dll already loaded; a short-lived IDirectInput8W makes a keyboard and a mouse device, and their
 * vtables give the functions. The second is null when both devices share one function (as Wine's do). Answers 1 if the
 * keyboard's was read. Runs on the init thread only. */
enum { GRACE_HOST_DINPUT_TARGETS = 2 };
int grace_host_read_dinput_targets(grace_host_fn create, grace_host_fn targets[GRACE_HOST_DINPUT_TARGETS]);

#ifdef __cplusplus
}
#endif

#endif /* GRACE_HOST_HOOKS_VTABLE_H */
