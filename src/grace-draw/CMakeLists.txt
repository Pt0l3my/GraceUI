# grace-draw: grace-view's display list tessellated into ABI 1's draw-list layout (§2.2, §3.16; D162), checked by the same
# checker as a mod's panel. Pure: no ImGui, no Win32; it links grace-view, the tokens and grace-abi's draw-list types.
add_library(grace_draw STATIC depth.cpp depth_points.cpp front.cpp tessellate.cpp trail.cpp world.cpp)
target_include_directories(grace_draw PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(grace_draw PUBLIC grace_view grace_tokens grace_abi_rules)
gu_own_code(grace_draw)
gu_dll_module(grace_draw)

if(GRACEUI_UNIT_TESTS)
  add_executable(grace_draw_tests tests/main.cpp tests/depth_points_tests.cpp tests/depth_tests.cpp tests/draw_tests.cpp tests/front_tests.cpp tests/trail_tests.cpp tests/world_tests.cpp ${CMAKE_SOURCE_DIR}/src/grace-abi/tests/alloc_counter.cpp)
  target_include_directories(grace_draw_tests PRIVATE ${CMAKE_SOURCE_DIR}/src/grace-view/tests
                                                      ${CMAKE_SOURCE_DIR}/src/grace-abi/tests)
  target_compile_definitions(grace_draw_tests PRIVATE GRACE_FIXTURES="${CMAKE_SOURCE_DIR}/fixtures")
  target_link_libraries(grace_draw_tests PRIVATE grace_draw grace_pages gu_doctest)
  gu_own_code(grace_draw_tests)
  add_test(NAME grace_draw_tests COMMAND grace_draw_tests)
endif()

# A space's map layers under libFuzzer (D307 to D317): any topic bodies on the demo isle, laid out, walked, tessellated
# and checked; Linux with Clang only, -DGRACEUI_FUZZ=ON (BUILD.md runs it). The view and the tessellator carry its
# coverage.
if(GRACEUI_FUZZ)
  target_compile_options(grace_draw PRIVATE -fsanitize=fuzzer-no-link)
  add_executable(grace_map_layers_fuzz fuzz/map_layers_fuzz.cpp)
  target_include_directories(grace_map_layers_fuzz PRIVATE ${CMAKE_SOURCE_DIR}/src/grace-view/tests)
  target_link_libraries(grace_map_layers_fuzz PRIVATE grace_view grace_draw grace_pages grace_protocol)
  target_compile_options(grace_map_layers_fuzz PRIVATE -fsanitize=fuzzer)
  target_link_options(grace_map_layers_fuzz PRIVATE -fsanitize=fuzzer)
  # A mod's list and where its panel stands (D519, D520).
  add_executable(grace_list_fuzz fuzz/list_fuzz.cpp)
  target_include_directories(grace_list_fuzz PRIVATE ${CMAKE_SOURCE_DIR}/src/grace-view/tests)
  target_link_libraries(grace_list_fuzz PRIVATE grace_view grace_draw grace_pages grace_protocol)
  target_compile_options(grace_list_fuzz PRIVATE -fsanitize=fuzzer)
  target_link_options(grace_list_fuzz PRIVATE -fsanitize=fuzzer)
  # And a space's graph (D361 to D372): any topic bodies on the demo's graph page, explored, tessellated and checked.
  add_executable(grace_graph_fuzz fuzz/graph_fuzz.cpp)
  target_include_directories(grace_graph_fuzz PRIVATE ${CMAKE_SOURCE_DIR}/src/grace-view/tests)
  target_link_libraries(grace_graph_fuzz PRIVATE grace_view grace_draw grace_pages grace_protocol)
  target_compile_options(grace_graph_fuzz PRIVATE -fsanitize=fuzzer)
  target_link_options(grace_graph_fuzz PRIVATE -fsanitize=fuzzer)

  # The whole menu over a space's pages: any session of a player's and its mod's (D476)
  add_executable(grace_pages_fuzz fuzz/pages_fuzz.cpp)
  target_include_directories(grace_pages_fuzz PRIVATE ${CMAKE_SOURCE_DIR}/src/grace-view/tests)
  target_compile_definitions(grace_pages_fuzz PRIVATE GRACE_FIXTURES="${CMAKE_SOURCE_DIR}/fixtures")
  target_link_libraries(grace_pages_fuzz PRIVATE grace_view grace_draw grace_pages grace_protocol)
  target_compile_options(grace_pages_fuzz PRIVATE -fsanitize=fuzzer)
  target_link_options(grace_pages_fuzz PRIVATE -fsanitize=fuzzer)
endif()
