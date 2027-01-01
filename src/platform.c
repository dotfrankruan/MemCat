#include "memcat/feature.h"
#include "memcat/platform.h"
#include "memcat/compiler.h"
#include "memcat/util.h"
#include "memcat/version.h"

#include <ctype.h>
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#if !MEMCAT_OS_WINDOWS
#include <sys/stat.h>
#include <sys/utsname.h>
#include <unistd.h>
#endif

#if MEMCAT_OS_LINUX
#include <sched.h>
#endif

#if MEMCAT_OS_FREEBSD
#include <sched.h>
#include <sys/cpuset.h>
#include <sys/sysctl.h>
#include <sys/types.h>
#endif

#if MEMCAT_OS_MACOS
#include <pthread/qos.h>
#include <sys/sysctl.h>
#include <sys/types.h>
#endif

#if MEMCAT_OS_WINDOWS
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

/* ------------------------------------------------------------------------- */
/* Clock                                                                     */
/* ------------------------------------------------------------------------- */

#if MEMCAT_OS_WINDOWS
#define MEMCAT_TIMER_NAME "QueryPerformanceCounter"

const char *memcat_timer_name(void)
{
    return MEMCAT_TIMER_NAME;
}

uint64_t memcat_now_ns(void)
{
    static volatile LONG64 cached_freq = 0;
    LARGE_INTEGER freq_li;
    LARGE_INTEGER counter_li;
    LONG64 freq = cached_freq;
    if (freq == 0) {
        QueryPerformanceFrequency(&freq_li);
        freq = freq_li.QuadPart;
        InterlockedCompareExchange64(&cached_freq, freq, 0);
        freq = cached_freq;
    }
    QueryPerformanceCounter(&counter_li);
    if (freq <= 0 || counter_li.QuadPart < 0) {
        return 0;
    }
    uint64_t counter = (uint64_t)counter_li.QuadPart;
    uint64_t f = (uint64_t)freq;
    uint64_t seconds = counter / f;
    uint64_t remainder = counter % f;
    return seconds * MEMCAT_NS_PER_SECOND + (remainder * MEMCAT_NS_PER_SECOND) / f;
}

uint64_t memcat_timer_resolution_ns(void)
{
    LARGE_INTEGER freq_li;
    if (!QueryPerformanceFrequency(&freq_li) || freq_li.QuadPart <= 0) {
        return 0;
    }
    const uint64_t f = (uint64_t)freq_li.QuadPart;
    /* One counter tick, rounded up to whole nanoseconds. */
    return (MEMCAT_NS_PER_SECOND + f - 1) / f;
}
#else
#if defined(CLOCK_MONOTONIC_RAW) && !defined(__FreeBSD__)
#define MEMCAT_CLOCK_ID CLOCK_MONOTONIC_RAW
#define MEMCAT_CLOCK_NAME "CLOCK_MONOTONIC_RAW"
#else
#define MEMCAT_CLOCK_ID CLOCK_MONOTONIC
#define MEMCAT_CLOCK_NAME "CLOCK_MONOTONIC"
#endif

const char *memcat_timer_name(void)
{
    return MEMCAT_CLOCK_NAME;
}

uint64_t memcat_now_ns(void)
{
    struct timespec ts;
    if (clock_gettime(MEMCAT_CLOCK_ID, &ts) != 0) {
        return 0;
    }
    return (uint64_t)ts.tv_sec * MEMCAT_NS_PER_SECOND + (uint64_t)ts.tv_nsec;
}

uint64_t memcat_timer_resolution_ns(void)
{
    struct timespec ts;
    if (clock_getres(MEMCAT_CLOCK_ID, &ts) != 0 || ts.tv_sec < 0 || ts.tv_nsec < 0) {
        return 0;
    }
    const uint64_t ns = (uint64_t)ts.tv_sec * MEMCAT_NS_PER_SECOND + (uint64_t)ts.tv_nsec;
    return ns > 0 ? ns : 1;
}
#endif

/* ------------------------------------------------------------------------- */
/* Output files                                                              */
/* ------------------------------------------------------------------------- */

