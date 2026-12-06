# stb_image_write 1.19 (proposal 0021 §3.2), for grace-pictures' JPEG of a captured picture: one header, downloaded at
# configure time from its own repository at a pinned commit, each file pinned by SHA-256, into the build tree; NOTICE
# credits it with these pins. Its licence (a choice of the MIT License or the public domain) was read in full on
# 2026-12-06: no clause on the use of AI. GraceUI takes it under the MIT License. Compiled once, apart from GraceUI's
# own code (stb_image_write.c, beside this file), with no stdio: GraceUI writes the bytes itself.
include(${CMAKE_CURRENT_LIST_DIR}/fetch.cmake)

set(GU_STB_COMMIT 6b5799bae8a1fe3792691ef4b72ae26434c3e799)  # nothings/stb, stb_image_write v1.19
set(GU_STB_WRITE_DIR ${CMAKE_BINARY_DIR}/_deps/stb-image-write-1.19)
gu_fetch(nothings/stb ${GU_STB_COMMIT} LICENSE ${GU_STB_WRITE_DIR}
  eb36e45c704dd0b59730115523e089b051852625b4db0a6fe76c991900af20e7)
gu_fetch(nothings/stb ${GU_STB_COMMIT} stb_image_write.h ${GU_STB_WRITE_DIR}
  5d89edc8bffd848f3e138b2a1dbec67aadbed591894bde16ade7c83dc233af9b)

add_library(gu_stb_image_write STATIC ${CMAKE_CURRENT_LIST_DIR}/stb_image_write.c)
target_include_directories(gu_stb_image_write SYSTEM PUBLIC ${GU_STB_WRITE_DIR})
set_target_properties(gu_stb_image_write PROPERTIES POSITION_INDEPENDENT_CODE ON)
