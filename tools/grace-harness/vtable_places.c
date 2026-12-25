/* vtable_places.c: see vtable_places.h. */
#define COBJMACROS
#include <windows.h>

#include <d3d12.h>
#include <dxgi1_6.h>
#include <stddef.h>

#include "vtable_places.h"

#define PLACE(table, name) (unsigned)(offsetof(table, name) / sizeof(void*))

const VtablePlaces kVtablePlaces = {
    PLACE(IDXGIFactory2Vtbl, CreateSwapChain),
    PLACE(IDXGIFactory2Vtbl, CreateSwapChainForHwnd),
    PLACE(IDXGIFactory2Vtbl, EnumAdapters),
    PLACE(IDXGIFactory2Vtbl, EnumAdapters1),
    PLACE(IDXGISwapChain3Vtbl, Present),
    PLACE(IDXGISwapChain3Vtbl, Present1),
    PLACE(IDXGISwapChain3Vtbl, GetBuffer),
    PLACE(IDXGISwapChain3Vtbl, GetDesc),
    PLACE(IDXGISwapChain3Vtbl, GetDesc1),
    PLACE(IDXGISwapChain3Vtbl, ResizeBuffers),
    PLACE(IDXGISwapChain3Vtbl, ResizeBuffers1),
    PLACE(IDXGISwapChain3Vtbl, GetCurrentBackBufferIndex),
    PLACE(ID3D12CommandQueueVtbl, GetDevice),
    PLACE(ID3D12CommandQueueVtbl, ExecuteCommandLists),
    PLACE(ID3D12ResourceVtbl, GetDevice),
    PLACE(IDXGIOutput6Vtbl, GetDesc1),
    PLACE(IDXGISwapChain3Vtbl, SetColorSpace1),
    PLACE(ID3D12DeviceVtbl, CreateCommandList),
    PLACE(ID3D12DeviceVtbl, CreateCommittedResource),
    PLACE(ID3D12DeviceVtbl, CreateFence),
    PLACE(ID3D12DeviceVtbl, CreateDescriptorHeap),
};
