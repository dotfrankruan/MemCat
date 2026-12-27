/*
 * MemCat feature-test macros.
 *
 * This header MUST be included before any system header in every translation
 * unit.  The project is compiled as strict C17 (-std=c17); these macros expose
 * the POSIX/GNU/Darwin interfaces we rely on (clock_gettime, posix_memalign,
 * sched_setaffinity, sysctlbyname, pthread QoS, ...).
 */
#ifndef MEMCAT_FEATURE_H
#define MEMCAT_FEATURE_H

#if defined(__linux__) && !defined(_GNU_SOURCE)
#define _GNU_SOURCE 1
#endif

#if defined(__APPLE__) && !defined(_DARWIN_C_SOURCE)
#define _DARWIN_C_SOURCE 1
#endif

#if defined(__MINGW32__) && !defined(__USE_MINGW_ANSI_STDIO)
#define __USE_MINGW_ANSI_STDIO 1 /* C99 printf formats such as %zu */
#endif

#if defined(_WIN32) && !defined(_WIN32_WINNT)
#define _WIN32_WINNT 0x0601 /* Windows 7+: GetLogicalProcessorInformationEx, QPC */
#endif

#endif /* MEMCAT_FEATURE_H */
