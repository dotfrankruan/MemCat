# 3.21 is the first release that knows C_STANDARD 17 / c_std_17.
cmake_minimum_required(VERSION 3.21)

project(MemCat VERSION 1.1.0 LANGUAGES C)

include(GNUInstallDirs)
include(CTest)
include(CheckCSourceCompiles)
include(CheckCCompilerFlag)

# ---------------------------------------------------------------------------
# Options
# ---------------------------------------------------------------------------
option(MEMCAT_ENABLE_ASM "Build the optional hand-written assembly backends for the target architecture" OFF)
option(MEMCAT_BUILD_TESTS "Build MemCat unit tests" ON)
option(MEMCAT_WARNINGS_AS_ERRORS "Treat compiler warnings as errors" OFF)
option(MEMCAT_NATIVE_ARCH "Tune scheduling for the build machine (-mtune=native; never enables extra ISA extensions)" OFF)
option(MEMCAT_ENABLE_AVX512 "Build the x86-64 AVX-512F backend when the toolchain supports it" ON)
option(MEMCAT_ENABLE_SVE "Build the AArch64 SVE/SVE2 backends when the toolchain supports them" ON)
option(MEMCAT_ENABLE_RVV "Build the RISC-V RVV 1.0 backend when the toolchain supports it" ON)
option(MEMCAT_ENABLE_VSX "Build the POWER VSX backend when the toolchain supports it" ON)
option(MEMCAT_COMPILE_ONLY "Compile the core library only (no executable/tests); for compile-only cross validation" OFF)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

# ---------------------------------------------------------------------------
# Target architecture
# ---------------------------------------------------------------------------
string(TOLOWER "${CMAKE_SYSTEM_PROCESSOR}" MEMCAT_PROC_LOWER)
set(MEMCAT_TARGET_ARCH "${MEMCAT_PROC_LOWER}")

# On Apple platforms CMAKE_SYSTEM_PROCESSOR is the host arch even when
# CMAKE_OSX_ARCHITECTURES requests a single cross-architecture slice.
if(APPLE AND CMAKE_OSX_ARCHITECTURES)
    list(LENGTH CMAKE_OSX_ARCHITECTURES MEMCAT_OSX_ARCH_COUNT)
    if(MEMCAT_OSX_ARCH_COUNT EQUAL 1)
        string(TOLOWER "${CMAKE_OSX_ARCHITECTURES}" MEMCAT_TARGET_ARCH)
    else()
        set(MEMCAT_TARGET_ARCH "universal")
    endif()
endif()

set(MEMCAT_ARCH "unknown")
set(MEMCAT_ARCH_AARCH64 OFF)
set(MEMCAT_ARCH_X86_64 OFF)
set(MEMCAT_ARCH_RISCV64 OFF)
set(MEMCAT_ARCH_PPC64LE OFF)

if(MEMCAT_TARGET_ARCH MATCHES "^(aarch64|arm64|arm64e)$")
    set(MEMCAT_ARCH "aarch64")
    set(MEMCAT_ARCH_AARCH64 ON)
elseif(MEMCAT_TARGET_ARCH MATCHES "^(x86_64|amd64|x64)$")
    set(MEMCAT_ARCH "x86_64")
    set(MEMCAT_ARCH_X86_64 ON)
elseif(MEMCAT_TARGET_ARCH MATCHES "^(riscv64|rv64.*)$")
    set(MEMCAT_ARCH "riscv64")
    set(MEMCAT_ARCH_RISCV64 ON)
elseif(MEMCAT_TARGET_ARCH MATCHES "^(ppc64le|powerpc64le|ppc64|powerpc64)$")
    if(MEMCAT_TARGET_ARCH MATCHES "le$")
        set(MEMCAT_ARCH "ppc64le")
        set(MEMCAT_ARCH_PPC64LE ON)
    else()
        set(MEMCAT_ARCH "ppc64")
    endif()
endif()

message(STATUS "MemCat target architecture: ${MEMCAT_ARCH}")

