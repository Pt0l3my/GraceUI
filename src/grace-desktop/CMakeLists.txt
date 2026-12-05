# grace-desktop: the GraceUI desktop's model (G46, proposal 0019), pure: no Win32 and no Dear ImGui, so it is
# unit-tested on Linux. grace-host links it into graceui.dll and feeds it the player's input on GraceUI's own thread.
add_library(grace_desktop STATIC
  desktop.cpp
  places.cpp)
target_include_directories(grace_desktop PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
gu_own_code(grace_desktop)
gu_dll_module(grace_desktop)

if(GRACEUI_UNIT_TESTS)
  add_executable(grace_desktop_tests
    tests/main.cpp
    tests/desktop_tests.cpp
    tests/places_tests.cpp)
  target_link_libraries(grace_desktop_tests PRIVATE grace_desktop gu_doctest)
  gu_own_code(grace_desktop_tests)
  add_test(NAME grace_desktop_tests COMMAND grace_desktop_tests)
endif()
