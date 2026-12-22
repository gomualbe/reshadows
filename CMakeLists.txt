cmake_minimum_required(VERSION 3.20)
project(ReShadows VERSION 0.1.0 LANGUAGES C CXX)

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
FetchContent_MakeAvailable(SDL3)

# Generated C from the user's BOOT.BIN (scripts/gen.ps1). Never committed.
set(RS_GEN_DIR "${PROJECT_BINARY_DIR}/gen" CACHE PATH "generated C directory")
file(GLOB RS_GEN_SRCS CONFIGURE_DEPENDS "${RS_GEN_DIR}/ts_*.c")

if(RS_GEN_SRCS)
    # the generated corpus is huge: build it once as its own library
    add_library(rs_game STATIC ${RS_GEN_SRCS})
    target_link_libraries(rs_game PRIVATE psprecomp)
    if(MSVC)
        target_compile_options(rs_game PRIVATE /W0 /O1 /MP)
    else()
        target_compile_options(rs_game PRIVATE -w -O1)
    endif()
else()
    # CI and fresh clones: the launcher alone, so every platform still builds.
    message(STATUS "ReShadows: no generated C in ${RS_GEN_DIR} -- building the launcher only")
    add_library(rs_game STATIC src/platform/nogame.c)
    target_compile_definitions(rs_game PUBLIC RS_NO_GAME=1)
endif()

add_executable(reshadows WIN32
    src/platform/app.c src/platform/uinput.c src/platform/uiscript.c src/platform/game.c src/platform/input.c src/platform/text.c src/platform/i18n.c
    src/platform/prepare.c
    # psprecomp's ISO9660 and PRX relocation, for preparing from the player's ISO
    third_party/psprecomp/tools/allegrexrecomp/container.c
    third_party/psprecomp/tools/allegrexrecomp/decode.c)
target_include_directories(reshadows PRIVATE third_party/stb third_party/psprecomp/tools/allegrexrecomp)
target_compile_definitions(reshadows PRIVATE RS_VERSION="${PROJECT_VERSION}")
if(MSVC)
    target_compile_definitions(reshadows PRIVATE _CRT_SECURE_NO_WARNINGS)
endif()
if(WIN32)
    enable_language(RC)
    # the icon, and a manifest that makes UTF-8 the code page: fopen() then takes any player's path
    target_sources(reshadows PRIVATE packaging/windows/reshadows.rc packaging/windows/reshadows.manifest)
endif()
target_link_libraries(reshadows PRIVATE rs_game psprecomp SDL3::SDL3-static)
if(UNIX AND NOT APPLE)
    target_link_options(reshadows PRIVATE -rdynamic)   # function names in the crash backtrace (reshadows.log)
endif()
add_custom_command(TARGET reshadows POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory ${PROJECT_SOURCE_DIR}/assets $<TARGET_FILE_DIR:reshadows>/assets)

# Optional ATRAC3plus music through FFmpeg (LGPL), loaded at run time, never linked.
if(WIN32)
    file(GLOB RS_FFMPEG_CANDIDATES "${CMAKE_SOURCE_DIR}/third_party_bin/ffmpeg/*/")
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
    elseif(UNIX AND NOT APPLE)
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
