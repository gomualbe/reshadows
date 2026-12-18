cmake_minimum_required(VERSION 3.20)
project(ReShadows C CXX)

set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 17)

option(PSPRECOMP_REAL_THREADS "cooperative host threads (needed to reach gameplay)" ON)
add_subdirectory(third_party/psprecomp EXCLUDE_FROM_ALL)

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

    add_executable(reshadows src/host/main.c)
    target_link_libraries(reshadows PRIVATE rs_game psprecomp)
else()
    message(STATUS "ReShadows: no generated C in ${RS_GEN_DIR} -- run scripts/gen first")
endif()
