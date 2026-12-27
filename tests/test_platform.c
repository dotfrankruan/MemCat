#include "test_helpers.h"

#include "memcat/platform.h"
#include "memcat/util.h"
#include "memcat/version.h"

#if defined(__linux__)
#include <errno.h>
#include <sched.h>
#elif defined(__FreeBSD__)
#include <errno.h>
#include <sys/types.h>
#include <sys/cpuset.h>
#elif defined(_WIN32)
#include <windows.h>
#endif

static void test_environment(void)
{
    memcat_env env;
    memcat_env_collect(&env);
    CHECK(strlen(env.arch) > 0);
    CHECK(strlen(env.os) > 0);
    CHECK(strlen(env.cpu_model) > 0);
    CHECK(strlen(env.compiler) > 0);
    CHECK(strlen(env.build_type) > 0);
    CHECK(strlen(env.timer_name) > 0);
    CHECK(env.cores_logical >= 1);
    CHECK(env.page_size >= 1024);
    CHECK(env.total_memory_bytes > 0);
    CHECK(env.cache.line_size_bytes >= 16);
    CHECK((env.cache.line_size_bytes & (env.cache.line_size_bytes - 1)) == 0);
    CHECK(strcmp(env.timer_name, memcat_timer_name()) == 0);
    CHECK(strcmp(env.compiler, "unknown compiler") != 0);
    CHECK(env.neon_available == (MEMCAT_HAVE_NEON != 0));
    CHECK(env.asm_backend_built == (MEMCAT_HAVE_ASM != 0));

    char desc[512];
    memcat_describe_cache(&env.cache, desc, sizeof(desc));
    CHECK(strlen(desc) > 0);
    CHECK(strstr(desc, "cache line") != NULL);
#if defined(__APPLE__)
    CHECK(strstr(env.os, "macOS") != NULL);
    CHECK(env.perf_cores + env.eff_cores > 0 || env.cores_logical > 0);
#endif
#if defined(__linux__)
    CHECK(strstr(env.os, "Linux") != NULL);
#endif
}

static void test_clock(void)
{
    uint64_t a = memcat_now_ns();
    CHECK(a > 0);
    uint64_t b = memcat_now_ns();
    CHECK(b >= a);
    volatile uint64_t spin = 0;
    for (int i = 0; i < 1000000; i++) {
        spin += (uint64_t)i;
    }
    uint64_t c = memcat_now_ns();
    CHECK(c > a);
    (void)spin;
}

static void test_qos(void)
{
    char err[256] = "";
    CHECK(memcat_worker_apply_qos(MEMCAT_QOS_DEFAULT, err, sizeof(err)) == 0);
#if defined(__APPLE__)
    CHECK(memcat_platform_supports_qos());
    memcat_qos_t classes[] = { MEMCAT_QOS_USER_INTERACTIVE, MEMCAT_QOS_USER_INITIATED,
                               MEMCAT_QOS_UTILITY, MEMCAT_QOS_BACKGROUND };
    for (size_t i = 0; i < sizeof(classes) / sizeof(classes[0]); i++) {
        err[0] = '\0';
        int rc = memcat_worker_apply_qos(classes[i], err, sizeof(err));
        CHECK_MSG(rc == 0, "QoS %s failed: %s", memcat_qos_name(classes[i]), err);
    }
#else
    CHECK(!memcat_platform_supports_qos());
    err[0] = '\0';
    CHECK(memcat_worker_apply_qos(MEMCAT_QOS_UTILITY, err, sizeof(err)) != 0);
    CHECK(err[0] != '\0');
#endif
}

static void test_affinity(void)
{
    char err[256] = "";
    int actual = -2;
#if defined(__linux__)
    CHECK(memcat_platform_supports_affinity());
    cpu_set_t original;
    CPU_ZERO(&original);
    if (sched_getaffinity(0, sizeof(original), &original) == 0) {
        int chosen = -1;
        for (int cpu = 0; cpu < CPU_SETSIZE; cpu++) {
            if (CPU_ISSET((unsigned)cpu, &original)) {
                chosen = cpu;
                break;
            }
        }
        if (chosen >= 0) {
            err[0] = '\0';
            int rc = memcat_worker_apply_affinity(chosen, &actual, err, sizeof(err));
            CHECK_MSG(rc == 0, "affinity failed: %s", err);
            CHECK(actual == chosen);
        }
        /* Restore the original affinity mask for the rest of the process. */
        (void)sched_setaffinity(0, sizeof(original), &original);
    }
    err[0] = '\0';
    CHECK(memcat_worker_apply_affinity(-1, &actual, err, sizeof(err)) != 0);
    CHECK(err[0] != '\0');
#elif defined(__FreeBSD__)
    CHECK(memcat_platform_supports_affinity());
    cpuset_t original;
    CPU_ZERO(&original);
    if (cpuset_getaffinity(CPU_LEVEL_WHICH, CPU_WHICH_TID, -1, sizeof(original), &original) == 0) {
        int chosen = -1;
        for (int cpu = 0; cpu < CPU_SETSIZE; cpu++) {
            if (CPU_ISSET((unsigned)cpu, &original)) {
                chosen = cpu;
                break;
            }
        }
        if (chosen >= 0) {
            err[0] = '\0';
            int rc = memcat_worker_apply_affinity(chosen, &actual, err, sizeof(err));
            CHECK_MSG(rc == 0, "affinity failed: %s", err);
            CHECK(actual == chosen);
        }
        /* Restore the original affinity mask for the rest of the process. */
        (void)cpuset_setaffinity(CPU_LEVEL_WHICH, CPU_WHICH_TID, -1, sizeof(original),
                                 &original);
    }
    err[0] = '\0';
    CHECK(memcat_worker_apply_affinity(-1, &actual, err, sizeof(err)) != 0);
    CHECK(err[0] != '\0');
#elif defined(_WIN32)
    CHECK(memcat_platform_supports_affinity());
    DWORD_PTR saved = SetThreadAffinityMask(GetCurrentThread(), ((DWORD_PTR)1) << 0);
    if (saved != 0) {
        err[0] = '\0';
        int rc = memcat_worker_apply_affinity(0, &actual, err, sizeof(err));
        CHECK_MSG(rc == 0, "affinity failed: %s", err);
        CHECK(actual >= 0);
        (void)SetThreadAffinityMask(GetCurrentThread(), saved);
    }
    err[0] = '\0';
    actual = -2;
    CHECK(memcat_worker_apply_affinity(64, &actual, err, sizeof(err)) != 0);
    CHECK(actual == -1);
    CHECK(err[0] != '\0');
#else
    CHECK(!memcat_platform_supports_affinity());
    err[0] = '\0';
    CHECK(memcat_worker_apply_affinity(0, &actual, err, sizeof(err)) != 0);
    CHECK(actual == -1);
    CHECK(strstr(err, "not supported") != NULL);
#endif
}

int main(void)
{
    RUN_TEST(test_environment);
    RUN_TEST(test_clock);
    RUN_TEST(test_qos);
    RUN_TEST(test_affinity);
    return TEST_SUMMARY();
}
