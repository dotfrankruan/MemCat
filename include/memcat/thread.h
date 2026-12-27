#ifndef MEMCAT_THREAD_H
#define MEMCAT_THREAD_H

#include "memcat/feature.h"
#include "memcat/compiler.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/*
 * Minimal thread and atomic abstraction over POSIX threads and Win32 threads.
 * Atomics use GCC/Clang __atomic builtins where available and Interlocked
 * intrinsics under MSVC.  Only 32-bit acquire/release counters are needed by
 * the benchmark start gate.
 */
typedef struct {
    volatile uint32_t value;
} memcat_atomic_u32;

void memcat_atomic_init(memcat_atomic_u32 *a, uint32_t value);
uint32_t memcat_atomic_load_acquire(const memcat_atomic_u32 *a);
void memcat_atomic_store_relaxed(memcat_atomic_u32 *a, uint32_t value);
void memcat_atomic_store_release(memcat_atomic_u32 *a, uint32_t value);
uint32_t memcat_atomic_fetch_add_release(memcat_atomic_u32 *a, uint32_t value);

typedef struct {
    void *impl; /* opaque per-platform handle */
} memcat_thread;

/* Create a joinable thread.  Returns false with err filled on failure. */
bool memcat_thread_create(memcat_thread *thread, void (*fn)(void *), void *arg, char *err,
                          size_t errlen);

/* Wait for a thread created by memcat_thread_create and release its storage. */
void memcat_thread_join(memcat_thread *thread);

/* Yield the current CPU timeslice / relax in a spin loop. */
void memcat_thread_yield(void);
void memcat_cpu_relax(void);

#endif /* MEMCAT_THREAD_H */
