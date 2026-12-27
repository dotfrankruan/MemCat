cmake_minimum_required(VERSION 3.16)

project(MemCat VERSION 1.0.0 LANGUAGES C)

include(GNUInstallDirs)
include(CTest)

# ---------------------------------------------------------------------------
# Options
# ---------------------------------------------------------------------------
option(MEMCAT_ENABLE_ASM "Build the optional AArch64 assembly backend" OFF)
option(MEMCAT_BUILD_TESTS "Build MemCat unit tests" ON)
option(MEMCAT_WARNINGS_AS_ERRORS "Treat compiler warnings as errors" OFF)
option(MEMCAT_NATIVE_ARCH "Optimise for the build machine (-mcpu=native / -march=native)" OFF)

string(TOLOWER "${CMAKE_SYSTEM_PROCESSOR}" MEMCAT_SYSTEM_PROCESSOR_LOWER)
if(MEMCAT_SYSTEM_PROCESSOR_LOWER MATCHES "^(aarch64|arm64|arm64e)$")
    set(MEMCAT_ARCH_AARCH64 ON)
else()
    set(MEMCAT_ARCH_AARCH64 OFF)
endif()

if(MEMCAT_ENABLE_ASM AND NOT MEMCAT_ARCH_AARCH64)
    message(FATAL_ERROR "MEMCAT_ENABLE_ASM=ON requires an AArch64 target (detected '${CMAKE_SYSTEM_PROCESSOR}')")
endif()

if(MEMCAT_ENABLE_ASM)
    enable_language(ASM)
endif()

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

# ---------------------------------------------------------------------------
# Build metadata
# ---------------------------------------------------------------------------
if(CMAKE_BUILD_TYPE)
    set(MEMCAT_BUILD_TYPE_NAME "${CMAKE_BUILD_TYPE}")
else()
    set(MEMCAT_BUILD_TYPE_NAME "multi-config")
endif()

if(MEMCAT_ARCH_AARCH64)
    set(MEMCAT_HAVE_NEON 1)
else()
    set(MEMCAT_HAVE_NEON 0)
endif()

if(MEMCAT_ENABLE_ASM)
    set(MEMCAT_HAVE_ASM 1)
else()
    set(MEMCAT_HAVE_ASM 0)
endif()

# ---------------------------------------------------------------------------
# Compiler flags
# ---------------------------------------------------------------------------
if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
    add_compile_options(-Wall -Wextra -Wshadow -Wformat=2 -Wundef)
    if(CMAKE_C_COMPILER_ID STREQUAL "GNU")
        # Bounded copies into fixed-size report strings are intentional.
        add_compile_options(-Wno-format-truncation)
    endif()
    if(MEMCAT_WARNINGS_AS_ERRORS)
        add_compile_options(-Werror)
    endif()
endif()

if(MEMCAT_NATIVE_ARCH AND CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
    add_compile_options($<$<COMPILE_LANGUAGE:C>:-mcpu=native>)
endif()

# ---------------------------------------------------------------------------
# Core library
# ---------------------------------------------------------------------------
set(MEMCAT_CORE_SOURCES
    src/stats.c
    src/util.c
    src/memory.c
    src/platform.c
    src/bench.c
    src/latency.c
    src/sweep.c
    src/scale.c
    src/output.c
    src/kernels.c
    src/kernels_neon.c
    src/kernels_scalar.c
)

if(MEMCAT_ENABLE_ASM)
    list(APPEND MEMCAT_CORE_SOURCES src/kernels_asm.S)
endif()

add_library(memcat_core STATIC ${MEMCAT_CORE_SOURCES})
target_include_directories(memcat_core PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
)
target_compile_features(memcat_core PUBLIC c_std_17)
set_target_properties(memcat_core PROPERTIES
    C_STANDARD 17
    C_STANDARD_REQUIRED ON
    C_EXTENSIONS OFF
)
target_compile_definitions(memcat_core PUBLIC
    MEMCAT_VERSION_STRING="${PROJECT_VERSION}"
    MEMCAT_BUILD_TYPE_NAME="${MEMCAT_BUILD_TYPE_NAME}"
    MEMCAT_HAVE_NEON=${MEMCAT_HAVE_NEON}
    MEMCAT_HAVE_ASM=${MEMCAT_HAVE_ASM}
)

# Keep the scalar baseline genuinely scalar: disable loop and SLP
# auto-vectorization (and GCC's loop-idiom-to-memset/memcpy pass) for this
# translation unit only.
if(CMAKE_C_COMPILER_ID MATCHES "Clang")
    set_source_files_properties(src/kernels_scalar.c PROPERTIES COMPILE_OPTIONS
        "-fno-vectorize;-fno-slp-vectorize")
elseif(CMAKE_C_COMPILER_ID STREQUAL "GNU")
    set_source_files_properties(src/kernels_scalar.c PROPERTIES COMPILE_OPTIONS
        "-fno-tree-vectorize;-fno-tree-slp-vectorize;-fno-tree-loop-distribute-patterns")
endif()

find_package(Threads REQUIRED)
target_link_libraries(memcat_core PUBLIC Threads::Threads)
if(UNIX AND NOT APPLE)
    # sqrt()/floorl() live in libm on Linux; macOS folds them into libSystem.
    target_link_libraries(memcat_core PUBLIC m)
endif()

# ---------------------------------------------------------------------------
# Command-line executable
# ---------------------------------------------------------------------------
add_executable(memcat src/main.c src/cli.c)
target_link_libraries(memcat PRIVATE memcat_core)
set_target_properties(memcat PROPERTIES
    C_STANDARD 17
    C_STANDARD_REQUIRED ON
    C_EXTENSIONS OFF
)

# ---------------------------------------------------------------------------
# Tests
# ---------------------------------------------------------------------------
if(MEMCAT_BUILD_TESTS AND BUILD_TESTING)
    function(memcat_add_test name)
        add_executable(${name} ${ARGN})
        target_link_libraries(${name} PRIVATE memcat_core)
        set_target_properties(${name} PROPERTIES
            C_STANDARD 17
            C_STANDARD_REQUIRED ON
            C_EXTENSIONS OFF
        )
        add_test(NAME ${name} COMMAND ${name})
    endfunction()

    memcat_add_test(test_util tests/test_util.c)
    memcat_add_test(test_kernels tests/test_kernels.c)
    memcat_add_test(test_platform tests/test_platform.c)
    memcat_add_test(test_bench tests/test_bench.c)
    memcat_add_test(test_latency tests/test_latency.c)
    memcat_add_test(test_sweep tests/test_sweep.c)
    memcat_add_test(test_scale tests/test_scale.c)
    memcat_add_test(test_output tests/test_output.c)

    add_test(NAME cli_tests
             COMMAND sh ${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_tests.sh
                     $<TARGET_FILE:memcat>
                     ${CMAKE_CURRENT_SOURCE_DIR}/tests/validate_exports.py)
    set_tests_properties(cli_tests PROPERTIES TIMEOUT 180)

    # Generated-code checks assume an optimizing build; skip them for Debug
    # configurations (e.g. sanitizer jobs) where loops are intentionally not
    # unrolled/optimized.
    if(MEMCAT_ARCH_AARCH64 AND NOT CMAKE_BUILD_TYPE STREQUAL "Debug")
        add_test(NAME inspect_kernels
                 COMMAND sh ${CMAKE_CURRENT_SOURCE_DIR}/scripts/inspect_kernels.sh
                         $<TARGET_FILE:memcat>)
        set_tests_properties(inspect_kernels PROPERTIES
            CONFIGURATIONS "Release;RelWithDebInfo;MinSizeRel")
    endif()
endif()
