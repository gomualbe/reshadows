cmake_minimum_required(VERSION 3.20)
project(ReShadows C CXX)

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
    src/platform/app.c src/platform/game.c src/platform/input.c src/platform/text.c
    src/platform/prepare.c
    # psprecomp's ISO9660 and PRX relocation, for preparing from the player's ISO
    third_party/psprecomp/tools/allegrexrecomp/container.c
    third_party/psprecomp/tools/allegrexrecomp/decode.c)
target_include_directories(reshadows PRIVATE third_party/stb third_party/psprecomp/tools/allegrexrecomp)
if(MSVC)
    target_compile_definitions(reshadows PRIVATE _CRT_SECURE_NO_WARNINGS)
endif()
target_link_libraries(reshadows PRIVATE rs_game psprecomp SDL3::SDL3-static)
add_custom_command(TARGET reshadows POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory ${PROJECT_SOURCE_DIR}/assets $<TARGET_FILE_DIR:reshadows>/assets)
