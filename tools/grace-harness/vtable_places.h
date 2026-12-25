// The places of a few functions in Direct3D 12's and DXGI's vtables, by their names in the SDK's C interfaces
// (vtable_places.c): for the stand-ins of layers.h.
#ifndef GRACE_HARNESS_VTABLE_PLACES_H
#define GRACE_HARNESS_VTABLE_PLACES_H

#ifdef __cplusplus
extern "C" {
#endif

typedef struct VtablePlaces {
  unsigned factory_create_swap_chain, factory_create_swap_chain_for_hwnd, factory_enum_adapters, factory_enum_adapters1;
  unsigned chain_present, chain_present1, chain_get_buffer, chain_get_desc, chain_get_desc1, chain_resize_buffers,
      chain_resize_buffers1, chain_index;
  unsigned queue_get_device, queue_execute, resource_get_device;
  unsigned output_get_desc1, chain_set_color_space1;
  unsigned device_create_command_list, device_create_committed_resource, device_create_fence, device_create_heap;
} VtablePlaces;

extern const VtablePlaces kVtablePlaces;

#ifdef __cplusplus
}
#endif

#endif