#if MEMCAT_OS_WINDOWS
bool memcat_path_can_replace(const char *path)
{
    /* Open without access rights so device names (NUL, CON, ...) and pipes
     * can be told apart from ordinary disk files. */
    HANDLE h = CreateFileA(path, 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL,
                           OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT,
                           NULL);
    if (h == INVALID_HANDLE_VALUE) {
        return GetLastError() == ERROR_FILE_NOT_FOUND;
    }
    bool regular = false;
    BY_HANDLE_FILE_INFORMATION info;
    if (GetFileType(h) == FILE_TYPE_DISK && GetFileInformationByHandle(h, &info)) {
        regular = (info.dwFileAttributes &
                   (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) == 0;
    }
    CloseHandle(h);
    return regular;
}

int memcat_replace_file(const char *tmp_path, const char *path)
{
    if (!MoveFileExA(tmp_path, path, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        return EACCES;
    }
    return 0;
}

static char *canonical_path(const char *path)
{
    return _fullpath(NULL, path, 0);
}

bool memcat_paths_same_file(const char *a, const char *b)
{
    char *ca = canonical_path(a);
    char *cb = canonical_path(b);
    const bool same = ca != NULL && cb != NULL && _stricmp(ca, cb) == 0;
    free(ca);
    free(cb);
    return same;
}

unsigned long memcat_process_id(void)
{
    return (unsigned long)GetCurrentProcessId();
}
#else
bool memcat_path_can_replace(const char *path)
{
    struct stat st;
    if (lstat(path, &st) != 0) {
        return errno == ENOENT;
    }
    return S_ISREG(st.st_mode);
}

int memcat_replace_file(const char *tmp_path, const char *path)
{
    struct stat st;
    if (stat(path, &st) == 0 && S_ISREG(st.st_mode)) {
        (void)chmod(tmp_path, st.st_mode & 07777);
    }
    if (rename(tmp_path, path) != 0) {
        return errno != 0 ? errno : EIO;
    }
    return 0;
}

/* Canonical location of a path that may not exist yet: realpath() of the
 * path itself if it exists, otherwise realpath() of its directory followed by
 * the final component.  Returns a malloc'd string or NULL. */
static char *canonical_target(const char *path)
{
    char *resolved = realpath(path, NULL);
    if (resolved != NULL) {
        return resolved;
    }
    const char *slash = strrchr(path, '/');
    const char *base = slash != NULL ? slash + 1 : path;
    char *dir = NULL;
    if (slash == NULL) {
        dir = realpath(".", NULL);
    } else if (slash == path) {
        dir = realpath("/", NULL);
    } else {
        const size_t len = (size_t)(slash - path);
        char *tmp = (char *)malloc(len + 1);
        if (tmp == NULL) {
            return NULL;
        }
        memcpy(tmp, path, len);
        tmp[len] = '\0';
        dir = realpath(tmp, NULL);
        free(tmp);
    }
    if (dir == NULL) {
        return NULL;
    }
    const size_t n = strlen(dir) + 1 + strlen(base) + 1;
    char *out = (char *)malloc(n);
    if (out != NULL) {
        snprintf(out, n, "%s/%s", strcmp(dir, "/") == 0 ? "" : dir, base);
    }
    free(dir);
    return out;
}

bool memcat_paths_same_file(const char *a, const char *b)
{
    struct stat sa;
    struct stat sb;
    const bool a_exists = stat(a, &sa) == 0;
    const bool b_exists = stat(b, &sb) == 0;
    if (a_exists && b_exists) {
        return sa.st_dev == sb.st_dev && sa.st_ino == sb.st_ino;
    }
    if (a_exists != b_exists) {
        return false;
    }
    char *ca = canonical_target(a);
    char *cb = canonical_target(b);
    const bool same = ca != NULL && cb != NULL && strcmp(ca, cb) == 0;
    free(ca);
    free(cb);
    return same;
}

unsigned long memcat_process_id(void)
{
    return (unsigned long)getpid();
}
#endif

/* ------------------------------------------------------------------------- */
/* Compiler / build string                                                   */
/* ------------------------------------------------------------------------- */

#if defined(_MSC_VER)
#define MEMCAT_STRINGIFY_(x) #x
#define MEMCAT_STRINGIFY(x) MEMCAT_STRINGIFY_(x)
#endif

static const char *compiler_string(void)
{
#if defined(__clang__)
#if defined(__apple_build_version__)
    return "Apple clang " __clang_version__;
#elif defined(_MSC_VER)
    return "Clang " __clang_version__ " (clang-cl)";
#else
    return "Clang " __clang_version__;
#endif
#elif defined(_MSC_VER)
    return "MSVC " MEMCAT_STRINGIFY(_MSC_FULL_VER);
#elif defined(__GNUC__)
    return "GCC " __VERSION__;
#else
    return "unknown compiler";
#endif
}

static void copy_string(char *dst, size_t dstlen, const char *src)
{
    if (dstlen == 0) {
        return;
    }
    if (src == NULL) {
        dst[0] = '\0';
        return;
    }
    size_t len = strlen(src);
    if (len >= dstlen) {
        len = dstlen - 1;
    }
    memcpy(dst, src, len);
    dst[len] = '\0';
}

/* ------------------------------------------------------------------------- */
/* Small file helpers (Linux sysfs/procfs)                                   */
/* ------------------------------------------------------------------------- */

#if MEMCAT_OS_LINUX
static bool read_file_text(const char *path, char *buf, size_t buflen)
{
    if (buflen == 0) {
        return false;
    }
    FILE *f = fopen(path, "rb");
    if (f == NULL) {
        return false;
    }
    size_t n = fread(buf, 1, buflen - 1, f);
    fclose(f);
    buf[n] = '\0';
    return n > 0;
}
#endif /* MEMCAT_OS_LINUX */

/* ------------------------------------------------------------------------- */
/* CPU affinity / QoS                                                        */
/* ------------------------------------------------------------------------- */

bool memcat_platform_supports_affinity(void)
{
#if MEMCAT_OS_LINUX || MEMCAT_OS_FREEBSD || MEMCAT_OS_WINDOWS
    return true;
#else
    return false;
#endif
}

bool memcat_platform_supports_qos(void)
{
#if MEMCAT_OS_MACOS
    return true;
#else
    return false;
#endif
}

int memcat_worker_apply_qos(memcat_qos_t qos, char *err, size_t errlen)
{
    if (qos == MEMCAT_QOS_DEFAULT) {
        return 0;
    }
#if MEMCAT_OS_MACOS
    qos_class_t cls;
    switch (qos) {
    case MEMCAT_QOS_USER_INTERACTIVE: cls = QOS_CLASS_USER_INTERACTIVE; break;
    case MEMCAT_QOS_USER_INITIATED: cls = QOS_CLASS_USER_INITIATED; break;
    case MEMCAT_QOS_UTILITY: cls = QOS_CLASS_UTILITY; break;
    case MEMCAT_QOS_BACKGROUND: cls = QOS_CLASS_BACKGROUND; break;
    case MEMCAT_QOS_DEFAULT:
    default:
        return 0;
    }
    int rc = pthread_set_qos_class_self_np(cls, 0);
    if (rc != 0) {
        memcat_set_error(err, errlen, "pthread_set_qos_class_self_np(%s) failed: %s",
                         memcat_qos_name(qos), strerror(rc));
        return rc;
    }
    return 0;
#else
    memcat_set_error(err, errlen,
                     "QoS class '%s' is only supported on macOS (use --qos default)",
                     memcat_qos_name(qos));
    return ENOTSUP;
#endif
}

int memcat_worker_apply_affinity(int cpu, int *actual_cpu, char *err, size_t errlen)
{
    if (actual_cpu != NULL) {
        *actual_cpu = -1;
    }
#if MEMCAT_OS_LINUX
    if (cpu < 0 || cpu >= CPU_SETSIZE) {
        memcat_set_error(err, errlen, "CPU id %d is outside the supported range 0-%d", cpu,
                         CPU_SETSIZE - 1);
        return EINVAL;
    }
    cpu_set_t set;
    CPU_ZERO(&set);
    CPU_SET((unsigned)cpu, &set);
    if (sched_setaffinity(0, sizeof(set), &set) != 0) {
        int saved = errno;
        memcat_set_error(err, errlen, "sched_setaffinity(cpu %d) failed: %s", cpu,
                         strerror(saved));
        return saved != 0 ? saved : EINVAL;
    }
    if (actual_cpu != NULL) {
        int current = sched_getcpu();
        *actual_cpu = current >= 0 ? current : cpu;
    }
    return 0;
#elif MEMCAT_OS_FREEBSD
    if (cpu < 0 || cpu >= CPU_SETSIZE) {
        memcat_set_error(err, errlen, "CPU id %d is outside the supported range 0-%d", cpu,
                         CPU_SETSIZE - 1);
        return EINVAL;
    }
    cpuset_t set;
    CPU_ZERO(&set);
    CPU_SET((unsigned)cpu, &set);
    if (cpuset_setaffinity(CPU_LEVEL_WHICH, CPU_WHICH_TID, -1, sizeof(set), &set) != 0) {
        int saved = errno;
        memcat_set_error(err, errlen,
                         "cpuset_setaffinity(cpu %d) failed: %s (the cpuset must be permitted "
                         "by the process affinity mask)",
                         cpu, strerror(saved));
        return saved != 0 ? saved : EINVAL;
    }
    if (actual_cpu != NULL) {
        int current = sched_getcpu();
        *actual_cpu = current >= 0 ? current : cpu;
    }
    return 0;
#elif MEMCAT_OS_WINDOWS
    if (cpu < 0 || cpu >= 64 || cpu >= (int)(sizeof(DWORD_PTR) * 8)) {
        memcat_set_error(err, errlen,
                         "CPU id %d is outside the supported range 0-63 (Windows processor "
                         "groups beyond 64 logical CPUs are not pinned)",
                         cpu);
        return EINVAL;
    }
    DWORD_PTR mask = ((DWORD_PTR)1) << (unsigned)cpu;
    if (SetThreadAffinityMask(GetCurrentThread(), mask) == 0) {
        DWORD code = GetLastError();
        memcat_set_error(err, errlen, "SetThreadAffinityMask(cpu %d) failed (Windows error %lu)",
                         cpu, (unsigned long)code);
        return (int)(code != 0 ? code : EINVAL);
    }
    if (actual_cpu != NULL) {
        DWORD current = GetCurrentProcessorNumber();
        for (int tries = 0; tries < 1000 && (mask & ((DWORD_PTR)1 << current)) == 0; tries++) {
            SwitchToThread();
            current = GetCurrentProcessorNumber();
        }
        *actual_cpu = (int)current;
    }
    return 0;
#else
    (void)cpu;
#if MEMCAT_OS_MACOS
    memcat_set_error(err, errlen,
                     "strict CPU affinity is not supported on macOS (no CPU pinning API; use "
                     "--qos to influence P/E-core scheduling)");
#else
    memcat_set_error(err, errlen,
                     "strict CPU affinity is not supported on this platform");
#endif
    return ENOTSUP;
#endif
}

/* ------------------------------------------------------------------------- */
/* BSD sysctl helpers (macOS and FreeBSD)                                    */
/* ------------------------------------------------------------------------- */

#if MEMCAT_OS_MACOS || MEMCAT_OS_FREEBSD
static bool sysctl_u64(const char *name, uint64_t *out)
{
    uint64_t value = 0;
    size_t len = sizeof(value);
    if (sysctlbyname(name, &value, &len, NULL, 0) != 0) {
        return false;
    }
    if (len == sizeof(uint32_t)) {
        uint32_t low = 0;
        memcpy(&low, &value, sizeof(low));
        value = low;
    } else if (len == sizeof(uint64_t)) {
        /* value already holds the full 64-bit result */
    } else {
        return false;
    }
    *out = value;
    return true;
}

static bool sysctl_string(const char *name, char *buf, size_t buflen)
{
    if (buflen == 0) {
        return false;
    }
    size_t len = buflen;
    if (sysctlbyname(name, buf, &len, NULL, 0) != 0) {
        buf[0] = '\0';
        return false;
    }
    buf[buflen - 1] = '\0';
    return buf[0] != '\0';
}
#endif /* MEMCAT_OS_MACOS || MEMCAT_OS_FREEBSD */

/* ------------------------------------------------------------------------- */
/* macOS environment                                                         */
/* ------------------------------------------------------------------------- */

#if MEMCAT_OS_MACOS
static void collect_cluster_macos(const char *prefix, uint64_t *l1d, uint64_t *l1i,
                                  uint64_t *l2, unsigned *cores, char *name, size_t namelen)
{
    char key[96];
    uint64_t value = 0;
    snprintf(key, sizeof(key), "%s.l1dcachesize", prefix);
    if (sysctl_u64(key, &value)) {
        *l1d = value;
    }
    snprintf(key, sizeof(key), "%s.l1icachesize", prefix);
    if (sysctl_u64(key, &value)) {
        *l1i = value;
    }
    snprintf(key, sizeof(key), "%s.l2cachesize", prefix);
    if (sysctl_u64(key, &value)) {
        *l2 = value;
    }
    snprintf(key, sizeof(key), "%s.physicalcpu", prefix);
    if (sysctl_u64(key, &value)) {
        *cores = (unsigned)value;
    }
    snprintf(key, sizeof(key), "%s.name", prefix);
    if (!sysctl_string(key, name, namelen)) {
        name[0] = '\0';
    }
}

static void collect_cache_macos(memcat_cache_info *cache)
{
    uint64_t value = 0;
    bool any = false;
    if (sysctl_u64("hw.l1dcachesize", &value)) {
        cache->l1d_bytes = value;
        any = true;
    }
    if (sysctl_u64("hw.l1icachesize", &value)) {
        cache->l1i_bytes = value;
        any = true;
    }
    if (sysctl_u64("hw.l2cachesize", &value)) {
        cache->l2_bytes = value;
        any = true;
    }
    if (sysctl_u64("hw.l3cachesize", &value)) {
        cache->l3_bytes = value;
        any = true;
    }
    cache->generic_available = any;
    if (sysctl_u64("hw.cachelinesize", &value) && value > 0) {
        cache->line_size_bytes = value;
    }

    collect_cluster_macos("hw.perflevel0", &cache->perf_l1d_bytes, &cache->perf_l1i_bytes,
                          &cache->perf_l2_bytes, &cache->perf_cores, cache->perf_name,
                          sizeof(cache->perf_name));
    collect_cluster_macos("hw.perflevel1", &cache->eff_l1d_bytes, &cache->eff_l1i_bytes,
                          &cache->eff_l2_bytes, &cache->eff_cores, cache->eff_name,
                          sizeof(cache->eff_name));
    cache->cluster_available = (cache->perf_l1d_bytes != 0 || cache->perf_l2_bytes != 0 ||
                                cache->eff_l1d_bytes != 0 || cache->eff_l2_bytes != 0);
}

static void collect_env_macos(memcat_env *env, const struct utsname *u)
{
    copy_string(env->arch, sizeof(env->arch), u->machine);
    copy_string(env->kernel_release, sizeof(env->kernel_release), u->release);

    char product[64] = "";
    if (sysctl_string("kern.osproductversion", product, sizeof(product))) {
        snprintf(env->os, sizeof(env->os), "macOS %s (Darwin %s, %s)", product, u->release,
                 u->machine);
    } else {
        snprintf(env->os, sizeof(env->os), "macOS (Darwin %s, %s)", u->release, u->machine);
    }

    if (!sysctl_string("machdep.cpu.brand_string", env->cpu_model, sizeof(env->cpu_model))) {
        copy_string(env->cpu_model, sizeof(env->cpu_model), u->machine);
    }

    uint64_t value = 0;
    long online = sysconf(_SC_NPROCESSORS_ONLN);
    env->cores_logical = online > 0 ? (unsigned)online : 0;
    if (sysctl_u64("hw.logicalcpu", &value) && value > 0) {
        env->cores_logical = (unsigned)value;
    }
    if (sysctl_u64("hw.physicalcpu", &value)) {
        env->cores_physical = (unsigned)value;
    }
    if (sysctl_u64("hw.pagesize", &value)) {
        env->page_size = value;
    }
    if (sysctl_u64("hw.memsize", &value)) {
        env->total_memory_bytes = value;
    }

    collect_cache_macos(&env->cache);
    env->perf_cores = env->cache.perf_cores;
    env->eff_cores = env->cache.eff_cores;
}
#endif /* MEMCAT_OS_MACOS */

/* ------------------------------------------------------------------------- */
/* FreeBSD environment                                                       */
/* ------------------------------------------------------------------------- */

#if MEMCAT_OS_FREEBSD
static void collect_env_freebsd(memcat_env *env, const struct utsname *u)
{
    copy_string(env->arch, sizeof(env->arch), u->machine);
    copy_string(env->kernel_release, sizeof(env->kernel_release), u->release);
    snprintf(env->os, sizeof(env->os), "FreeBSD %s (%s)", u->release, u->machine);

    if (!sysctl_string("hw.model", env->cpu_model, sizeof(env->cpu_model))) {
        copy_string(env->cpu_model, sizeof(env->cpu_model), u->machine);
    }

    uint64_t value = 0;
    long online = sysconf(_SC_NPROCESSORS_ONLN);
    env->cores_logical = online > 0 ? (unsigned)online : 0;
    if (sysctl_u64("hw.ncpu", &value) && value > 0) {
        env->cores_logical = (unsigned)value;
    }
    if (sysctl_u64("hw.physicalcpu", &value) && value > 0) {
        env->cores_physical = (unsigned)value;
    }
    if (sysctl_u64("hw.pagesize", &value) && value > 0) {
        env->page_size = value;
    }
    if (sysctl_u64("hw.physmem", &value) && value > 0) {
        env->total_memory_bytes = value;
    } else if (sysctl_u64("hw.realmem", &value) && value > 0) {
        env->total_memory_bytes = value;
    }

    memcat_cache_info *cache = &env->cache;
    bool any = false;
    if (sysctl_u64("hw.l1dcachesize", &value) && value > 0) {
        cache->l1d_bytes = value;
        any = true;
    }
    if (sysctl_u64("hw.l1icachesize", &value) && value > 0) {
        cache->l1i_bytes = value;
        any = true;
    }
    if (sysctl_u64("hw.l2cachesize", &value) && value > 0) {
        cache->l2_bytes = value;
        any = true;
    }
    if (sysctl_u64("hw.l3cachesize", &value) && value > 0) {
        cache->l3_bytes = value;
        any = true;
    }
    cache->generic_available = any;
    if (sysctl_u64("hw.cachelinesize", &value) && value > 0) {
        cache->line_size_bytes = value;
    }
}
#endif /* MEMCAT_OS_FREEBSD */

/* ------------------------------------------------------------------------- */
/* Linux environment                                                         */
/* ------------------------------------------------------------------------- */

#if MEMCAT_OS_LINUX
typedef struct {
    uint32_t implementer;
    uint32_t part;
    const char *name;
} arm_core_id;

static const arm_core_id ARM_CORES[] = {
    { 0x41, 0xd03, "Cortex-A53" },  { 0x41, 0xd05, "Cortex-A55" },
    { 0x41, 0xd07, "Cortex-A57" },  { 0x41, 0xd08, "Cortex-A72" },
    { 0x41, 0xd09, "Cortex-A73" },  { 0x41, 0xd0a, "Cortex-A75" },
    { 0x41, 0xd0b, "Cortex-A76" },  { 0x41, 0xd0c, "Neoverse N1" },
    { 0x41, 0xd40, "Neoverse V1" },  { 0x41, 0xd44, "Cortex-X1" },
    { 0x41, 0xd46, "Cortex-A510" }, { 0x41, 0xd47, "Cortex-A710" },
    { 0x41, 0xd49, "Neoverse N2" }, { 0x41, 0xd4d, "Cortex-A720" },
    { 0x41, 0xd4e, "Cortex-X4" },   { 0x41, 0xd80, "Cortex-A520" },
    { 0x41, 0xd84, "Neoverse V3" }, { 0x41, 0xd8e, "Neoverse N3" },
};

static const char *arm_core_name(uint32_t implementer, uint32_t part)
{
    for (size_t i = 0; i < sizeof(ARM_CORES) / sizeof(ARM_CORES[0]); i++) {
        if (ARM_CORES[i].implementer == implementer && ARM_CORES[i].part == part) {
            return ARM_CORES[i].name;
        }
    }
    return NULL;
}

static void collect_cache_linux(memcat_cache_info *cache)
{
    bool any = false;
    uint64_t line_size = 0;
    for (int cache_index = 0; cache_index < 32; cache_index++) {
        char path[160];
        char text[128];
        snprintf(path, sizeof(path),
                 "/sys/devices/system/cpu/cpu0/cache/index%d/level", cache_index);
        if (!read_file_text(path, text, sizeof(text))) {
            break;
        }
        char *end = NULL;
        unsigned long level = strtoul(memcat_trim(text), &end, 10);
        if (end == text) {
            continue;
        }

        snprintf(path, sizeof(path),
                 "/sys/devices/system/cpu/cpu0/cache/index%d/type", cache_index);
        char type[64] = "";
        if (!read_file_text(path, type, sizeof(type))) {
            continue;
        }
        memcat_trim(type);

        snprintf(path, sizeof(path),
                 "/sys/devices/system/cpu/cpu0/cache/index%d/size", cache_index);
        uint64_t size = 0;
        char err[64];
        if (!read_file_text(path, text, sizeof(text)) ||
            !memcat_parse_size(memcat_trim(text), &size, err, sizeof(err))) {
            continue;
        }

        snprintf(path, sizeof(path),
                 "/sys/devices/system/cpu/cpu0/cache/index%d/coherency_line_size", cache_index);
        if (line_size == 0 && read_file_text(path, text, sizeof(text))) {
            uint64_t parsed = 0;
            if (memcat_parse_u64(memcat_trim(text), &parsed, err, sizeof(err))) {
                line_size = parsed;
            }
        }

        if (level == 1 && strcmp(type, "Data") == 0) {
            cache->l1d_bytes = size;
            any = true;
        } else if (level == 1 && strcmp(type, "Instruction") == 0) {
            cache->l1i_bytes = size;
            any = true;
        } else if (level == 2) {
            cache->l2_bytes = size;
            any = true;
        } else if (level == 3) {
            cache->l3_bytes = size;
            any = true;
        }
    }
    cache->generic_available = any;
    cache->line_size_bytes = line_size != 0 ? line_size : 64;
}

static void read_os_release_linux(char *pretty, size_t pretty_len)
{
    pretty[0] = '\0';
    char buf[4096];
    if (!read_file_text("/etc/os-release", buf, sizeof(buf))) {
        return;
    }
    char *save = NULL;
    for (char *line = strtok_r(buf, "\n", &save); line != NULL;
         line = strtok_r(NULL, "\n", &save)) {
        if (strncmp(line, "PRETTY_NAME=", 12) != 0) {
            continue;
        }
        char *value = line + 12;
        size_t len = strlen(value);
        if (len >= 2 && ((value[0] == '"' && value[len - 1] == '"') ||
                         (value[0] == '\'' && value[len - 1] == '\''))) {
            value[len - 1] = '\0';
            value++;
        }
        copy_string(pretty, pretty_len, value);
        return;
    }
}

static void collect_cpuinfo_linux(memcat_env *env)
{
    char *buf = (char *)malloc(262144);
    if (buf == NULL) {
        return;
    }
    if (!read_file_text("/proc/cpuinfo", buf, 262144)) {
        free(buf);
        return;
    }

    char model[160] = "";
    char hardware[160] = "";
    char model_name[160] = "";
    uint32_t implementer = 0;
    uint32_t part = 0;
    bool has_implementer = false;
    bool has_part = false;

    uint32_t pair_phys[512];
    uint32_t pair_core[512];
    size_t pair_count = 0;
    bool cur_has_phys = false;
    bool cur_has_core = false;
    uint32_t cur_phys = 0;
    uint32_t cur_core = 0;

    char *save = NULL;
    for (char *line = strtok_r(buf, "\n", &save); line != NULL;
         line = strtok_r(NULL, "\n", &save)) {
        char *colon = strchr(line, ':');
        if (colon == NULL) {
            continue;
        }
        *colon = '\0';
        char *key = memcat_trim(line);
        char *value = memcat_trim(colon + 1);
        if (strcmp(key, "processor") == 0) {
            if (cur_has_phys && cur_has_core && pair_count < 512) {
                pair_phys[pair_count] = cur_phys;
                pair_core[pair_count] = cur_core;
                pair_count++;
            }
            cur_has_phys = false;
            cur_has_core = false;
        } else if (strcmp(key, "Model") == 0 && model[0] == '\0') {
            copy_string(model, sizeof(model), value);
        } else if (strcmp(key, "model name") == 0 && model_name[0] == '\0') {
            copy_string(model_name, sizeof(model_name), value);
        } else if (strcmp(key, "Hardware") == 0 && hardware[0] == '\0') {
            copy_string(hardware, sizeof(hardware), value);
        } else if (strncmp(key, "CPU implementer", 15) == 0 && !has_implementer) {
            implementer = (uint32_t)strtoul(value, NULL, 0);
            has_implementer = true;
        } else if (strncmp(key, "CPU part", 8) == 0 && !has_part) {
            part = (uint32_t)strtoul(value, NULL, 0);
            has_part = true;
        } else if (strcmp(key, "physical id") == 0) {
            cur_phys = (uint32_t)strtoul(value, NULL, 10);
            cur_has_phys = true;
        } else if (strcmp(key, "core id") == 0) {
            cur_core = (uint32_t)strtoul(value, NULL, 10);
            cur_has_core = true;
        }
    }
    if (cur_has_phys && cur_has_core && pair_count < 512) {
        pair_phys[pair_count] = cur_phys;
        pair_core[pair_count] = cur_core;
        pair_count++;
    }
    free(buf);

    size_t unique = 0;
    for (size_t i = 0; i < pair_count; i++) {
        bool seen = false;
        for (size_t j = 0; j < i && !seen; j++) {
            seen = pair_phys[j] == pair_phys[i] && pair_core[j] == pair_core[i];
        }
        if (!seen) {
            unique++;
        }
    }
    if (unique > 0) {
        env->cores_physical = (unsigned)unique;
    }

    char dt_model[160] = "";
    if (read_file_text("/proc/device-tree/model", dt_model, sizeof(dt_model))) {
        /* The property is NUL terminated; strip NULs and whitespace. */
        size_t len = strlen(dt_model);
        while (len > 0 && (dt_model[len - 1] == '\0' ||
                           isspace((unsigned char)dt_model[len - 1]))) {
            dt_model[--len] = '\0';
        }
        if (len == 0) {
            /* File may start with text followed by NUL; read_file_text stops at NUL. */
        }
    }

    const char *base;
    if (dt_model[0] != '\0') {
        base = dt_model;
    } else if (model[0] != '\0') {
        base = model;
    } else if (model_name[0] != '\0') {
        base = model_name;
    } else if (hardware[0] != '\0') {
        base = hardware;
    } else {
        base = env->arch;
    }
    const char *core = NULL;
    if (has_implementer && has_part) {
        core = arm_core_name(implementer, part);
    }
    if (core != NULL) {
        snprintf(env->cpu_model, sizeof(env->cpu_model), "%s (%s)", base, core);
    } else {
        copy_string(env->cpu_model, sizeof(env->cpu_model), base);
    }
}

static void collect_env_linux(memcat_env *env, const struct utsname *u)
{
    copy_string(env->arch, sizeof(env->arch), u->machine);
    copy_string(env->kernel_release, sizeof(env->kernel_release), u->release);

    char pretty[128];
    read_os_release_linux(pretty, sizeof(pretty));
    if (pretty[0] != '\0') {
        snprintf(env->os, sizeof(env->os), "%s (Linux %s, %s)", pretty, u->release,
                 u->machine);
    } else {
        snprintf(env->os, sizeof(env->os), "Linux %s (%s)", u->release, u->machine);
    }

    long online = sysconf(_SC_NPROCESSORS_ONLN);
    env->cores_logical = online > 0 ? (unsigned)online : 0;
    long page_size = sysconf(_SC_PAGESIZE);
    env->page_size = page_size > 0 ? (uint64_t)page_size : 4096;
    long phys_pages = sysconf(_SC_PHYS_PAGES);
    if (phys_pages > 0) {
        env->total_memory_bytes = (uint64_t)phys_pages * env->page_size;
    }
    collect_cache_linux(&env->cache);
    collect_cpuinfo_linux(env);
}
#endif /* MEMCAT_OS_LINUX */


/* ------------------------------------------------------------------------- */
/* Windows environment                                                       */
/* ------------------------------------------------------------------------- */

#if MEMCAT_OS_WINDOWS
static void trim_whitespace_inplace(char *text)
{
    char *start = text;
    while (*start != '\0' && isspace((unsigned char)*start)) {
        start++;
    }
    if (start != text) {
        memmove(text, start, strlen(start) + 1);
    }
    size_t len = strlen(text);
    while (len > 0 && isspace((unsigned char)text[len - 1])) {
        text[--len] = '\0';
    }
}

static bool windows_reg_string(HKEY root, const char *subkey, const char *value_name, char *buf,
                               size_t buflen)
{
    if (buflen == 0) {
        return false;
    }
    buf[0] = '\0';
    HKEY key = NULL;
    if (RegOpenKeyExA(root, subkey, 0, KEY_READ, &key) != ERROR_SUCCESS) {
        return false;
    }
    DWORD type = 0;
    DWORD size = (DWORD)buflen;
    LONG rc = RegQueryValueExA(key, value_name, NULL, &type, (LPBYTE)buf, &size);
    RegCloseKey(key);
    if (rc != ERROR_SUCCESS || (type != REG_SZ && type != REG_EXPAND_SZ) || size == 0) {
        buf[0] = '\0';
        return false;
    }
    buf[buflen - 1] = '\0';
    trim_whitespace_inplace(buf);
    return buf[0] != '\0';
}

static void collect_cache_windows(memcat_cache_info *cache)
{
    DWORD len = 0;
    (void)GetLogicalProcessorInformationEx(RelationCache, NULL, &len);
    if (len == 0 || GetLastError() != ERROR_INSUFFICIENT_BUFFER) {
        return;
    }
    uint8_t *buffer = (uint8_t *)malloc(len);
    if (buffer == NULL) {
        return;
    }
    if (!GetLogicalProcessorInformationEx(RelationCache,
                                          (PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX)buffer,
                                          &len)) {
        free(buffer);
        return;
    }
    bool any = false;
    DWORD offset = 0;
    while (offset < len) {
        const SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX *info =
            (const SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX *)(const void *)(buffer + offset);
        if (info->Size == 0) {
            break;
        }
        if (info->Relationship == RelationCache) {
            const CACHE_RELATIONSHIP *c = &info->Cache;
            uint64_t size = (uint64_t)c->CacheSize;
            if (c->Level == 1 && c->Type == CacheData) {
                if (size > cache->l1d_bytes) {
                    cache->l1d_bytes = size;
                }
                any = true;
            } else if (c->Level == 1 && c->Type == CacheInstruction) {
                if (size > cache->l1i_bytes) {
                    cache->l1i_bytes = size;
                }
                any = true;
            } else if (c->Level == 2) {
                if (size > cache->l2_bytes) {
                    cache->l2_bytes = size;
                }
                any = true;
            } else if (c->Level >= 3) {
                if (size > cache->l3_bytes) {
                    cache->l3_bytes = size;
                }
                any = true;
            }
            if (cache->line_size_bytes == 0 && c->LineSize > 0) {
                cache->line_size_bytes = c->LineSize;
            }
        }
        offset += info->Size;
    }
    free(buffer);
    cache->generic_available = any;
}

static unsigned count_physical_cores_windows(void)
{
    DWORD len = 0;
    (void)GetLogicalProcessorInformationEx(RelationProcessorCore, NULL, &len);
    if (len == 0 || GetLastError() != ERROR_INSUFFICIENT_BUFFER) {
        return 0;
    }
    uint8_t *buffer = (uint8_t *)malloc(len);
    if (buffer == NULL) {
        return 0;
    }
    unsigned count = 0;
    if (GetLogicalProcessorInformationEx(RelationProcessorCore,
                                         (PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX)buffer,
                                         &len)) {
        DWORD offset = 0;
        while (offset < len) {
            const SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX *info =
                (const SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX *)(const void *)(buffer + offset);
            if (info->Size == 0) {
                break;
            }
            if (info->Relationship == RelationProcessorCore) {
                count++;
            }
            offset += info->Size;
        }
    }
    free(buffer);
    return count;
}

static void collect_env_windows(memcat_env *env)
{
    SYSTEM_INFO si;
    GetNativeSystemInfo(&si);
    switch (si.wProcessorArchitecture) {
    case PROCESSOR_ARCHITECTURE_AMD64: copy_string(env->arch, sizeof(env->arch), "x86_64"); break;
    case PROCESSOR_ARCHITECTURE_ARM64: copy_string(env->arch, sizeof(env->arch), "arm64"); break;
    case PROCESSOR_ARCHITECTURE_INTEL: copy_string(env->arch, sizeof(env->arch), "x86"); break;
    case PROCESSOR_ARCHITECTURE_ARM: copy_string(env->arch, sizeof(env->arch), "arm"); break;
    default: copy_string(env->arch, sizeof(env->arch), "unknown"); break;
    }

    typedef struct {
        ULONG dwOSVersionInfoSize;
        ULONG dwMajorVersion;
        ULONG dwMinorVersion;
        ULONG dwBuildNumber;
        ULONG dwPlatformId;
        WCHAR szCSDVersion[128];
    } memcat_osversion_w;
    typedef LONG(WINAPI * memcat_rtl_get_version_fn)(memcat_osversion_w *);
    memcat_osversion_w vi;
    memset(&vi, 0, sizeof(vi));
    vi.dwOSVersionInfoSize = sizeof(vi);
    bool have_version = false;
    HMODULE ntdll = GetModuleHandleA("ntdll.dll");
    if (ntdll != NULL) {
        memcat_rtl_get_version_fn fn =
            (memcat_rtl_get_version_fn)(void (*)(void))GetProcAddress(ntdll, "RtlGetVersion");
        if (fn != NULL && fn(&vi) == 0) {
            have_version = true;
        }
    }
    if (have_version) {
        snprintf(env->os, sizeof(env->os), "Windows NT %lu.%lu.%lu (%s)",
                 (unsigned long)vi.dwMajorVersion, (unsigned long)vi.dwMinorVersion,
                 (unsigned long)vi.dwBuildNumber, env->arch);
        snprintf(env->kernel_release, sizeof(env->kernel_release), "%lu.%lu.%lu",
                 (unsigned long)vi.dwMajorVersion, (unsigned long)vi.dwMinorVersion,
                 (unsigned long)vi.dwBuildNumber);
    } else {
        snprintf(env->os, sizeof(env->os), "Windows (%s)", env->arch);
    }

    if (!windows_reg_string(HKEY_LOCAL_MACHINE,
                            "HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0",
                            "ProcessorNameString", env->cpu_model, sizeof(env->cpu_model))) {
        const char *identifier = getenv("PROCESSOR_IDENTIFIER");
        if (identifier != NULL && identifier[0] != '\0') {
            copy_string(env->cpu_model, sizeof(env->cpu_model), identifier);
        } else {
            copy_string(env->cpu_model, sizeof(env->cpu_model), env->arch);
        }
    }

    DWORD logical = GetActiveProcessorCount(ALL_PROCESSOR_GROUPS);
    env->cores_logical = logical > 0 ? (unsigned)logical : 0;
    env->cores_physical = count_physical_cores_windows();
    env->page_size = (uint64_t)si.dwPageSize;
    MEMORYSTATUSEX mem;
    memset(&mem, 0, sizeof(mem));
    mem.dwLength = sizeof(mem);
    if (GlobalMemoryStatusEx(&mem)) {
        env->total_memory_bytes = (uint64_t)mem.ullTotalPhys;
    }
    collect_cache_windows(&env->cache);
}
#endif /* MEMCAT_OS_WINDOWS */

/* ------------------------------------------------------------------------- */
/* Cache description                                                         */
/* ------------------------------------------------------------------------- */

static void append_text(char *buf, size_t buflen, size_t *offset, const char *text)
{
    if (*offset >= buflen) {
        return;
    }
    int written = snprintf(buf + *offset, buflen - *offset, "%s", text);
    if (written > 0) {
        *offset += (size_t)written;
        if (*offset >= buflen) {
            *offset = buflen - 1;
        }
    }
}

static void append_size_item(char *buf, size_t buflen, size_t *offset, const char *label,
                             uint64_t bytes)
{
    char human[32];
    char text[80];
    if (bytes == 0) {
        snprintf(text, sizeof(text), "%s n/a", label);
    } else {
        memcat_format_bytes(bytes, human, sizeof(human));
        snprintf(text, sizeof(text), "%s %s", label, human);
    }
    append_text(buf, buflen, offset, text);
}

void memcat_describe_cache(const memcat_cache_info *cache, char *buf, size_t buflen)
{
    if (buf == NULL || buflen == 0) {
        return;
    }
    buf[0] = '\0';
    size_t off = 0;
    char text[96];

    if (cache->cluster_available) {
        if (cache->perf_name[0] != '\0') {
            snprintf(text, sizeof(text), "P-cluster '%s' (%u cores): ", cache->perf_name,
                     cache->perf_cores);
        } else {
            snprintf(text, sizeof(text), "P-cluster (%u cores): ", cache->perf_cores);
        }
        append_text(buf, buflen, &off, text);
        append_size_item(buf, buflen, &off, "L1D", cache->perf_l1d_bytes);
        append_text(buf, buflen, &off, ", ");
        append_size_item(buf, buflen, &off, "L1I", cache->perf_l1i_bytes);
        append_text(buf, buflen, &off, ", ");
        append_size_item(buf, buflen, &off, "L2", cache->perf_l2_bytes);
        append_text(buf, buflen, &off, "; ");

        if (cache->eff_name[0] != '\0') {
            snprintf(text, sizeof(text), "E-cluster '%s' (%u cores): ", cache->eff_name,
                     cache->eff_cores);
        } else {
            snprintf(text, sizeof(text), "E-cluster (%u cores): ", cache->eff_cores);
        }
        append_text(buf, buflen, &off, text);
        append_size_item(buf, buflen, &off, "L1D", cache->eff_l1d_bytes);
        append_text(buf, buflen, &off, ", ");
        append_size_item(buf, buflen, &off, "L1I", cache->eff_l1i_bytes);
        append_text(buf, buflen, &off, ", ");
        append_size_item(buf, buflen, &off, "L2", cache->eff_l2_bytes);
        append_text(buf, buflen, &off, "; ");
        append_size_item(buf, buflen, &off, "L3", cache->l3_bytes);
    } else if (cache->generic_available) {
        append_size_item(buf, buflen, &off, "L1D", cache->l1d_bytes);
        append_text(buf, buflen, &off, ", ");
        append_size_item(buf, buflen, &off, "L1I", cache->l1i_bytes);
        append_text(buf, buflen, &off, ", ");
        append_size_item(buf, buflen, &off, "L2", cache->l2_bytes);
        append_text(buf, buflen, &off, ", ");
        append_size_item(buf, buflen, &off, "L3", cache->l3_bytes);
    } else {
        append_text(buf, buflen, &off, "cache sizes not reported by OS");
    }

    if (cache->line_size_bytes != 0) {
        snprintf(text, sizeof(text), "; cache line %u B", (unsigned)cache->line_size_bytes);
        append_text(buf, buflen, &off, text);
    }
}

/* ------------------------------------------------------------------------- */
/* Environment collection                                                    */
/* ------------------------------------------------------------------------- */

void memcat_env_collect(memcat_env *env)
{
    memset(env, 0, sizeof(*env));
    env->cache.line_size_bytes = 64;

#if MEMCAT_OS_WINDOWS
    collect_env_windows(env);
#else
    struct utsname u;
    bool have_uname = uname(&u) == 0;
    const char *machine = have_uname ? u.machine : "unknown";
    const char *release = have_uname ? u.release : "unknown";

#if MEMCAT_OS_MACOS
    if (have_uname) {
        collect_env_macos(env, &u);
    }
#elif MEMCAT_OS_LINUX
    if (have_uname) {
        collect_env_linux(env, &u);
    }
#elif MEMCAT_OS_FREEBSD
    if (have_uname) {
        collect_env_freebsd(env, &u);
    }
#else
    copy_string(env->arch, sizeof(env->arch), machine);
    copy_string(env->kernel_release, sizeof(env->kernel_release), release);
    snprintf(env->os, sizeof(env->os), "Unix (%s %s)", machine, release);
    copy_string(env->cpu_model, sizeof(env->cpu_model), machine);
#endif

    if (env->arch[0] == '\0') {
        copy_string(env->arch, sizeof(env->arch), machine);
    }
    if (env->kernel_release[0] == '\0') {
        copy_string(env->kernel_release, sizeof(env->kernel_release), release);
    }
    if (env->os[0] == '\0') {
        snprintf(env->os, sizeof(env->os), "Unix %s (%s)", release, machine);
    }
    if (env->cpu_model[0] == '\0') {
        copy_string(env->cpu_model, sizeof(env->cpu_model), machine);
    }
    if (env->cores_logical == 0) {
        long online = sysconf(_SC_NPROCESSORS_ONLN);
        env->cores_logical = online > 0 ? (unsigned)online : 1;
    }
    if (env->page_size == 0) {
        long page_size = sysconf(_SC_PAGESIZE);
        env->page_size = page_size > 0 ? (uint64_t)page_size : 4096;
    }
#endif /* MEMCAT_OS_WINDOWS */

    if (env->cache.line_size_bytes == 0) {
        env->cache.line_size_bytes = 64;
    }
    copy_string(env->compiler, sizeof(env->compiler), compiler_string());
    copy_string(env->build_type, sizeof(env->build_type), MEMCAT_BUILD_TYPE_NAME);
    env->neon_available = MEMCAT_HAVE_NEON != 0;
    env->asm_backend_built = MEMCAT_HAVE_ASM != 0;
    copy_string(env->timer_name, sizeof(env->timer_name), memcat_timer_name());
    env->timer_resolution_ns = memcat_timer_resolution_ns();
}
