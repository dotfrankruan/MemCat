# Compile-only cross validation for FreeBSD x86-64 with upstream Clang.
# Requires a FreeBSD sysroot (base.txz extracted: usr/include, usr/lib, lib, libexec):
#   MEMCAT_FREEBSD_SYSROOT=/path/to/sysroot cmake ... \
#     -DCMAKE_TOOLCHAIN_FILE=cmake/toolchains/freebsd-x86_64-clang.cmake \
#     -DMEMCAT_COMPILE_ONLY=ON -DMEMCAT_BUILD_TESTS=OFF
set(CMAKE_SYSTEM_NAME FreeBSD)
set(CMAKE_SYSTEM_PROCESSOR x86_64)
set(CMAKE_C_COMPILER clang)
set(CMAKE_C_COMPILER_TARGET x86_64-unknown-freebsd15.2)
# Optional assembly backends (MEMCAT_ENABLE_ASM=ON) must target FreeBSD too.
set(CMAKE_ASM_COMPILER clang)
set(CMAKE_ASM_COMPILER_TARGET x86_64-unknown-freebsd15.2)
# Persist the sysroot in the CMake cache so incremental rebuilds do not need
# the environment variable to be re-exported.
if(DEFINED ENV{MEMCAT_FREEBSD_SYSROOT} AND NOT "$ENV{MEMCAT_FREEBSD_SYSROOT}" STREQUAL "")
    set(CMAKE_SYSROOT "$ENV{MEMCAT_FREEBSD_SYSROOT}" CACHE PATH "FreeBSD sysroot" FORCE)
elseif(NOT DEFINED CMAKE_SYSROOT OR "${CMAKE_SYSROOT}" STREQUAL "")
    message(FATAL_ERROR "Set MEMCAT_FREEBSD_SYSROOT to the extracted FreeBSD base.txz sysroot")
endif()
set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)
# Use LLVM binutils when available (Apple ar/ranlib reject ELF objects).
find_program(MEMCAT_LLVM_AR NAMES llvm-ar HINTS /opt/homebrew/opt/llvm/bin)
if(MEMCAT_LLVM_AR)
    set(CMAKE_AR "${MEMCAT_LLVM_AR}")
endif()
find_program(MEMCAT_LLVM_RANLIB NAMES llvm-ranlib HINTS /opt/homebrew/opt/llvm/bin)
if(MEMCAT_LLVM_RANLIB)
    set(CMAKE_RANLIB "${MEMCAT_LLVM_RANLIB}")
endif()
