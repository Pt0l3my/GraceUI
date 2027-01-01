# grace-view: one space's menu in game (§2.2, §3.16, §5.7; D162): page data, settings and values laid out with the Grace
# tokens into a display list, and the keyboard's and pad's navigation turned into the protocol's commands. Pure: no
# ImGui, no Win32; it links the protocol's types and the tokens, both pure.
add_library(grace_view STATIC display.cpp document.cpp editor.cpp filter.cpp fold.cpp graph_layout.cpp graph_scene.cpp hdr.cpp list_grid.cpp list_view.cpp size_picture.cpp
            map_image.cpp map_layers.cpp map_overlay.cpp map_relief.cpp map_sprites.cpp member.cpp page_view.cpp place.cpp
            structure.cpp text.cpp text_field.cpp transcript.cpp typed.cpp)
target_include_directories(grace_view PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(grace_view PUBLIC grace_protocol grace_tokens)
gu_own_code(grace_view)
gu_dll_module(grace_view)

if(GRACEUI_UNIT_TESTS)
  add_executable(grace_view_tests tests/main.cpp tests/view_tests.cpp tests/text_field_tests.cpp tests/editor_tests.cpp
                 tests/filter_tests.cpp tests/fold_tests.cpp tests/document_tests.cpp tests/typed_tests.cpp tests/map_image_tests.cpp
                 tests/map_relief_tests.cpp tests/map_layers_tests.cpp tests/map_overlay_tests.cpp
                 tests/map_sprites_tests.cpp tests/hdr_tests.cpp tests/graph_layout_tests.cpp tests/graph_scene_tests.cpp
                 tests/list_view_tests.cpp tests/member_tests.cpp tests/place_tests.cpp tests/transcript_tests.cpp
                 ${CMAKE_SOURCE_DIR}/tools/grace-dev/island.cpp)  # the invented island, as grace-dev serves it (D300)
  target_include_directories(grace_view_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/tests
                             ${CMAKE_SOURCE_DIR}/tools/grace-dev)
  target_link_libraries(grace_view_tests PRIVATE grace_view grace_pages gu_doctest)
  target_compile_definitions(grace_view_tests PRIVATE
    GRACE_VIEW_GOLDEN="${CMAKE_CURRENT_SOURCE_DIR}/tests/golden"
    GRACE_FILTER_CASES="${CMAKE_SOURCE_DIR}/fixtures/filter-cases.json"
    GRACE_FOLD_CASES="${CMAKE_SOURCE_DIR}/fixtures/fold-cases.json"
    GRACE_DOCUMENT_CASES="${CMAKE_SOURCE_DIR}/fixtures/document-cases.json"
    GRACE_TYPED_CASES="${CMAKE_SOURCE_DIR}/fixtures/typed-cases.json"
    GRACE_TRANSCRIPT_CASES="${CMAKE_SOURCE_DIR}/fixtures/transcript-cases.json"
    GRACE_MEMBER_CASES="${CMAKE_SOURCE_DIR}/fixtures/member-cases.json"
    GRACE_PLACE_CASES="${CMAKE_SOURCE_DIR}/fixtures/place-cases.json"
    GRACE_MAP_LAYER_CASES="${CMAKE_SOURCE_DIR}/fixtures/map-layer-cases.json"
    GRACE_GRAPH_CASES="${CMAKE_SOURCE_DIR}/fixtures/graph-cases.json"
    GRACE_FIXTURES="${CMAKE_SOURCE_DIR}/fixtures")
  gu_own_code(grace_view_tests)
  add_test(NAME grace_view_tests COMMAND grace_view_tests)
endif()

