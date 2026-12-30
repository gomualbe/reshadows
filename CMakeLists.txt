cmake_minimum_required(VERSION 3.20)
project(ReShadows VERSION 0.1.3 LANGUAGES C CXX)

# Windows: the C runtime is linked in, so players need no Visual C++ redistributable.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 17)

option(PSPRECOMP_REAL_THREADS "cooperative host threads (needed to reach gameplay)" ON)
add_subdirectory(third_party/psprecomp EXCLUDE_FROM_ALL)
# The runtime's hot paths (rasteriser, VFPU) are small static helpers: let the
# optimiser inline them even in RelWithDebInfo, whose default /Ob1 does not.
if(MSVC)
    target_compile_options(psprecomp PRIVATE $<$<NOT:$<CONFIG:Debug>>:/Ob2>)
endif()

# SDL3 (zlib): window, renderer, every controller, Steam Deck back buttons
include(FetchContent)
set(SDL_SHARED OFF CACHE BOOL "" FORCE)
set(SDL_STATIC ON CACHE BOOL "" FORCE)
set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
FetchContent_Declare(SDL3
    GIT_REPOSITORY https://github.com/libsdl-org/SDL.git
    GIT_TAG release-3.4.22
    GIT_SHALLOW TRUE)
# libchdr (BSD): discs kept as .chd. Its miniz unpacks .cso too.
set(CHDR_WANT_TESTS OFF CACHE BOOL "" FORCE)
FetchContent_Declare(chdr
    GIT_REPOSITORY https://github.com/rtissera/libchdr.git
    GIT_TAG v0.3.0
    GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(SDL3 chdr)
get_target_property(RS_MINIZ_DIR miniz SOURCE_DIR)
target_include_directories(miniz INTERFACE "${RS_MINIZ_DIR}")

# The game's code is not built here: the launcher makes it on the player's PC (src/platform/build.c) with what is in
# gamecode/. RS_CODE_ID changes when anything that shapes the result does, and then players' copies are made again.
file(GLOB RS_CODE_INPUTS CONFIGURE_DEPENDS
    third_party/psprecomp/tools/allegrexrecomp/*.c third_party/psprecomp/tools/allegrexrecomp/*.h
    gamecode/* gamecode/include/*)
list(APPEND RS_CODE_INPUTS "${PROJECT_SOURCE_DIR}/config/hints.toml" "${PROJECT_SOURCE_DIR}/src/platform/build.c")
set(RS_CODE_HEADERS cpu.h mem.h dispatch.h recomp_rt.h vfpu.h hle.h)
foreach(h ${RS_CODE_HEADERS})
    list(APPEND RS_CODE_INPUTS "${PROJECT_SOURCE_DIR}/third_party/psprecomp/include/psprecomp/${h}")
endforeach()
set(RS_CODE_TEXT "")
foreach(f ${RS_CODE_INPUTS})
    if(NOT IS_DIRECTORY "${f}")
        file(READ "${f}" t)
        string(REPLACE "\r" "" t "${t}")        # the same on every checkout
        string(SHA256 t "${t}")
        string(APPEND RS_CODE_TEXT "${t}")
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${f}")
    endif()
endforeach()
string(SHA256 RS_CODE_ID "${RS_CODE_TEXT}")
string(SUBSTRING "${RS_CODE_ID}" 0 12 RS_CODE_ID)
file(STRINGS gamecode/exports.def RS_EXPORTS REGEX "^    ")

add_executable(reshadows WIN32
    src/platform/app.c src/platform/uinput.c src/platform/uiscript.c src/platform/game.c src/platform/input.c src/platform/text.c src/platform/i18n.c
    src/platform/prepare.c src/platform/disc.c src/platform/build.c
    # psprecomp's PRX relocation, for preparing from the player's copy
    third_party/psprecomp/tools/allegrexrecomp/container.c
    third_party/psprecomp/tools/allegrexrecomp/decode.c)
target_include_directories(reshadows PRIVATE third_party/stb third_party/psprecomp/tools/allegrexrecomp)
target_compile_definitions(reshadows PRIVATE RS_VERSION="${PROJECT_VERSION}" RS_CODE_ID="${RS_CODE_ID}")
if(MSVC)
    target_compile_definitions(reshadows PRIVATE _CRT_SECURE_NO_WARNINGS)
endif()
if(WIN32)
    enable_language(RC)
    # the icon, and a manifest that makes UTF-8 the code page: fopen() then takes any player's path
    target_sources(reshadows PRIVATE packaging/windows/reshadows.rc packaging/windows/reshadows.manifest)
endif()
target_link_libraries(reshadows PRIVATE psprecomp SDL3::SDL3-static chdr-static miniz)
# The game's library calls the runtime inside this program: keep and export what it uses.
if(WIN32)
    target_sources(reshadows PRIVATE gamecode/exports.def)
else()
    set_target_properties(reshadows PROPERTIES ENABLE_EXPORTS ON)   # also names in the crash backtrace
    foreach(e ${RS_EXPORTS})
        string(REGEX MATCH "psp_[a-z0-9_]+" e "${e}")
        target_link_options(reshadows PRIVATE "LINKER:-u,$<$<BOOL:${APPLE}>:_>${e}")
    endforeach()
endif()
set(RS_KIT $<TARGET_FILE_DIR:reshadows>/gamecode)
add_dependencies(reshadows allegrexrecomp)
set(RS_KIT_FILES config/hints.toml gamecode/module.c)
if(WIN32)
    list(APPEND RS_KIT_FILES $<TARGET_LINKER_FILE:reshadows>)
    set_target_properties(reshadows PROPERTIES ENABLE_EXPORTS ON)
elseif(APPLE)
    list(APPEND RS_KIT_FILES gamecode/libSystem.tbd)
endif()
list(TRANSFORM RS_CODE_HEADERS PREPEND "${PROJECT_SOURCE_DIR}/third_party/psprecomp/include/psprecomp/" OUTPUT_VARIABLE RS_KIT_HEADERS)
add_custom_command(TARGET reshadows POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory ${RS_KIT}/include/psprecomp
    COMMAND ${CMAKE_COMMAND} -E copy ${RS_KIT_FILES} $<TARGET_FILE:allegrexrecomp> ${RS_KIT}
    COMMAND ${CMAKE_COMMAND} -E copy_directory gamecode/include ${RS_KIT}/include
    COMMAND ${CMAKE_COMMAND} -E copy ${RS_KIT_HEADERS} ${RS_KIT}/include/psprecomp
    WORKING_DIRECTORY ${PROJECT_SOURCE_DIR})
add_custom_command(TARGET reshadows POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory ${PROJECT_SOURCE_DIR}/assets $<TARGET_FILE_DIR:reshadows>/assets)

# Optional ATRAC3plus music through FFmpeg (LGPL), loaded at run time, never linked.
if(WIN32)
    file(GLOB RS_FFMPEG_CANDIDATES "${CMAKE_SOURCE_DIR}/third_party_bin/ffmpeg/*/")
elseif(APPLE)
    file(GLOB RS_FFMPEG_CANDIDATES "${CMAKE_SOURCE_DIR}/third_party_bin/ffmpeg-mac/*/")
else()
    file(GLOB RS_FFMPEG_CANDIDATES "${CMAKE_SOURCE_DIR}/third_party_bin/ffmpeg-linux/*/")
endif()
set(RS_FFMPEG_DEFAULT "")
if(RS_FFMPEG_CANDIDATES)
    list(GET RS_FFMPEG_CANDIDATES 0 RS_FFMPEG_DEFAULT)
endif()
set(RS_FFMPEG_DIR "${RS_FFMPEG_DEFAULT}" CACHE PATH "FFmpeg shared build (include/, bin/) for music; optional")
target_sources(reshadows PRIVATE src/platform/atrac_ffmpeg.c src/platform/mpeg_ffmpeg.c)
if(RS_FFMPEG_DIR AND EXISTS "${RS_FFMPEG_DIR}/include/libavcodec/avcodec.h")
    message(STATUS "ReShadows: ATRAC3plus music via FFmpeg from ${RS_FFMPEG_DIR}")
    set_source_files_properties(src/platform/atrac_ffmpeg.c src/platform/mpeg_ffmpeg.c PROPERTIES
        COMPILE_DEFINITIONS RS_HAVE_FFMPEG=1
        INCLUDE_DIRECTORIES "${RS_FFMPEG_DIR}/include")
    if(WIN32)
        foreach(dll avutil-60 swresample-6 avcodec-62 avformat-62)
            add_custom_command(TARGET reshadows POST_BUILD
                COMMAND ${CMAKE_COMMAND} -E copy_if_different "${RS_FFMPEG_DIR}/bin/${dll}.dll" $<TARGET_FILE_DIR:reshadows>)
        endforeach()
    elseif(APPLE)
        foreach(so libavutil.60 libswresample.6 libavcodec.62 libavformat.62)
            add_custom_command(TARGET reshadows POST_BUILD
                COMMAND ${CMAKE_COMMAND} -E copy_if_different "${RS_FFMPEG_DIR}/lib/${so}.dylib" $<TARGET_FILE_DIR:reshadows>/${so}.dylib)
        endforeach()
    else()
        foreach(so libavutil.so.60 libswresample.so.6 libavcodec.so.62 libavformat.so.62)
            add_custom_command(TARGET reshadows POST_BUILD
                COMMAND ${CMAKE_COMMAND} -E copy_if_different "${RS_FFMPEG_DIR}/lib/${so}" $<TARGET_FILE_DIR:reshadows>/${so})
        endforeach()
    endif()
else()
    message(STATUS "ReShadows: no FFmpeg found -- music will be silent")
endif()

# cmake --build <dir> --target test_input && ctest --test-dir <dir>
enable_testing()
add_executable(test_input EXCLUDE_FROM_ALL tests/test_input.c src/platform/input.c)
target_link_libraries(test_input PRIVATE SDL3::SDL3-static)
add_test(NAME input COMMAND test_input)
# made-up discs of every kind; --target test_disc
find_package(Python3 COMPONENTS Interpreter)
add_executable(test_disc EXCLUDE_FROM_ALL tests/test_disc.c src/platform/disc.c)
target_link_libraries(test_disc PRIVATE chdr-static miniz)
if(MSVC)
    target_compile_definitions(test_disc PRIVATE _CRT_SECURE_NO_WARNINGS)
endif()
if(Python3_FOUND)
    add_test(NAME disc COMMAND ${Python3_EXECUTABLE} ${PROJECT_SOURCE_DIR}/tests/disc_images.py $<TARGET_FILE:test_disc>)
endif()