if(MEMCAT_ENABLE_ASM AND NOT (MEMCAT_ARCH_AARCH64 OR MEMCAT_ARCH_X86_64 OR
                               MEMCAT_ARCH_RISCV64 OR MEMCAT_ARCH_PPC64LE))
    message(FATAL_ERROR "MEMCAT_ENABLE_ASM=ON has no assembly backends for '${MEMCAT_ARCH}' "
                        "(supported: aarch64, x86_64, riscv64, ppc64le)")
endif()
if(MEMCAT_ENABLE_ASM AND MSVC AND NOT CMAKE_C_COMPILER_ID MATCHES "Clang")
    message(FATAL_ERROR "MEMCAT_ENABLE_ASM=ON needs a GNU-compatible assembler (GCC/Clang/MinGW); "
                        "MSVC cannot build the .S sources")
endif()

if(MEMCAT_ENABLE_ASM)
    enable_language(ASM)
endif()

# ---------------------------------------------------------------------------
# Build metadata
# ---------------------------------------------------------------------------
if(CMAKE_BUILD_TYPE)
    set(MEMCAT_BUILD_TYPE_NAME "${CMAKE_BUILD_TYPE}")
else()
    set(MEMCAT_BUILD_TYPE_NAME "multi-config")
endif()

set(MEMCAT_HAVE_NEON 0)
set(MEMCAT_HAVE_ASM 0)
set(MEMCAT_HAVE_SVE 0)
set(MEMCAT_HAVE_SVE2 0)
set(MEMCAT_HAVE_SSE2 0)
set(MEMCAT_HAVE_AVX2 0)
set(MEMCAT_HAVE_AVX512 0)
set(MEMCAT_HAVE_RVV 0)
set(MEMCAT_HAVE_VSX 0)
# Hand-written assembly twins of the intrinsics backends (MEMCAT_ENABLE_ASM).
set(MEMCAT_ASM_ISAS SSE2_ASM AVX2_ASM AVX512_ASM SVE_ASM SVE2_ASM RVV_ASM VSX_ASM)
foreach(_isa IN LISTS MEMCAT_ASM_ISAS)
    set(MEMCAT_HAVE_${_isa} 0)
endforeach()

if(MEMCAT_ARCH_AARCH64)
    set(MEMCAT_HAVE_NEON 1)
endif()
if(MEMCAT_ENABLE_ASM AND MEMCAT_ARCH_AARCH64)
    set(MEMCAT_HAVE_ASM 1)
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
elseif(MSVC)
    add_compile_options(/W3)
    if(MEMCAT_WARNINGS_AS_ERRORS)
        add_compile_options(/WX)
    endif()
endif()

