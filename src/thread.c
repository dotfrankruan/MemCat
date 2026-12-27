#include "memcat/feature.h"
#include "memcat/thread.h"
#include "memcat/util.h"

#include <stdlib.h>
#include <string.h>

#if defined(_WIN32)
#include <windows.h>
#else
#include <errno.h>
#include <pthread.h>
#include <sched.h>
#endif

/* ------------------------------------------------------------------------- */
/* 32-bit acquire/release atomics                                            */
/* ------------------------------------------------------------------------- */

#if defined(_MSC_VER) && !defined(__clang__)

void memcat_atomic_init(memcat_atomic_u32 *a, uint32_t value)
{
    a->value = value;
}

uint32_t memcat_atomic_load_acquire(const memcat_atomic_u32 *a)
{
    return (uint32_t)InterlockedCompareExchange((volatile LONG *)&a->value, 0, 0);
}

void memcat_atomic_store_relaxed(memcat_atomic_u32 *a, uint32_t value)
{
    a->value = value;
}

void memcat_atomic_store_release(memcat_atomic_u32 *a, uint32_t value)
{
    InterlockedExchange((volatile LONG *)&a->value, (LONG)value);
}

uint32_t memcat_atomic_fetch_add_release(memcat_atomic_u32 *a, uint32_t value)
{
    if (value == 1) {
        return (uint32_t)InterlockedIncrement((volatile LONG *)&a->value) - 1u;
    }
    uint32_t old = memcat_atomic_load_acquire(a);
    for (;;) {
        uint32_t next = old + value;
        LONG prev = InterlockedCompareExchange((volatile LONG *)&a->value, (LONG)next, (LONG)old);
        if ((uint32_t)prev == old) {
            return old;
        }
        old = (uint32_t)prev;
    }
}

#else /* GCC, Clang (including clang-cl), MinGW */

void memcat_atomic_init(memcat_atomic_u32 *a, uint32_t value)
{
    __atomic_store_n(&a->value, value, __ATOMIC_RELAXED);
}

uint32_t memcat_atomic_load_acquire(const memcat_atomic_u32 *a)
{
    return __atomic_load_n(&a->value, __ATOMIC_ACQUIRE);
}

void memcat_atomic_store_relaxed(memcat_atomic_u32 *a, uint32_t value)
{
    __atomic_store_n(&a->value, value, __ATOMIC_RELAXED);
}

void memcat_atomic_store_release(memcat_atomic_u32 *a, uint32_t value)
{
    __atomic_store_n(&a->value, value, __ATOMIC_RELEASE);
}

uint32_t memcat_atomic_fetch_add_release(memcat_atomic_u32 *a, uint32_t value)
{
    return __atomic_fetch_add(&a->value, value, __ATOMIC_RELEASE);
}

#endif

/* ------------------------------------------------------------------------- */
/* CPU relax / yield                                                         */
/* ------------------------------------------------------------------------- */

void memcat_thread_yield(void)
{
#if defined(_WIN32)
    SwitchToThread();
#else
    sched_yield();
#endif
}

void memcat_cpu_relax(void)
{
#if defined(_MSC_VER) && !defined(__clang__)
#if defined(_M_X64) || defined(_M_IX86)
    _mm_pause();
#else
    YieldProcessor();
#endif
#elif defined(__aarch64__) || defined(_M_ARM64)
    __asm__ __volatile__("yield" ::: "memory");
#elif defined(__x86_64__) || defined(__i386__)
    __asm__ __volatile__("pause" ::: "memory");
#elif defined(__powerpc64__) || defined(__powerpc__)
    __asm__ __volatile__("or 27, 27, 27" ::: "memory");
#elif defined(__riscv)
    __asm__ __volatile__("nop" ::: "memory");
#else
    MEMCAT_COMPILER_BARRIER();
#endif
}

/* ------------------------------------------------------------------------- */
/* Thread creation / join                                                    */
/* ------------------------------------------------------------------------- */

typedef struct {
    void (*fn)(void *);
    void *arg;
#if defined(_WIN32)
    HANDLE handle;
#else
    pthread_t tid;
#endif
} thread_start_info;

#if defined(_WIN32)
static DWORD WINAPI thread_trampoline(LPVOID arg)
{
    thread_start_info *info = (thread_start_info *)arg;
    info->fn(info->arg);
    return 0;
}
#else
static void *thread_trampoline(void *arg)
{
    thread_start_info *info = (thread_start_info *)arg;
    info->fn(info->arg);
    return NULL;
}
#endif

bool memcat_thread_create(memcat_thread *thread, void (*fn)(void *), void *arg, char *err,
                          size_t errlen)
{
    thread->impl = NULL;
    thread_start_info *info = (thread_start_info *)calloc(1, sizeof(*info));
    if (info == NULL) {
        memcat_set_error(err, errlen, "out of memory while creating a thread");
        return false;
    }
    info->fn = fn;
    info->arg = arg;

#if defined(_WIN32)
    info->handle = CreateThread(NULL, 0, thread_trampoline, info, 0, NULL);
    if (info->handle == NULL) {
        DWORD code = GetLastError();
        memcat_set_error(err, errlen, "CreateThread failed (Windows error %lu)",
                         (unsigned long)code);
        free(info);
        return false;
    }
#else
    int rc = pthread_create(&info->tid, NULL, thread_trampoline, info);
    if (rc != 0) {
        memcat_set_error(err, errlen, "pthread_create failed: %s", strerror(rc));
        free(info);
        return false;
    }
#endif
    thread->impl = info;
    return true;
}

void memcat_thread_join(memcat_thread *thread)
{
    thread_start_info *info = (thread_start_info *)thread->impl;
    if (info == NULL) {
        return;
    }
#if defined(_WIN32)
    WaitForSingleObject(info->handle, INFINITE);
    CloseHandle(info->handle);
#else
    pthread_join(info->tid, NULL);
#endif
    free(info);
    thread->impl = NULL;
}
