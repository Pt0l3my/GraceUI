# grace-host: the overlay inside graceui.dll (D69, D107), the only module that compiles Dear ImGui's DX12 and Win32
# backends and MinHook (invariant 16). Its raw pointers, casts and hook code live only in its abi, hooks and draw files
# (D110; tools/check_safety.py). The input half's rules are grace-input's, pure (D124); its hooks are hooks_input.cpp's.
# The ABI's rules are grace-abi's, pure (D131): session.cpp holds the session's mods and notices with them, and
# anticheat.cpp gathers what the anti-cheat check matches (D133). From S10.4.c, surfaces.cpp holds the slots for
# panels, draw lists, textures, faces, input and providers, and draw_atlas.cpp the shared atlas's faces and glyph tables.
# browser.cpp opens the browser view in the player's browser, from the menu (D492).
# steam.cpp opens Steam's floating keyboard through the already-loaded steam_api64.dll's flat exports (§5.6, D275).
add_library(grace_host STATIC
  abi.cpp
  anticheat.cpp
  browser.cpp
  depth_read.cpp
  desktop.cpp
  display.cpp
  draw.cpp
  draw_alloc.cpp
  draw_atlas.cpp
  draw_capture.cpp
  folder.cpp
  frame_times.cpp
  hooks.cpp
  hooks_depth.cpp
  hooks_input.cpp
  hooks_dxgi.cpp
  hooks_lead.cpp
  hooks_vtable.c
  input.cpp
  lists.cpp
  log.cpp
  menu.cpp
  session.cpp
  spaces.cpp
  sheets.cpp
  standing.cpp
  steam.cpp
  taps.cpp
  surfaces.cpp
  wake.cpp)
target_include_directories(grace_host
  PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include
  PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(grace_host
  PUBLIC grace_abi grace_abi_rules grace_desktop
  PRIVATE grace_input grace_tokens grace_view grace_draw grace_pages grace_spaces grace_guard grace_pictures gu_imgui
          gu_minhook
          user32 imm32)  # no Direct3D import (D170)
target_compile_definitions(grace_host PUBLIC
  GRACEUI_BUILD_MAJOR=${PROJECT_VERSION_MAJOR}
  GRACEUI_BUILD_MINOR=${PROJECT_VERSION_MINOR}
  GRACEUI_BUILD_PATCH=${PROJECT_VERSION_PATCH}
  WIN32_LEAN_AND_MEAN
  NOMINMAX)
if(GRACEUI_TEST_EXPORTS)
  target_compile_definitions(grace_host PUBLIC GRACEUI_TEST_EXPORTS)
endif()
gu_own_code(grace_host)
gu_dll_module(grace_host)