if(MEMCAT_ARCH_X86_64 AND CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
    # Some distro toolchains (e.g. Ubuntu 26.04) default to an x86-64-v3
    # baseline.  Keep every translation unit at plain x86-64 (SSE2) so only
    # the per-backend translation units carry optional ISA extensions.
    add_compile_options($<$<COMPILE_LANGUAGE:C>:-march=x86-64>)
endif()

# -march=x86-64 does not undo ISA flags the user passes in CMAKE_C_FLAGS (for
# example -mavx2), which would leak optional instructions into the baseline
# translation units and crash with SIGILL on older CPUs.  Catch that at
# configure time.
if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
    set(MEMCAT_SAVED_REQUIRED_FLAGS "${CMAKE_REQUIRED_FLAGS}")
    if(MEMCAT_ARCH_X86_64)
        set(CMAKE_REQUIRED_FLAGS "${CMAKE_REQUIRED_FLAGS} -march=x86-64")
        set(MEMCAT_BASELINE_PROBE "defined(__AVX__) || defined(__AVX2__) || defined(__AVX512F__)")
    elseif(MEMCAT_ARCH_AARCH64)
        set(MEMCAT_BASELINE_PROBE "defined(__ARM_FEATURE_SVE)")
    elseif(MEMCAT_ARCH_RISCV64)
        set(MEMCAT_BASELINE_PROBE "defined(__riscv_vector)")
    else()
        set(MEMCAT_BASELINE_PROBE "0")
    endif()
    # Re-run on every configure so changed CMAKE_C_FLAGS are re-checked.
    unset(MEMCAT_BASELINE_ISA_CLEAN CACHE)
    check_c_source_compiles("
#if ${MEMCAT_BASELINE_PROBE}
#error optional ISA extension enabled for baseline code
#endif
int main(void) { return 0; }" MEMCAT_BASELINE_ISA_CLEAN)
    set(CMAKE_REQUIRED_FLAGS "${MEMCAT_SAVED_REQUIRED_FLAGS}")
    if(NOT MEMCAT_BASELINE_ISA_CLEAN)
        string(CONCAT MEMCAT_BASELINE_MSG
            "The compiler flags (CMAKE_C_FLAGS: '${CMAKE_C_FLAGS}') enable an optional ISA "
            "extension (${MEMCAT_BASELINE_PROBE}) for every translation unit. MemCat needs "
            "baseline code outside the per-backend files so runtime dispatch stays safe; "
            "remove flags such as -mavx2/-march=native/-march=...+sve/-march=rv64gcv.")
        if(MEMCAT_ARCH_X86_64)
            message(FATAL_ERROR "${MEMCAT_BASELINE_MSG}")
        else()
            message(WARNING "${MEMCAT_BASELINE_MSG}")
        endif()
    endif()
endif()

if(MEMCAT_NATIVE_ARCH AND CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
    # Tuning only: never enable optional ISA extensions for the whole
    # executable (dispatch/portability requires baseline code everywhere
    # outside the per-backend translation units).
    check_c_compiler_flag("-mtune=native" MEMCAT_HAVE_MTUNE_NATIVE)
    if(MEMCAT_HAVE_MTUNE_NATIVE)
        add_compile_options($<$<COMPILE_LANGUAGE:C>:-mtune=native>)
    endif()
endif()

# ---------------------------------------------------------------------------
# Optional ISA detection (per backend translation unit, never global flags)
# ---------------------------------------------------------------------------
set(MEMCAT_MSVC_STYLE OFF)
if(MSVC AND NOT CMAKE_C_COMPILER_ID MATCHES "Clang")
    set(MEMCAT_MSVC_STYLE ON)
endif()

set(MEMCAT_APPLE_CLANG OFF)
if(APPLE AND CMAKE_C_COMPILER_ID MATCHES "Clang")
    set(MEMCAT_APPLE_CLANG ON)
endif()

# memcat_try_isa(<out_var> <source> <flag-set>...)
# Each flag-set is a single space-separated string, e.g. "-mcpu=power8 -mvsx".
# Sets <out_var> to ON and <out_var>_FLAGS to the first flag list that
# compiles <source>.  Optional ISA flags are applied only to the backend source
# file that needs them.
function(memcat_try_isa out_var source)
    set(_saved_try_type "${CMAKE_TRY_COMPILE_TARGET_TYPE}")
    set(_saved_required_flags "${CMAKE_REQUIRED_FLAGS}")
    set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)
    set(${out_var} OFF PARENT_SCOPE)
    set(${out_var}_FLAGS "" PARENT_SCOPE)
    foreach(_flags IN LISTS ARGN)
        string(REPLACE ";" " " _flags_space "${_flags}")
        set(CMAKE_REQUIRED_FLAGS "${_flags_space}")
        string(MAKE_C_IDENTIFIER "MEMCAT_ISA_${out_var}_${_flags_space}" _cache_var)
        unset(${_cache_var} CACHE)
        check_c_source_compiles("${source}" ${_cache_var})
        if(${_cache_var})
            separate_arguments(_flag_list UNIX_COMMAND "${_flags_space}")
            set(${out_var} ON PARENT_SCOPE)
            set(${out_var}_FLAGS "${_flag_list}" PARENT_SCOPE)
            set(CMAKE_TRY_COMPILE_TARGET_TYPE "${_saved_try_type}")
            set(CMAKE_REQUIRED_FLAGS "${_saved_required_flags}")
            return()
        endif()
    endforeach()
    set(CMAKE_TRY_COMPILE_TARGET_TYPE "${_saved_try_type}")
    set(CMAKE_REQUIRED_FLAGS "${_saved_required_flags}")
endfunction()

set(_src_sse2 "#include <emmintrin.h>\nint main(void){ __m128i a=_mm_setzero_si128(); a=_mm_xor_si128(a,_mm_loadu_si128((const __m128i*)0)); _mm_storeu_si128((__m128i*)0,a); return 0; }")
set(_src_avx2 "#include <immintrin.h>\nint main(void){ __m256i a=_mm256_setzero_si256(); a=_mm256_xor_si256(a,_mm256_loadu_si256((const __m256i*)0)); _mm256_storeu_si256((__m256i*)0,a); return 0; }")
set(_src_avx512 "#include <immintrin.h>\nint main(void){ __m512i a=_mm512_setzero_si512(); a=_mm512_xor_si512(a,_mm512_loadu_si512((const void*)0)); _mm512_storeu_si512((void*)0,a); return 0; }")
set(_src_sve "#include <arm_sve.h>\nint main(void){ svbool_t pg=svptrue_b8(); svuint8_t a=svld1_u8(pg,(const unsigned char*)0); a=sveor_u8_x(pg,a,a); svst1_u8(pg,(unsigned char*)0,a); return (int)svcntb()*0; }")
set(_src_sve2 "#include <arm_sve.h>\nint main(void){ svbool_t pg=svptrue_b8(); svuint8_t a=svld1_u8(pg,(const unsigned char*)0); a=sveor_u8_x(pg,a,a); a=svbcax_u8(a,a,a); svst1_u8(pg,(unsigned char*)0,a); return (int)svcntb()*0; }")
set(_src_rvv "#include <riscv_vector.h>\n#include <stdint.h>\n#include <stddef.h>\nint main(void){ size_t vl=__riscv_vsetvl_e64m1((size_t)4); vuint64m1_t v=__riscv_vle64_v_u64m1((const uint64_t*)0, vl); v=__riscv_vxor_vv_u64m1(v,v,vl); __riscv_vse64_v_u64m1((uint64_t*)0,v,vl); vuint64m1_t z=__riscv_vmv_v_x_u64m1((uint64_t)0, vl); vuint64m1_t r=__riscv_vredxor_vs_u64m1_u64m1(v,z,vl); return (int)__riscv_vmv_x_s_u64m1_u64(r)+(int)__riscv_vsetvlmax_e64m1()*0; }")
set(_src_vsx "#include <altivec.h>\nint main(void){ vector unsigned char v=vec_xl(0,(const unsigned char*)0); vector unsigned char w=vec_xor(v,v); vec_xst(w,0,(unsigned char*)0); return 0; }")

if(MEMCAT_ARCH_X86_64)
    if(MEMCAT_MSVC_STYLE)
        set(MEMCAT_HAVE_SSE2 1)
        set(MEMCAT_SSE2_FLAGS "")
        memcat_try_isa(MEMCAT_HAVE_AVX2 "${_src_avx2}" "/arch:AVX2")
        if(MEMCAT_ENABLE_AVX512)
            memcat_try_isa(MEMCAT_HAVE_AVX512 "${_src_avx512}" "/arch:AVX512")
        endif()
    else()
        memcat_try_isa(MEMCAT_HAVE_SSE2 "${_src_sse2}" "-msse2")
        memcat_try_isa(MEMCAT_HAVE_AVX2 "${_src_avx2}" "-mavx2")
        if(MEMCAT_ENABLE_AVX512)
            memcat_try_isa(MEMCAT_HAVE_AVX512 "${_src_avx512}" "-mavx512f")
        endif()
    endif()
elseif(MEMCAT_ARCH_AARCH64 AND MEMCAT_ENABLE_SVE AND NOT MEMCAT_MSVC_STYLE)
    if(MEMCAT_APPLE_CLANG)
        # Apple Clang targets Apple Silicon CPU features (e.g. FEAT_SHA3) by
        # default and may emit SHA3 EOR3 in baseline/SVE code.  -mcpu=generic
        # restricts code generation to the requested architecture features so
        # SVE/SVE2/NEON kernels only use the ISA they are runtime-gated on.
        memcat_try_isa(MEMCAT_HAVE_SVE "${_src_sve}"
            "-mcpu=generic -march=armv8.2-a+sve"
            "-mcpu=generic -march=armv8-a+sve")
        memcat_try_isa(MEMCAT_HAVE_SVE2 "${_src_sve2}"
            "-mcpu=generic -march=armv8.5-a+sve2"
            "-mcpu=generic -march=armv9-a+sve2")
    else()
        memcat_try_isa(MEMCAT_HAVE_SVE "${_src_sve}"
            "-march=armv8.2-a+sve" "-march=armv8-a+sve")
        memcat_try_isa(MEMCAT_HAVE_SVE2 "${_src_sve2}"
            "-march=armv8.5-a+sve2" "-march=armv9-a+sve2")
    endif()
elseif(MEMCAT_ARCH_RISCV64 AND MEMCAT_ENABLE_RVV AND NOT MEMCAT_MSVC_STYLE)
    memcat_try_isa(MEMCAT_HAVE_RVV "${_src_rvv}" "-march=rv64gcv" "-march=rv64gcv1p0")
elseif(MEMCAT_ARCH_PPC64LE AND MEMCAT_ENABLE_VSX AND NOT MEMCAT_MSVC_STYLE)
    memcat_try_isa(MEMCAT_HAVE_VSX "${_src_vsx}"
        "-mcpu=power8 -mvsx -maltivec" "-mcpu=power9 -mvsx -maltivec" "-mvsx -maltivec")
endif()

# Assembly twins exist only where the matching intrinsics backend was
# accepted by the toolchain (same ISA, same runtime gate).
if(MEMCAT_ENABLE_ASM AND MEMCAT_ARCH_X86_64)
    set(MEMCAT_HAVE_SSE2_ASM ${MEMCAT_HAVE_SSE2})
    set(MEMCAT_HAVE_AVX2_ASM ${MEMCAT_HAVE_AVX2})
    set(MEMCAT_HAVE_AVX512_ASM ${MEMCAT_HAVE_AVX512})
endif()
if(MEMCAT_ENABLE_ASM AND MEMCAT_ARCH_AARCH64)
    set(MEMCAT_HAVE_SVE_ASM ${MEMCAT_HAVE_SVE})
    set(MEMCAT_HAVE_SVE2_ASM ${MEMCAT_HAVE_SVE2})
endif()
if(MEMCAT_ENABLE_ASM AND MEMCAT_ARCH_RISCV64)
    set(MEMCAT_HAVE_RVV_ASM ${MEMCAT_HAVE_RVV})
endif()
if(MEMCAT_ENABLE_ASM AND MEMCAT_ARCH_PPC64LE)
    set(MEMCAT_HAVE_VSX_ASM ${MEMCAT_HAVE_VSX})
endif()

# Normalize booleans to 0/1 for C preprocessor definitions.
foreach(_isa NEON ASM SVE SVE2 SSE2 AVX2 AVX512 RVV VSX ${MEMCAT_ASM_ISAS})
    if(MEMCAT_HAVE_${_isa})
        set(MEMCAT_HAVE_${_isa} 1)
    else()
        set(MEMCAT_HAVE_${_isa} 0)
    endif()
endforeach()

message(STATUS "MemCat backends compiled: NEON=${MEMCAT_HAVE_NEON} ASM=${MEMCAT_HAVE_ASM} SVE=${MEMCAT_HAVE_SVE} SVE2=${MEMCAT_HAVE_SVE2} SSE2=${MEMCAT_HAVE_SSE2} AVX2=${MEMCAT_HAVE_AVX2} AVX512=${MEMCAT_HAVE_AVX512} RVV=${MEMCAT_HAVE_RVV} VSX=${MEMCAT_HAVE_VSX}")
set(_asm_status "")
foreach(_isa IN LISTS MEMCAT_ASM_ISAS)
    string(APPEND _asm_status " ${_isa}=${MEMCAT_HAVE_${_isa}}")
endforeach()
message(STATUS "MemCat assembly backends compiled:${_asm_status}")

# Optional ISA backends are dropped silently when the toolchain cannot build
# them.  CI (or packagers) can list the backends a build must contain, e.g.
# -DMEMCAT_REQUIRE_BACKENDS="sse2;avx2;avx512", to turn that into an error.
set(MEMCAT_REQUIRE_BACKENDS "" CACHE STRING
    "Backends that must be compiled (neon;asm;sve;sve2;sse2;avx2;avx512;rvv;vsx or <isa>-asm, e.g. avx2-asm); configure fails otherwise")
set(MEMCAT_MISSING_BACKENDS "")
foreach(_backend IN LISTS MEMCAT_REQUIRE_BACKENDS)
    string(TOUPPER "${_backend}" _isa)
    string(REPLACE "-" "_" _isa "${_isa}")
    if(NOT _isa MATCHES "^(NEON|ASM|SVE|SVE2|SSE2|AVX2|AVX512|RVV|VSX)(_ASM)?$" OR _isa STREQUAL "ASM_ASM")
        message(FATAL_ERROR "MEMCAT_REQUIRE_BACKENDS: unknown backend '${_backend}'")
    endif()
    if(NOT MEMCAT_HAVE_${_isa})
        list(APPEND MEMCAT_MISSING_BACKENDS "${_backend}")
    endif()
endforeach()
if(MEMCAT_MISSING_BACKENDS)
    message(FATAL_ERROR "Required backends were not compiled: ${MEMCAT_MISSING_BACKENDS} "
                        "(see the 'MemCat backends compiled' line and the ISA probe results above)")
endif()

# ---------------------------------------------------------------------------
# Core library
# ---------------------------------------------------------------------------
set(MEMCAT_CORE_SOURCES
    src/stats.c
    src/thread.c
    src/util.c
    src/memory.c
    src/cpu_features.c
    src/platform.c
    src/bench.c
    src/latency.c
    src/sweep.c
    src/scale.c
    src/compare.c
    src/output.c
    src/kernels.c
    src/kernels_scalar.c
    src/kernels_neon.c
    src/kernels_sse2.c
    src/kernels_avx2.c
    src/kernels_avx512.c
    src/kernels_sve.c
    src/kernels_sve2.c
    src/kernels_rvv.c
    src/kernels_vsx.c
)

if(MEMCAT_HAVE_ASM)
    list(APPEND MEMCAT_CORE_SOURCES src/kernels_asm.S)
endif()
if(MEMCAT_HAVE_SSE2_ASM OR MEMCAT_HAVE_AVX2_ASM OR MEMCAT_HAVE_AVX512_ASM)
    list(APPEND MEMCAT_CORE_SOURCES src/kernels_x86_asm.S)
endif()
if(MEMCAT_HAVE_SVE_ASM OR MEMCAT_HAVE_SVE2_ASM)
    list(APPEND MEMCAT_CORE_SOURCES src/kernels_sve_asm.S)
endif()
if(MEMCAT_HAVE_RVV_ASM)
    list(APPEND MEMCAT_CORE_SOURCES src/kernels_rvv_asm.S)
endif()
if(MEMCAT_HAVE_VSX_ASM)
    list(APPEND MEMCAT_CORE_SOURCES src/kernels_vsx_asm.S)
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
    MEMCAT_HOST_ARCH="${MEMCAT_ARCH}"
    MEMCAT_HAVE_NEON=${MEMCAT_HAVE_NEON}
    MEMCAT_HAVE_ASM=${MEMCAT_HAVE_ASM}
    MEMCAT_HAVE_SVE=${MEMCAT_HAVE_SVE}
    MEMCAT_HAVE_SVE2=${MEMCAT_HAVE_SVE2}
    MEMCAT_HAVE_SSE2=${MEMCAT_HAVE_SSE2}
    MEMCAT_HAVE_AVX2=${MEMCAT_HAVE_AVX2}
    MEMCAT_HAVE_AVX512=${MEMCAT_HAVE_AVX512}
    MEMCAT_HAVE_RVV=${MEMCAT_HAVE_RVV}
    MEMCAT_HAVE_VSX=${MEMCAT_HAVE_VSX}
    MEMCAT_HAVE_SSE2_ASM=${MEMCAT_HAVE_SSE2_ASM}
    MEMCAT_HAVE_AVX2_ASM=${MEMCAT_HAVE_AVX2_ASM}
    MEMCAT_HAVE_AVX512_ASM=${MEMCAT_HAVE_AVX512_ASM}
    MEMCAT_HAVE_SVE_ASM=${MEMCAT_HAVE_SVE_ASM}
    MEMCAT_HAVE_SVE2_ASM=${MEMCAT_HAVE_SVE2_ASM}
    MEMCAT_HAVE_RVV_ASM=${MEMCAT_HAVE_RVV_ASM}
    MEMCAT_HAVE_VSX_ASM=${MEMCAT_HAVE_VSX_ASM}
)

# Apply optional-ISA flags only to the translation unit that implements them.
if(MEMCAT_HAVE_SSE2 AND MEMCAT_HAVE_SSE2_FLAGS)
    set_source_files_properties(src/kernels_sse2.c PROPERTIES COMPILE_OPTIONS "${MEMCAT_HAVE_SSE2_FLAGS}")
endif()
if(MEMCAT_HAVE_AVX2)
    set_source_files_properties(src/kernels_avx2.c PROPERTIES COMPILE_OPTIONS "${MEMCAT_HAVE_AVX2_FLAGS}")
endif()
if(MEMCAT_HAVE_AVX512)
    set_source_files_properties(src/kernels_avx512.c PROPERTIES COMPILE_OPTIONS "${MEMCAT_HAVE_AVX512_FLAGS}")
endif()
if(MEMCAT_HAVE_NEON AND MEMCAT_APPLE_CLANG)
    # Keep baseline NEON free of Apple-Silicon-only optional extensions (SHA3).
    set_source_files_properties(src/kernels_neon.c PROPERTIES COMPILE_OPTIONS "-mcpu=generic")
endif()
if(MEMCAT_HAVE_SVE)
    set_source_files_properties(src/kernels_sve.c PROPERTIES COMPILE_OPTIONS "${MEMCAT_HAVE_SVE_FLAGS}")
endif()
if(MEMCAT_HAVE_SVE2)
    set_source_files_properties(src/kernels_sve2.c PROPERTIES COMPILE_OPTIONS "${MEMCAT_HAVE_SVE2_FLAGS}")
endif()
if(MEMCAT_HAVE_RVV)
    set_source_files_properties(src/kernels_rvv.c PROPERTIES COMPILE_OPTIONS "${MEMCAT_HAVE_RVV_FLAGS}")
endif()
if(MEMCAT_HAVE_VSX)
    set_source_files_properties(src/kernels_vsx.c PROPERTIES COMPILE_OPTIONS "${MEMCAT_HAVE_VSX_FLAGS}")
endif()
# Assembly twins are assembled with their intrinsics backend's ISA flags.  The
# SVE file holds both sve-asm and sve2-asm, so it needs SVE2 when sve2-asm is
# built (sve-asm itself contains no SVE2 instructions; inspect_kernels checks).
if(MEMCAT_HAVE_SVE2_ASM)
    set_source_files_properties(src/kernels_sve_asm.S PROPERTIES COMPILE_OPTIONS "${MEMCAT_HAVE_SVE2_FLAGS}")
elseif(MEMCAT_HAVE_SVE_ASM)
    set_source_files_properties(src/kernels_sve_asm.S PROPERTIES COMPILE_OPTIONS "${MEMCAT_HAVE_SVE_FLAGS}")
endif()
if(MEMCAT_HAVE_RVV_ASM)
    set_source_files_properties(src/kernels_rvv_asm.S PROPERTIES COMPILE_OPTIONS "${MEMCAT_HAVE_RVV_FLAGS}")
endif()
if(MEMCAT_HAVE_VSX_ASM)
    set_source_files_properties(src/kernels_vsx_asm.S PROPERTIES COMPILE_OPTIONS "${MEMCAT_HAVE_VSX_FLAGS}")
endif()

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

if(NOT WIN32)
    find_package(Threads REQUIRED)
    target_link_libraries(memcat_core PUBLIC Threads::Threads)
endif()
if(UNIX AND NOT APPLE)
    # sqrt()/floorl() live in libm on Linux/FreeBSD; macOS folds them into libSystem.
    target_link_libraries(memcat_core PUBLIC m)
endif()
if(WIN32)
    target_link_libraries(memcat_core PUBLIC advapi32)
endif()
if(MINGW)
    # Ensure GCC's printf format checker and the C runtime agree on %zu etc.
    target_compile_definitions(memcat_core PUBLIC __USE_MINGW_ANSI_STDIO=1)
endif()

# ---------------------------------------------------------------------------
# Command-line executable
# ---------------------------------------------------------------------------
if(NOT MEMCAT_COMPILE_ONLY)
    add_executable(memcat src/main.c src/cli.c)
    target_link_libraries(memcat PRIVATE memcat_core)
    set_target_properties(memcat PROPERTIES
        C_STANDARD 17
        C_STANDARD_REQUIRED ON
        C_EXTENSIONS OFF
    )
    install(TARGETS memcat RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
    install(FILES README.md LICENSE CHANGELOG.md DESTINATION ${CMAKE_INSTALL_DOCDIR})
endif()

# ---------------------------------------------------------------------------
# Tests
# ---------------------------------------------------------------------------
if(NOT MEMCAT_COMPILE_ONLY AND MEMCAT_BUILD_TESTS AND BUILD_TESTING)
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
    if(MEMCAT_HAVE_SSE2_ASM OR MEMCAT_HAVE_AVX2_ASM OR MEMCAT_HAVE_AVX512_ASM)
        memcat_add_test(test_asm_abi tests/test_asm_abi.c tests/abi_check_x86.S)
    elseif(MEMCAT_HAVE_ASM OR MEMCAT_HAVE_SVE_ASM OR MEMCAT_HAVE_SVE2_ASM OR
           MEMCAT_HAVE_RVV_ASM OR MEMCAT_HAVE_VSX_ASM)
        memcat_add_test(test_asm_abi tests/test_asm_abi.c tests/abi_check_other.S)
    endif()

    if(NOT WIN32 AND NOT CMAKE_CROSSCOMPILING)
        add_test(NAME cli_tests
                 COMMAND sh ${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_tests.sh
                         $<TARGET_FILE:memcat>
                         ${CMAKE_CURRENT_SOURCE_DIR}/tests/validate_exports.py)
        set_tests_properties(cli_tests PROPERTIES TIMEOUT 180)
    endif()

    # Generated-code checks assume an optimizing build; skip them for Debug
    # configurations (e.g. sanitizer jobs) where loops are intentionally not
    # unrolled/optimized.
    if((MEMCAT_ARCH_AARCH64 OR MEMCAT_ARCH_X86_64 OR MEMCAT_ARCH_RISCV64 OR
        MEMCAT_ARCH_PPC64LE) AND NOT WIN32 AND NOT CMAKE_BUILD_TYPE STREQUAL "Debug")
        add_test(NAME inspect_kernels
                 COMMAND sh ${CMAKE_CURRENT_SOURCE_DIR}/scripts/inspect_kernels.sh
                         $<TARGET_FILE:memcat>)
        set_tests_properties(inspect_kernels PROPERTIES
            CONFIGURATIONS "Release;RelWithDebInfo;MinSizeRel")
    endif()
endif()
