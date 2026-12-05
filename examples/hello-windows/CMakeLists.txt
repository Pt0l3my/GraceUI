# hello-windows.dll: the fifth example mod of our own, in C++ (G46, proposal 0019 §5.4): two windows in GraceUI's
# desktop, each drawn by its own headless Dear ImGui context (one shared atlas), at GraceUI's version, with no backend
# (D76), opened by hotkeys of GraceUI's (F7 and F8) and fed their events through poll. It links graceui-sys's headers
# (graceui_imgui.hpp among them) and Dear ImGui's core (gu_imgui_core) and nothing of GraceUI's: no hook library, no
# renderer backend (invariant 16).
add_library(hello_windows SHARED hello_windows.cpp)
set_target_properties(hello_windows PROPERTIES PREFIX "" OUTPUT_NAME hello-windows)
target_include_directories(hello_windows PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(hello_windows PRIVATE graceui_sys gu_imgui_core)
target_compile_definitions(hello_windows PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX)
gu_own_code(hello_windows)
