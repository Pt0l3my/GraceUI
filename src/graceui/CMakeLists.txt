# graceui.dll: the host (D69). Its exports are graceui.h's two (and, in a test build only, graceui_test.h's); ABI 1's
# table is abi_table.cpp's (D131).
# Its version resource says what the file is (D498).
enable_language(RC)
set(GU_RC_FLAGS 0x0)
set(GU_RC_SPECIAL "")
if(GRACEUI_TEST_EXPORTS)
  set(GU_RC_FLAGS 0x20)
  set(GU_RC_SPECIAL "\n      VALUE \"SpecialBuild\", \"with GraceUI's test exports: never a release\"")
endif()
configure_file(graceui.rc.in graceui.rc @ONLY)
add_library(graceui SHARED abi.cpp abi_table.cpp dllmain.cpp entry.cpp ${CMAKE_CURRENT_BINARY_DIR}/graceui.rc)
set_target_properties(graceui PROPERTIES PREFIX "" OUTPUT_NAME graceui)
target_link_libraries(graceui PRIVATE grace_host)
target_compile_definitions(graceui PRIVATE GRACEUI_BUILDING_DLL WIN32_LEAN_AND_MEAN NOMINMAX)
gu_own_code(graceui)
gu_dll_module(graceui)
# The loader enters at entry.cpp's function, which leaves the C++ runtime out as the process ends (D470).
if(MINGW)
  target_link_options(graceui PRIVATE -Wl,--entry=grace_dll_entry)
else()
  target_link_options(graceui PRIVATE /ENTRY:grace_dll_entry /RELEASE)  # /RELEASE: the file's own checksum in its header
endif()

# The GraceUI folder as it is installed (§2.7), laid out beside bin/ after each build: graceui.dll, LICENSE.txt,
# NOTICE.txt, fonts/ and the graceui.toml that lists them (D52), for a consumer's own tests to install from. A test
# build's folder carries the test exports and is never a release; the release job lays out its folder the same way,
# with the web app once it is built.
# Its web/ is the browser view's app as web/'s build leaves it (web/dist), or, in a test build before that exists, the
# harness's stand-in page, which the "pages" scenario loads for the session's cookie.
find_package(Python3 3.11 COMPONENTS Interpreter)
set(GU_WEB_COPY "")
if(EXISTS ${CMAKE_SOURCE_DIR}/web/dist/index.html)
  # An earlier build's files go first: each has its content's hash in its name, so they would stay beside the new ones.
  set(GU_WEB_COPY COMMAND ${CMAKE_COMMAND} -E rm -rf ${CMAKE_BINARY_DIR}/GraceUI/web
                  COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_SOURCE_DIR}/web/dist ${CMAKE_BINARY_DIR}/GraceUI/web)
elseif(GRACEUI_TEST_EXPORTS)
  set(GU_WEB_COPY COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_SOURCE_DIR}/tools/grace-harness/web
                  ${CMAKE_BINARY_DIR}/GraceUI/web)
endif()
if(Python3_FOUND)
  set(GU_FOLDER ${CMAKE_BINARY_DIR}/GraceUI)
  add_custom_command(TARGET graceui POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory ${GU_FOLDER}
    COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_FILE:graceui> ${GU_FOLDER}/graceui.dll
    COMMAND ${CMAKE_COMMAND} -E copy_if_different ${CMAKE_SOURCE_DIR}/LICENSE ${GU_FOLDER}/LICENSE.txt
    COMMAND ${CMAKE_COMMAND} -E copy_if_different ${CMAKE_SOURCE_DIR}/NOTICE ${GU_FOLDER}/NOTICE.txt
    COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_BINARY_DIR}/bin/fonts ${GU_FOLDER}/fonts
    ${GU_WEB_COPY}
    COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tools/release/manifest.py write ${GU_FOLDER}
    VERBATIM)
endif()
