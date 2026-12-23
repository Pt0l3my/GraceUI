# grace-pictures: a mod's pictures (proposal 0021 §3, D369), pure: the capture's checks and queue, each mod's store's
# room, the picture's thumbnail and its file, its JPEG (stb_image_write, cmake/stb_image_write.cmake), and the capture
# pass's arithmetic and HLSL. No Win32 and no Direct3D, so it is unit-tested on Linux; grace-host links it into
# graceui.dll and does the GPU's part and the files'.
include(${CMAKE_SOURCE_DIR}/cmake/stb_image_write.cmake)

add_library(grace_pictures STATIC
  image.cpp
  pictures.cpp
  shown.cpp)
target_include_directories(grace_pictures PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(grace_pictures PRIVATE gu_stb_image_write)
gu_own_code(grace_pictures)
gu_dll_module(grace_pictures)

if(GRACEUI_UNIT_TESTS)
  add_executable(grace_pictures_tests
    tests/main.cpp
    tests/image_tests.cpp
    tests/pictures_tests.cpp
    tests/shown_tests.cpp)
  # grace-view's HDR maths, which the capture pass undoes (its tests hold the two to each other).
  target_link_libraries(grace_pictures_tests PRIVATE grace_pictures grace_view gu_doctest)
  gu_own_code(grace_pictures_tests)
  add_test(NAME grace_pictures_tests COMMAND grace_pictures_tests)
endif()
