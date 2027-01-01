#include "memcat/feature.h"
#include "memcat/cli.h"
#include "memcat/bench.h"
#include "memcat/compare.h"
#include "memcat/latency.h"
#include "memcat/memcat.h"
#include "memcat/memory.h"
#include "memcat/output.h"
#include "memcat/platform.h"
#include "memcat/scale.h"
#include "memcat/sweep.h"
#include "memcat/util.h"
#include "memcat/version.h"

#include <ctype.h>
#include <errno.h>
#include <inttypes.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    bool size_set;
    uint64_t size;
    bool threads_set;
    unsigned *threads;
    size_t thread_count;
    bool duration_set;
    double duration_seconds;
    bool repeats_set;
    unsigned repeats;
    bool warmup_set;
    unsigned warmup;
    bool warmup_time_set;
    double warmup_time_seconds;
    bool kernel_set;
    memcat_kernel_t kernel;
    bool align_set;
    uint64_t align;
    bool stride_set;
    uint64_t stride;
    bool passes_set;
    uint64_t passes;
    bool seed_set;
    uint64_t seed;
    bool factor_set;
    double factor;
    bool min_set;
    uint64_t min_size;
    bool max_set;
    uint64_t max_size;
    bool mode_set;
    char mode_text[32];
    bool units_set;
    memcat_units_t units;
    bool qos_set;
    memcat_qos_t qos;
    bool affinity_set;
    int *affinity;
    size_t affinity_count;
    bool shared_buffer;
    bool bw_drop_set;
    double bw_drop_threshold;
    bool lat_jump_set;
    double lat_jump_threshold;
    bool min_sample_bytes_set;
    uint64_t min_sample_bytes;
    bool min_sample_accesses_set;
    uint64_t min_sample_accesses;
    bool sample_time_set;
    double sample_time_seconds;
    const char *json_path;
    const char *csv_path;
} cli_options;

typedef struct {
    FILE *json_file;
    FILE *csv_file;
    bool json_stdout;
    bool csv_stdout;
    bool table;
    /* For regular-file targets, reports are written to a temporary file next
     * to the target and renamed over it only after the command succeeded, so
     * a failed run never truncates an existing report. */
    const char *json_path;
    const char *csv_path;
    char *json_tmp;
    char *csv_tmp;
} cli_outputs;

/* Outputs still pending when the process exits early (usage or runtime error);
 * their temporary files are removed by discard_pending_outputs(). */
static cli_outputs *pending_outputs = NULL;

static void options_free(cli_options *opts)
{
    free(opts->threads);
    free(opts->affinity);
    opts->threads = NULL;
    opts->affinity = NULL;
    opts->thread_count = 0;
    opts->affinity_count = 0;
}

#if defined(__GNUC__) || defined(__clang__)
static _Noreturn void usage_die(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static _Noreturn void runtime_die(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
#endif

static _Noreturn void usage_die(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    fputs("memcat: error: ", stderr);
    vfprintf(stderr, fmt, ap);
    fputc('\n', stderr);
    va_end(ap);
    fputs("Try 'memcat --help' or 'memcat <command> --help'.\n", stderr);
    exit(2);
}

static _Noreturn void runtime_die(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    fputs("memcat: error: ", stderr);
    vfprintf(stderr, fmt, ap);
    fputc('\n', stderr);
    va_end(ap);
    exit(1);
}

static void print_help(FILE *f, const char *topic)
{
    if (topic != NULL) {
        fprintf(f, "Help for command '%s' (general option reference follows)\n\n", topic);
    }
    fprintf(f, "%s %s - cross-architecture memory hierarchy benchmarking suite\n\n",
            MEMCAT_NAME, MEMCAT_VERSION_STRING);
    fputs("Usage:\n"
          "  memcat <command> [options]\n"
          "  memcat help [command]\n"
          "  memcat --version\n\n"
          "Commands:\n"
          "  read       Sequential read bandwidth (selectable SIMD backend)\n"
          "  write      Sequential write bandwidth\n"
          "  copy       Memory copy bandwidth (src -> dst)\n"
          "  latency    Random-access latency via dependency-chained pointer chasing\n"
          "  sweep      Automatic working-set size sweep (bandwidth or latency)\n"
          "  scale      Multithreaded bandwidth scaling across thread counts\n"
          "  compare    Measure every supported backend under identical configuration\n"
          "  info       Show CPU, OS, cache, compiler, build and backend availability\n"
          "  help       Show this help (optionally for one command)\n\n"
          "Common options:\n"
          "  --size <size>        Working set per thread (read/write/copy/scale/compare) or total\n"
          "                       working set (latency). Default 64M. Suffixes: B, K/KiB, M/MiB,\n"
          "                       G/GiB, T/TiB are binary (1024^n); KB, MB, GB, TB are decimal.\n"
          "  --threads <n|list>   Worker count for read/write/copy/sweep/compare; comma list for\n"
          "                       scale, e.g. 1,2,4,6,8,10. Default 1 (scale default 1,2,4).\n"
          "                       Latency is single-threaded (one dependency chain).\n"
          "  --duration <sec>     Fixed-duration mode: each timed sample runs for this many\n"
          "                       seconds (0 < sec <= 86400). Default is fixed transfer size.\n"
          "  --repeats <n>        Timed samples (default 1; sweep default 5).\n"
          "  --warmup <n>         Untimed warm-up passes/samples (default 1; sweep default 2).\n"
          "  --warmup-time <sec>  Additional minimum untimed warm-up time per worker/sweep point.\n"
          "                       Default 0 for direct benchmarks; sweep default 0.05 s.\n"
          "  --kernel <name>      Backend selection. Names: auto, scalar, neon, asm, sve, sve2,\n"
          "                       sse2, avx2, avx512, rvv, vsx, and the hand-written assembly\n"
          "                       twins sse2-asm, avx2-asm, avx512-asm, sve-asm, sve2-asm,\n"
          "                       rvv-asm, vsx-asm (asm backends need -DMEMCAT_ENABLE_ASM=ON).\n"
          "                       Default auto (AArch64: NEON;\n"
          "                       x86-64: AVX2 then SSE2; RISC-V: RVV; POWER: VSX; else scalar).\n"
          "                       auto deliberately never picks the widest ISA (SVE/SVE2/AVX-512) as\n"
          "                       a blanket default; use compare to check what is fastest here.\n"
          "                       Backends compiled for another architecture or unsupported by\n"
          "                       the CPU/OS are rejected with an explanation.\n"
          "  --align <size>       Buffer alignment in bytes (power of two >= 16; default is\n"
          "                       max(64, OS-reported cache line size)).\n"
          "  --units <gb|gib>     Primary table unit: GB/s = 10^9 B/s or GiB/s = 2^30 B/s.\n"
          "                       JSON and CSV always export both GB/s and GiB/s.\n"
          "  --qos <class>        macOS scheduling hint: default | user-interactive |\n"
          "                       user-initiated | utility | background. Applied to worker\n"
          "                       threads (latency uses its dedicated benchmark thread). Only\n"
          "                       'default' is valid on Linux/FreeBSD/Windows. QoS is a hint,\n"
          "                       never strict affinity.\n"
          "  --affinity <list>    CPU pinning: ids/ranges, e.g. 0-3,6. Linux uses\n"
          "                       sched_setaffinity, FreeBSD cpuset_setaffinity, Windows\n"
          "                       SetThreadAffinityMask (CPUs 0-63); worker i uses\n"
          "                       cpus[i % count], latency uses the first listed CPU. On macOS\n"
          "                       this warns and is ignored (no strict CPU pinning API).\n"
          "  --shared-buffer      Share the source buffer across workers (read/copy only). The\n"
          "                       default is a separate buffer per worker; copy keeps private\n"
          "                       destinations. Shared writes are rejected (data race).\n"
          "  --json <path|->      Write JSON export (memcat.v1) to a file, or '-' for JSON on\n"
          "                       stdout (suppresses the human table).\n"
          "  --csv <path|->       Write CSV export to a file, or '-' for CSV on stdout (suppresses\n"
          "                       the human table).\n"
          "  -h, --help           Show help (also accepted after a command).\n\n"
          "Timing refinement options:\n"
          "  --sample-time <sec>  latency, or sweep: minimum wall duration of each fixed-work\n"
          "                       timed sample (0 disables; sweep default 0.0005 s). Extra passes\n"
          "                       are added until both the work and time floors are met; elapsed\n"
          "                       time and bytes are measured over the actual work done.\n"
          "  --min-sample-bytes <size>  Bandwidth sweep: minimum payload bytes per worker per\n"
          "                       timed sample (default 8M; 0 means one pass).\n"
          "  --min-sample-accesses <n>  Latency sweep: minimum dependent loads per timed sample\n"
          "                       (default 262144).\n\n"
          "Latency options (latency, or sweep --mode latency):\n"
          "  --stride <size>      Byte stride between chain nodes (default: cache line size).\n"
          "  --passes <n>         Chain passes per timed sample in fixed-size mode (default 4).\n"
          "  --seed <n>           Permutation seed, decimal or 0x hex (default 0x9e3779b97f4a7c15).\n\n"
          "Sweep options:\n"
          "  --min <size>         Minimum working-set size (default 4K).\n"
          "  --max <size>         Maximum working-set size (default 512M).\n"
          "  --factor <f>         Geometric step factor > 1.0 (default 2.0). Intermediate sizes\n"
          "                       are rounded to ~1.6% relative granularity (at most 1 MiB).\n"
          "  --mode <mode>        read | write | copy | latency (default read).\n"
          "  --stride/--passes/--seed   Latency sweep parameters (only with --mode latency).\n"
          "  --bw-drop-threshold <pct>   Flag candidate bandwidth drops >= pct (default 15).\n"
          "  --lat-jump-threshold <pct>  Flag candidate latency jumps >= pct (default 25).\n\n"
          "Scale and compare options:\n"
          "  --mode <mode>        read | write | copy (default read).\n"
          "  scale --threads <list>     Comma-separated counts, sorted and de-duplicated\n"
          "                       (default 1,2,4).\n"
          "  compare              Runs every available backend with the same configuration,\n"
          "                       reports aggregate/per-thread statistics, speedup vs scalar and\n"
          "                       checksum agreement; unavailable backends are listed with why.\n\n"
          "Units and measurement interpretation:\n"
          "  GB/s = 10^9 bytes/s; GiB/s = 2^30 bytes/s; 1 GiB/s = 1.073741824 GB/s.\n"
          "  Latency is always reported in nanoseconds (ns).\n"
          "  Reported bandwidth is EFFECTIVE APPLICATION BANDWIDTH on payload bytes, not\n"
          "  physical DRAM traffic. Copy counts each copied byte once (payload), while DRAM\n"
          "  sees a read and a write; writes may also incur write-allocate/RFO traffic.\n"
          "  Per-thread statistics report median and mean separately. Sweep transitions are\n"
          "  heuristic candidates, never confirmed cache levels.\n\n"
          "Examples:\n"
          "  memcat read --size 256M --threads 4\n"
          "  memcat write --size 256M --threads 10\n"
          "  memcat copy --size 256M\n"
          "  memcat latency --size 64M\n"
          "  memcat sweep --min 4K --max 512M\n"
          "  memcat scale --size 256M --threads 1,2,4,6,8,10\n"
          "  memcat compare --size 256M --mode read --json compare.json\n"
          "  memcat read --size 256M --threads 8 --duration 2 --repeats 3 --json out.json\n"
          "  memcat sweep --mode read --min 4K --max 256M --factor 1.5 --csv sweep.csv\n",
          f);
}

/* ========================================================================= */
/* Option parsing helpers                                                    */
/* ========================================================================= */

static bool opt_match(const char *arg, const char *name, const char **inline_value)
{
    size_t len = strlen(name);
    if (strncmp(arg, name, len) != 0) {
        return false;
    }
    if (arg[len] == '\0') {
        *inline_value = NULL;
        return true;
    }
    if (arg[len] == '=') {
        *inline_value = arg + len + 1;
        return true;
    }
    return false;
}

static const char *opt_value(int argc, char **argv, int *index, const char *name,
                             const char *inline_value)
{
    if (inline_value != NULL) {
        if (inline_value[0] == '\0') {
            usage_die("option '%s' requires a non-empty value", name);
        }
        return inline_value;
    }
    if (*index + 1 >= argc) {
        usage_die("option '%s' requires a value", name);
    }
    (*index)++;
    return argv[*index];
}

static uint64_t size_opt(const char *name, const char *text)
{
    uint64_t value = 0;
    char err[192] = "";
    if (!memcat_parse_size(text, &value, err, sizeof(err))) {
        usage_die("invalid value for %s: %s", name, err);
    }
    return value;
}

static double double_opt(const char *name, const char *text)
{
    double value = 0.0;
    char err[192] = "";
    if (!memcat_parse_double(text, &value, err, sizeof(err))) {
        usage_die("invalid value for %s: %s", name, err);
    }
    return value;
}

static unsigned uint_opt(const char *name, const char *text, uint64_t min_value,
                         uint64_t max_value)
{
    unsigned value = 0;
    char err[192] = "";
    if (!memcat_parse_uint_range(text, min_value, max_value, &value, err, sizeof(err))) {
        usage_die("invalid value for %s: %s", name, err);
    }
    return value;
}

static uint64_t passes_opt(const char *name, const char *text)
{
    uint64_t value = 0;
    char err[192] = "";
    if (!memcat_parse_u64(text, &value, err, sizeof(err)) || value < 1 ||
        value > MEMCAT_MAX_LATENCY_PASSES) {
        usage_die("invalid value for %s: '%s' (expected integer 1..1000000000)", name, text);
    }
    return value;
}

static uint64_t seed_opt(const char *name, const char *text)
{
    if (text == NULL || text[0] == '\0' || text[0] == '-' || text[0] == '+' ||
        isspace((unsigned char)text[0])) {
        usage_die("invalid value for %s: '%s' (expected decimal or 0x hex)", name,
                  text != NULL ? text : "");
    }
    errno = 0;
    char *end = NULL;
    /* Decimal, or hex with a 0x/0X prefix.  A leading zero is not octal. */
    const bool hex = text[0] == '0' && (text[1] == 'x' || text[1] == 'X');
    const char *digits = hex ? text + 2 : text;
    if (digits[0] == '\0' || digits[0] == '-' || digits[0] == '+' ||
        isspace((unsigned char)digits[0])) {
        usage_die("invalid value for %s: '%s' (expected decimal or 0x hex)", name, text);
    }
    unsigned long long value = strtoull(digits, &end, hex ? 16 : 10);
    if (end == digits || *end != '\0' || errno == ERANGE) {
        usage_die("invalid value for %s: '%s' (expected decimal or 0x hex)", name, text);
    }
    return (uint64_t)value;
}

static int compare_unsigned(const void *lhs, const void *rhs)
{
    unsigned a = *(const unsigned *)lhs;
    unsigned b = *(const unsigned *)rhs;
    return (a > b) - (a < b);
}

static size_t sort_unique_unsigned(unsigned *values, size_t count)
{
    if (count == 0) {
        return 0;
    }
    qsort(values, count, sizeof(unsigned), compare_unsigned);
    size_t out = 1;
    for (size_t i = 1; i < count; i++) {
        if (values[i] != values[out - 1]) {
            values[out++] = values[i];
        }
    }
    return out;
}

static void parse_options(const char *cmd, int argc, char **argv, cli_options *opts,
                          bool *want_help)
{
    memset(opts, 0, sizeof(*opts));
    opts->kernel = MEMCAT_KERNEL_AUTO;
    opts->qos = MEMCAT_QOS_DEFAULT;
    opts->units = MEMCAT_UNITS_GB;
    *want_help = false;

    for (int i = 2; i < argc; i++) {
        const char *arg = argv[i];
        const char *iv = NULL;

        if (strcmp(arg, "--help") == 0 || strcmp(arg, "-h") == 0) {
            *want_help = true;
            return;
        }
        if (strncmp(arg, "--", 2) != 0) {
            usage_die("unexpected argument '%s' for command '%s'", arg, cmd);
        }

        if (opt_match(arg, "--size", &iv)) {
            const char *v = opt_value(argc, argv, &i, "--size", iv);
            opts->size = size_opt("--size", v);
            opts->size_set = true;
        } else if (opt_match(arg, "--threads", &iv)) {
            const char *v = opt_value(argc, argv, &i, "--threads", iv);
            free(opts->threads);
            opts->threads = NULL;
            opts->thread_count = 0;
            char err[192] = "";
            if (!memcat_parse_thread_list(v, &opts->threads, &opts->thread_count,
                                          MEMCAT_MAX_THREADS, err, sizeof(err))) {
                usage_die("invalid value for --threads: %s", err);
            }
            opts->threads_set = true;
        } else if (opt_match(arg, "--duration", &iv)) {
            const char *v = opt_value(argc, argv, &i, "--duration", iv);
            double d = double_opt("--duration", v);
            if (!(d > 0.0) || d > 86400.0) {
                usage_die("--duration must be greater than 0 and at most 86400 seconds (got '%s')",
                          v);
            }
            opts->duration_seconds = d;
            opts->duration_set = true;
        } else if (opt_match(arg, "--repeats", &iv)) {
            const char *v = opt_value(argc, argv, &i, "--repeats", iv);
            opts->repeats = uint_opt("--repeats", v, 1, MEMCAT_MAX_REPEATS);
            opts->repeats_set = true;
        } else if (opt_match(arg, "--warmup", &iv)) {
            const char *v = opt_value(argc, argv, &i, "--warmup", iv);
            opts->warmup = uint_opt("--warmup", v, 0, MEMCAT_MAX_WARMUP);
            opts->warmup_set = true;
        } else if (opt_match(arg, "--warmup-time", &iv)) {
            const char *v = opt_value(argc, argv, &i, "--warmup-time", iv);
            double d = double_opt("--warmup-time", v);
            if (d > 3600.0) {
                usage_die("--warmup-time must be between 0 and 3600 seconds (got '%s')", v);
            }
            opts->warmup_time_seconds = d;
            opts->warmup_time_set = true;
        } else if (opt_match(arg, "--min-sample-bytes", &iv)) {
            const char *v = opt_value(argc, argv, &i, "--min-sample-bytes", iv);
            opts->min_sample_bytes = size_opt("--min-sample-bytes", v);
            opts->min_sample_bytes_set = true;
        } else if (opt_match(arg, "--min-sample-accesses", &iv)) {
            const char *v = opt_value(argc, argv, &i, "--min-sample-accesses", iv);
            char err[192] = "";
            if (!memcat_parse_u64(v, &opts->min_sample_accesses, err, sizeof(err))) {
                usage_die("invalid value for --min-sample-accesses: %s", err);
            }
            opts->min_sample_accesses_set = true;
        } else if (opt_match(arg, "--sample-time", &iv)) {
            const char *v = opt_value(argc, argv, &i, "--sample-time", iv);
            double d = double_opt("--sample-time", v);
            if (d > 3600.0) {
                usage_die("--sample-time must be between 0 and 3600 seconds (got '%s')", v);
            }
            opts->sample_time_seconds = d;
            opts->sample_time_set = true;
        } else if (opt_match(arg, "--kernel", &iv)) {
            const char *v = opt_value(argc, argv, &i, "--kernel", iv);
            if (!memcat_kernel_parse(v, &opts->kernel)) {
                usage_die("invalid value for --kernel: '%s' (use auto, scalar, neon, asm, sve, "
                          "sve2, sse2, avx2, avx512, rvv, vsx, or <isa>-asm for sse2, avx2, avx512, "
                          "sve, sve2, rvv, vsx)",
                          v);
            }
            opts->kernel_set = true;
        } else if (opt_match(arg, "--align", &iv)) {
            const char *v = opt_value(argc, argv, &i, "--align", iv);
            opts->align = size_opt("--align", v);
            opts->align_set = true;
        } else if (opt_match(arg, "--stride", &iv)) {
            const char *v = opt_value(argc, argv, &i, "--stride", iv);
            opts->stride = size_opt("--stride", v);
            opts->stride_set = true;
        } else if (opt_match(arg, "--passes", &iv)) {
            const char *v = opt_value(argc, argv, &i, "--passes", iv);
            opts->passes = passes_opt("--passes", v);
            opts->passes_set = true;
        } else if (opt_match(arg, "--seed", &iv)) {
            const char *v = opt_value(argc, argv, &i, "--seed", iv);
            opts->seed = seed_opt("--seed", v);
            opts->seed_set = true;
        } else if (opt_match(arg, "--factor", &iv)) {
            const char *v = opt_value(argc, argv, &i, "--factor", iv);
            opts->factor = double_opt("--factor", v);
            opts->factor_set = true;
        } else if (opt_match(arg, "--min", &iv)) {
            const char *v = opt_value(argc, argv, &i, "--min", iv);
            opts->min_size = size_opt("--min", v);
            opts->min_set = true;
        } else if (opt_match(arg, "--max", &iv)) {
            const char *v = opt_value(argc, argv, &i, "--max", iv);
            opts->max_size = size_opt("--max", v);
            opts->max_set = true;
        } else if (opt_match(arg, "--mode", &iv)) {
            const char *v = opt_value(argc, argv, &i, "--mode", iv);
            if (strlen(v) >= sizeof(opts->mode_text)) {
                usage_die("invalid value for --mode: '%s'", v);
            }
            snprintf(opts->mode_text, sizeof(opts->mode_text), "%s", v);
            opts->mode_set = true;
        } else if (opt_match(arg, "--units", &iv)) {
            const char *v = opt_value(argc, argv, &i, "--units", iv);
            if (!memcat_units_parse(v, &opts->units)) {
                usage_die("invalid value for --units: '%s' (use gb or gib)", v);
            }
            opts->units_set = true;
        } else if (opt_match(arg, "--qos", &iv)) {
            const char *v = opt_value(argc, argv, &i, "--qos", iv);
            if (!memcat_qos_parse(v, &opts->qos)) {
                usage_die("invalid value for --qos: '%s' (use default, user-interactive, "
                          "user-initiated, utility or background)",
                          v);
            }
            opts->qos_set = true;
        } else if (opt_match(arg, "--affinity", &iv)) {
            const char *v = opt_value(argc, argv, &i, "--affinity", iv);
            free(opts->affinity);
            opts->affinity = NULL;
            opts->affinity_count = 0;
            char err[192] = "";
            if (!memcat_parse_affinity_list(v, &opts->affinity, &opts->affinity_count, 1024, err,
                                            sizeof(err))) {
                usage_die("invalid value for --affinity: %s", err);
            }
            opts->affinity_set = true;
        } else if (strcmp(arg, "--shared-buffer") == 0) {
            opts->shared_buffer = true;
        } else if (opt_match(arg, "--bw-drop-threshold", &iv)) {
            const char *v = opt_value(argc, argv, &i, "--bw-drop-threshold", iv);
            opts->bw_drop_threshold = double_opt("--bw-drop-threshold", v);
            opts->bw_drop_set = true;
        } else if (opt_match(arg, "--lat-jump-threshold", &iv)) {
            const char *v = opt_value(argc, argv, &i, "--lat-jump-threshold", iv);
            opts->lat_jump_threshold = double_opt("--lat-jump-threshold", v);
            opts->lat_jump_set = true;
        } else if (opt_match(arg, "--json", &iv)) {
            opts->json_path = opt_value(argc, argv, &i, "--json", iv);
        } else if (opt_match(arg, "--csv", &iv)) {
            opts->csv_path = opt_value(argc, argv, &i, "--csv", iv);
        } else {
            usage_die("unknown option '%s' for command '%s'", arg, cmd);
        }
    }
}

static void discard_pending_outputs(void)
{
    cli_outputs *out = pending_outputs;
    if (out == NULL) {
        return;
    }
    pending_outputs = NULL;
    if (out->json_file != NULL && out->json_file != stdout) {
        fclose(out->json_file);
    }
    if (out->csv_file != NULL && out->csv_file != stdout) {
        fclose(out->csv_file);
    }
    if (out->json_tmp != NULL) {
        remove(out->json_tmp);
    }
    if (out->csv_tmp != NULL) {
        remove(out->csv_tmp);
    }
    free(out->json_tmp);
    free(out->csv_tmp);
    out->json_file = NULL;
    out->csv_file = NULL;
    out->json_tmp = NULL;
    out->csv_tmp = NULL;
}

/* Open one export target.  Regular files (or paths that do not exist yet) get
 * a temporary sibling file; devices, FIFOs and symlinks are written directly. */
static FILE *open_output_file(const char *kind, const char *path, char **tmp_out)
{
    *tmp_out = NULL;
    if (!memcat_path_can_replace(path)) {
        FILE *f = fopen(path, "w");
        if (f == NULL) {
            runtime_die("cannot open %s output '%s': %s", kind, path, strerror(errno));
        }
        return f;
    }
    /* An existing report must still be writable by us, exactly as when it was
     * opened directly; "r+" neither creates nor truncates it. */
    FILE *probe = fopen(path, "r+");
    if (probe != NULL) {
        fclose(probe);
    } else if (errno != ENOENT) {
        runtime_die("cannot open %s output '%s': %s", kind, path, strerror(errno));
    }
    const size_t n = strlen(path) + 48;
    char *tmp = (char *)malloc(n);
    if (tmp == NULL) {
        runtime_die("out of memory while opening %s output '%s'", kind, path);
    }
    snprintf(tmp, n, "%s.%lu.memcat-tmp", path, memcat_process_id());
    FILE *f = fopen(tmp, "w");
    if (f == NULL) {
        const int e = errno;
        free(tmp);
        runtime_die("cannot open %s output '%s': %s", kind, path, strerror(e));
    }
    *tmp_out = tmp;
    return f;
}

static void open_outputs(const cli_options *opts, cli_outputs *out)
{
    static bool cleanup_registered = false;
    memset(out, 0, sizeof(*out));
    out->table = true;
    if (opts->json_path != NULL && opts->csv_path != NULL &&
        strcmp(opts->json_path, "-") == 0 && strcmp(opts->csv_path, "-") == 0) {
        usage_die("--json - and --csv - cannot both write to stdout");
    }
    if (opts->json_path != NULL && opts->csv_path != NULL &&
        strcmp(opts->json_path, "-") != 0 && strcmp(opts->csv_path, "-") != 0 &&
        (strcmp(opts->json_path, opts->csv_path) == 0 ||
         memcat_paths_same_file(opts->json_path, opts->csv_path))) {
        usage_die("--json and --csv must not write to the same file");
    }
    if (!cleanup_registered) {
        atexit(discard_pending_outputs);
        cleanup_registered = true;
    }
    pending_outputs = out;
    if (opts->json_path != NULL) {
        if (strcmp(opts->json_path, "-") == 0) {
            out->json_file = stdout;
            out->json_stdout = true;
            out->table = false;
        } else {
            out->json_path = opts->json_path;
            out->json_file = open_output_file("JSON", opts->json_path, &out->json_tmp);
        }
    }
    if (opts->csv_path != NULL) {
        if (strcmp(opts->csv_path, "-") == 0) {
            out->csv_file = stdout;
            out->csv_stdout = true;
            out->table = false;
        } else {
            out->csv_path = opts->csv_path;
            out->csv_file = open_output_file("CSV", opts->csv_path, &out->csv_tmp);
        }
    }
}

/* Flush and close one export; on success move its temporary file into place. */
static void commit_output_file(const char *kind, FILE **file, const char *path, char **tmp)
{
    if (*file == NULL) {
        return;
    }
    FILE *f = *file;
    if (fflush(f) != 0 || ferror(f)) {
        runtime_die("failed while writing %s output", kind);
    }
    if (f == stdout) {
        *file = NULL;
        return;
    }
    *file = NULL;
    if (fclose(f) != 0) {
        runtime_die("failed while writing %s output '%s': %s", kind, path, strerror(errno));
    }
    if (*tmp != NULL) {
        const int rc = memcat_replace_file(*tmp, path);
        if (rc != 0) {
            runtime_die("cannot replace %s output '%s': %s", kind, path, strerror(rc));
        }
        free(*tmp);
        *tmp = NULL;
    }
}

static void close_outputs(cli_outputs *out)
{
    commit_output_file("JSON", &out->json_file, out->json_path, &out->json_tmp);
    commit_output_file("CSV", &out->csv_file, out->csv_path, &out->csv_tmp);
    pending_outputs = NULL;
}

/* ========================================================================= */
/* Shared command helpers                                                    */
/* ========================================================================= */

static uint64_t seconds_to_ns(double seconds)
{
    if (!(seconds > 0.0)) {
        return 0;
    }
    double ns = seconds * (double)MEMCAT_NS_PER_SECOND;
    return (uint64_t)(ns + 0.5);
}

static uint64_t default_alignment(const memcat_env *env)
{
    uint64_t line = env->cache.line_size_bytes;
    if (line >= 64 && line <= (1ULL << 20) && memcat_is_power_of_two((size_t)line)) {
        return line;
    }
    return 64;
}

static void warn_oversubscription(unsigned threads, const memcat_env *env)
{
    if (env->cores_logical > 0 && threads > env->cores_logical) {
        fprintf(stderr,
                "memcat: warning: %u threads exceeds %u online logical CPUs; results include "
                "oversubscription.\n",
                threads, env->cores_logical);
    }
}

/* Shortest timed sample worth trusting: 1000 clock ticks, and never below
 * 10 us so per-sample call and clock-read overhead stays small. */
static uint64_t short_sample_threshold_ns(const memcat_env *env)
{
    const uint64_t floor_ns = 10000;
    const uint64_t res = env->timer_resolution_ns;
    if (res > UINT64_MAX / 1000u) {
        return UINT64_MAX;
    }
    return res * 1000u > floor_ns ? res * 1000u : floor_ns;
}

static void warn_short_samples(uint64_t shortest_ns, const memcat_env *env)
{
    const uint64_t threshold = short_sample_threshold_ns(env);
    if (shortest_ns >= threshold) {
        return;
    }
    fprintf(stderr,
            "memcat: warning: shortest timed sample took %" PRIu64 " ns (timer resolution %" PRIu64
            " ns); samples under %" PRIu64 " ns are dominated by timer and call overhead. "
            "Use a larger --size or --duration.\n",
            shortest_ns, env->timer_resolution_ns, threshold);
}

static uint64_t bench_shortest_sample_ns(const memcat_bench_result *res)
{
    uint64_t shortest = UINT64_MAX;
    for (unsigned s = 0; s < res->repeats; s++) {
        if (res->samples[s].wall_elapsed_ns < shortest) {
            shortest = res->samples[s].wall_elapsed_ns;
        }
    }
    return shortest;
}

static void warn_memory_pressure(long double total_bytes, const memcat_env *env)
{
    if (env->total_memory_bytes == 0 || total_bytes <= 0.0L) {
        return;
    }
    long double limit = (long double)env->total_memory_bytes * 0.75L;
    if (total_bytes > limit) {
        char human[32];
        char mem[32];
        long double clamped = total_bytes > (long double)UINT64_MAX
                                  ? (long double)UINT64_MAX
                                  : total_bytes;
        memcat_format_bytes((uint64_t)clamped, human, sizeof(human));
        memcat_format_bytes(env->total_memory_bytes, mem, sizeof(mem));
        fprintf(stderr,
                "memcat: warning: total buffer allocation %s exceeds 75%% of OS-reported "
                "physical memory %s; expect memory pressure, swapping, noisy results or "
                "allocation failure.\n",
                human, mem);
    }
}

static long double bench_allocation_bytes(memcat_bench_mode mode, memcat_buffer_placement placement,
                                          uint64_t size, unsigned threads)
{
    long double factor = mode == MEMCAT_BENCH_COPY ? 2.0L : 1.0L;
    if (placement == MEMCAT_BUFFERS_SHARED) {
        return (long double)size +
               (mode == MEMCAT_BENCH_COPY ? (long double)size * (long double)threads : 0.0L);
    }
    return (long double)size * (long double)threads * factor;
}

static void warn_affinity_if_unsupported(cli_options *opts)
{
    if (!opts->affinity_set || memcat_platform_supports_affinity()) {
        return;
    }
#if MEMCAT_OS_MACOS
    fputs("memcat: warning: --affinity is not supported on macOS (no strict CPU pinning API); "
          "ignoring it. Use --qos to influence P/E-core scheduling.\n",
          stderr);
#else
    fputs("memcat: warning: --affinity is not supported on this platform; ignoring it.\n", stderr);
#endif
    free(opts->affinity);
    opts->affinity = NULL;
    opts->affinity_count = 0;
    opts->affinity_set = false;
}

static void check_qos_supported(const cli_options *opts)
{
    if (opts->qos != MEMCAT_QOS_DEFAULT && !memcat_platform_supports_qos()) {
        usage_die("--qos %s is only supported on macOS (use --qos default)",
                  memcat_qos_name(opts->qos));
    }
}

static bool has_sweep_only_options(const cli_options *opts)
{
    return opts->factor_set || opts->min_set || opts->max_set || opts->mode_set ||
           opts->bw_drop_set || opts->lat_jump_set;
}

static bool has_latency_only_options(const cli_options *opts)
{
    return opts->stride_set || opts->passes_set || opts->seed_set;
}

/* ========================================================================= */
/* Command handlers                                                          */
/* ========================================================================= */

static void run_bench_command(const char *cmd, memcat_bench_mode mode, const cli_options *opts,
                              cli_options *mutable_opts, const memcat_env *env,
                              cli_outputs *out)
{
    if (has_sweep_only_options(opts)) {
        usage_die("sweep options (--min/--max/--factor/--mode/...) are not valid for '%s'", cmd);
    }
    if (has_latency_only_options(opts)) {
        usage_die("--stride/--passes/--seed only apply to latency benchmarks");
    }
    if (opts->min_sample_bytes_set || opts->min_sample_accesses_set || opts->sample_time_set) {
        usage_die("--min-sample-bytes/--min-sample-accesses/--sample-time only apply to sweeps");
    }
    if (opts->threads_set && opts->thread_count != 1) {
        usage_die("'%s' takes a single --threads value; use 'memcat scale --threads ...' for "
                  "thread scaling",
                  cmd);
    }
    warn_affinity_if_unsupported(mutable_opts);
    check_qos_supported(opts);

    memcat_bench_config cfg;
    memcat_bench_config_init(&cfg);
    cfg.mode = mode;
    cfg.size_bytes = opts->size_set ? opts->size : 64ULL * 1024ULL * 1024ULL;
    cfg.threads = opts->threads_set ? opts->threads[0] : 1;
    cfg.warmup = opts->warmup_set ? opts->warmup : 1;
    cfg.repeats = opts->repeats_set ? opts->repeats : 1;
    cfg.warmup_time_ns = opts->warmup_time_set ? seconds_to_ns(opts->warmup_time_seconds) : 0;
    cfg.min_sample_duration_ns = 0;
    cfg.run_mode = opts->duration_set ? MEMCAT_RUN_FIXED_DURATION : MEMCAT_RUN_FIXED_SIZE;
    cfg.duration_seconds = opts->duration_set ? opts->duration_seconds : 1.0;
    cfg.alignment = opts->align_set ? opts->align : default_alignment(env);
    cfg.placement = opts->shared_buffer ? MEMCAT_BUFFERS_SHARED : MEMCAT_BUFFERS_SEPARATE;
    cfg.inner_iterations = 1;
    cfg.kernel = opts->kernel;
    cfg.qos = opts->qos;
    cfg.affinity_cpus = mutable_opts->affinity;
    cfg.affinity_cpu_count = mutable_opts->affinity_count;
    cfg.write_seed = MEMCAT_DEFAULT_WRITE_SEED;

    char err[256] = "";
    if (!memcat_bench_validate(&cfg, err, sizeof(err))) {
        usage_die("%s", err);
    }
    warn_oversubscription(cfg.threads, env);
    warn_memory_pressure(bench_allocation_bytes(cfg.mode, cfg.placement, cfg.size_bytes,
                                                 cfg.threads),
                         env);

    memcat_bench_result res;
    if (!memcat_bench_run(&cfg, &res, err, sizeof(err))) {
        runtime_die("%s", err);
    }
    warn_short_samples(bench_shortest_sample_ns(&res), env);
    if (out->table) {
        memcat_print_bench_table(stdout, &res, env, opts->units);
    }
    if (out->json_file != NULL) {
        memcat_write_bench_json(out->json_file, &res, env);
    }
    if (out->csv_file != NULL) {
        memcat_write_bench_csv(out->csv_file, &res, env);
    }
    memcat_bench_result_free(&res);
}

static void run_latency_command(const cli_options *opts, cli_options *mutable_opts,
                                const memcat_env *env, cli_outputs *out)
{
    if (opts->shared_buffer) {
        usage_die("--shared-buffer is not applicable to latency");
    }
    if (opts->align_set) {
        usage_die("--align is not applicable to latency (the chain buffer is 64-byte aligned)");
    }
    if (has_sweep_only_options(opts)) {
        usage_die("sweep options (--min/--max/--factor/--mode/...) are not valid for 'latency'");
    }
    if (opts->min_sample_bytes_set || opts->min_sample_accesses_set) {
        usage_die("--min-sample-bytes/--min-sample-accesses only apply to sweeps");
    }
    if (opts->kernel_set && opts->kernel != MEMCAT_KERNEL_AUTO) {
        usage_die("--kernel does not apply to latency (pointer chasing uses scalar dependent "
                  "loads)");
    }
    if (opts->threads_set && (opts->thread_count != 1 || opts->threads[0] != 1)) {
        usage_die("latency is single-threaded (one dependency chain); use --threads 1");
    }
    warn_affinity_if_unsupported(mutable_opts);
    check_qos_supported(opts);

    memcat_latency_config cfg;
    memcat_latency_config_init(&cfg);
    cfg.size_bytes = opts->size_set ? opts->size : 64ULL * 1024ULL * 1024ULL;
    cfg.stride_bytes = opts->stride_set
                           ? opts->stride
                           : memcat_latency_default_stride(env->cache.line_size_bytes);
    cfg.seed = opts->seed_set ? opts->seed : MEMCAT_DEFAULT_LATENCY_SEED;
    cfg.passes = opts->passes_set ? opts->passes : 4;
    cfg.warmup = opts->warmup_set ? opts->warmup : 1;
    cfg.repeats = opts->repeats_set ? opts->repeats : 1;
    cfg.warmup_time_ns = opts->warmup_time_set ? seconds_to_ns(opts->warmup_time_seconds) : 0;
    cfg.min_sample_duration_ns = opts->sample_time_set ? seconds_to_ns(opts->sample_time_seconds) : 0;
    cfg.qos = opts->qos;
    cfg.affinity_cpus = mutable_opts->affinity;
    cfg.affinity_cpu_count = mutable_opts->affinity_count;
    cfg.run_mode = opts->duration_set ? MEMCAT_RUN_FIXED_DURATION : MEMCAT_RUN_FIXED_SIZE;
    cfg.duration_seconds = opts->duration_set ? opts->duration_seconds : 1.0;

    char err[256] = "";
    if (!memcat_latency_validate(&cfg, err, sizeof(err))) {
        usage_die("%s", err);
    }

    memcat_latency_result res;
    if (!memcat_latency_run(&cfg, &res, err, sizeof(err))) {
        runtime_die("%s", err);
    }
    {
        uint64_t shortest = UINT64_MAX;
        for (unsigned s = 0; s < res.repeats; s++) {
            if (res.samples[s].elapsed_ns < shortest) {
                shortest = res.samples[s].elapsed_ns;
            }
        }
        warn_short_samples(shortest, env);
    }
    if (out->table) {
        memcat_print_latency_table(stdout, &res, env);
    }
    if (out->json_file != NULL) {
        memcat_write_latency_json(out->json_file, &res, env);
    }
    if (out->csv_file != NULL) {
        memcat_write_latency_csv(out->csv_file, &res, env);
    }
    memcat_latency_result_free(&res);
}

static void run_sweep_command(const cli_options *opts, cli_options *mutable_opts,
                              const memcat_env *env, cli_outputs *out)
{
    if (opts->size_set) {
        usage_die("sweep uses --min and --max, not --size");
    }
    if (opts->duration_set) {
        usage_die("--duration is not applicable to sweep (sweep uses fixed-work samples with "
                  "adaptive inner iterations and optional minimum sample time)");
    }
    if (opts->threads_set && opts->thread_count != 1) {
        usage_die("sweep takes a single --threads value");
    }

    memcat_sweep_metric metric = MEMCAT_SWEEP_BANDWIDTH;
    memcat_bench_mode bench_mode = MEMCAT_BENCH_READ;
    if (opts->mode_set) {
        if (memcat_str_ieq(opts->mode_text, "latency")) {
            metric = MEMCAT_SWEEP_LATENCY;
        } else if (!memcat_bench_mode_parse(opts->mode_text, &bench_mode)) {
            usage_die("invalid value for --mode: '%s' (use read, write, copy or latency)",
                      opts->mode_text);
        }
    }

    unsigned threads = opts->threads_set ? opts->threads[0] : 1;
    if (metric == MEMCAT_SWEEP_LATENCY) {
        if (opts->shared_buffer) {
            usage_die("--shared-buffer is not applicable to latency sweeps");
        }
        if (opts->align_set) {
            usage_die("--align is not applicable to latency sweeps");
        }
        if (opts->kernel_set && opts->kernel != MEMCAT_KERNEL_AUTO) {
            usage_die("--kernel does not apply to latency sweeps (pointer chasing uses scalar "
                      "dependent loads)");
        }
        if (opts->min_sample_bytes_set) {
            usage_die("--min-sample-bytes only applies to bandwidth sweeps; use "
                      "--min-sample-accesses for latency sweeps");
        }
        if (threads != 1) {
            usage_die("latency sweep is single-threaded; use --threads 1");
        }
        warn_affinity_if_unsupported(mutable_opts);
        check_qos_supported(opts);
    } else {
        if (has_latency_only_options(opts)) {
            usage_die("--stride/--passes/--seed only apply to latency sweeps (--mode latency)");
        }
        if (opts->min_sample_accesses_set) {
            usage_die("--min-sample-accesses only applies to latency sweeps (--mode latency); "
                      "use --min-sample-bytes/--sample-time for bandwidth sweeps");
        }
        warn_affinity_if_unsupported(mutable_opts);
        check_qos_supported(opts);
        warn_oversubscription(threads, env);
    }

    memcat_sweep_config cfg;
    memcat_sweep_config_init(&cfg);
    cfg.metric = metric;
    cfg.bench_mode = bench_mode;
    cfg.min_size = opts->min_set ? opts->min_size : MEMCAT_SWEEP_DEFAULT_MIN;
    cfg.max_size = opts->max_set ? opts->max_size : MEMCAT_SWEEP_DEFAULT_MAX;
    cfg.factor = opts->factor_set ? opts->factor : MEMCAT_SWEEP_DEFAULT_FACTOR;
    cfg.threads = threads;
    cfg.warmup = opts->warmup_set ? opts->warmup : MEMCAT_SWEEP_DEFAULT_WARMUP;
    cfg.repeats = opts->repeats_set ? opts->repeats : MEMCAT_SWEEP_DEFAULT_REPEATS;
    if (opts->warmup_time_set) {
        cfg.warmup_time_ns = seconds_to_ns(opts->warmup_time_seconds);
    }
    if (opts->sample_time_set) {
        cfg.min_sample_duration_ns = seconds_to_ns(opts->sample_time_seconds);
    }
    if (opts->min_sample_bytes_set) {
        cfg.min_sample_bytes = opts->min_sample_bytes;
    }
    if (opts->min_sample_accesses_set) {
        cfg.min_sample_accesses = opts->min_sample_accesses;
    }
    cfg.alignment = opts->align_set ? opts->align : default_alignment(env);
    cfg.kernel = metric == MEMCAT_SWEEP_LATENCY ? MEMCAT_KERNEL_AUTO : opts->kernel;
    cfg.qos = opts->qos;
    cfg.affinity_cpus = mutable_opts->affinity;
    cfg.affinity_cpu_count = mutable_opts->affinity_count;
    cfg.placement = opts->shared_buffer ? MEMCAT_BUFFERS_SHARED : MEMCAT_BUFFERS_SEPARATE;
    cfg.write_seed = MEMCAT_DEFAULT_WRITE_SEED;
    cfg.stride_bytes = opts->stride_set ? opts->stride
                                        : memcat_latency_default_stride(env->cache.line_size_bytes);
    cfg.passes = opts->passes_set ? opts->passes : 4;
    cfg.seed = opts->seed_set ? opts->seed : MEMCAT_DEFAULT_LATENCY_SEED;
    cfg.bandwidth_drop_threshold_pct =
        opts->bw_drop_set ? opts->bw_drop_threshold : MEMCAT_SWEEP_DEFAULT_BW_DROP_PCT;
    cfg.latency_increase_threshold_pct =
        opts->lat_jump_set ? opts->lat_jump_threshold : MEMCAT_SWEEP_DEFAULT_LATENCY_JUMP_PCT;

    char err[256] = "";
    if (!memcat_sweep_validate(&cfg, err, sizeof(err))) {
        usage_die("%s", err);
    }
    if (metric == MEMCAT_SWEEP_BANDWIDTH) {
        warn_memory_pressure(bench_allocation_bytes(bench_mode, cfg.placement, cfg.max_size,
                                                     cfg.threads),
                             env);
    }

    memcat_sweep_result res;
    if (!memcat_sweep_run(&cfg, &env->cache, &res, err, sizeof(err))) {
        runtime_die("%s", err);
    }
    if (out->table) {
        memcat_print_sweep_table(stdout, &res, env, opts->units);
    }
    if (out->json_file != NULL) {
        memcat_write_sweep_json(out->json_file, &res, env);
    }
    if (out->csv_file != NULL) {
        memcat_write_sweep_csv(out->csv_file, &res, env);
    }
    memcat_sweep_result_free(&res);
}

static void run_scale_command(const cli_options *opts, cli_options *mutable_opts,
                              const memcat_env *env, cli_outputs *out)
{
    if (opts->factor_set || opts->min_set || opts->max_set || opts->bw_drop_set ||
        opts->lat_jump_set || has_latency_only_options(opts) || opts->min_sample_bytes_set ||
        opts->min_sample_accesses_set || opts->sample_time_set) {
        usage_die("sweep and latency options (--min/--max/--factor/--stride/--passes/--seed/"
                  "--min-sample-*/--sample-time) are not valid for 'scale'");
    }
    memcat_bench_mode mode = MEMCAT_BENCH_READ;
    if (opts->mode_set && !memcat_bench_mode_parse(opts->mode_text, &mode)) {
        usage_die("invalid value for --mode: '%s' (scale supports read, write or copy; latency "
                  "is single-threaded)",
                  opts->mode_text);
    }
    warn_affinity_if_unsupported(mutable_opts);
    check_qos_supported(opts);

    unsigned default_counts[3] = { 1, 2, 4 };
    unsigned *counts = opts->threads_set ? opts->threads : default_counts;
    size_t count = opts->threads_set ? opts->thread_count : 3;
    if (opts->threads_set) {
        count = sort_unique_unsigned(counts, count);
    }
    if (count == 0) {
        usage_die("scale requires at least one thread count");
    }
    for (size_t i = 0; i < count; i++) {
        warn_oversubscription(counts[i], env);
    }

    memcat_scale_config cfg;
    memcat_scale_config_init(&cfg);
    cfg.mode = mode;
    cfg.run_mode = opts->duration_set ? MEMCAT_RUN_FIXED_DURATION : MEMCAT_RUN_FIXED_SIZE;
    cfg.size_bytes = opts->size_set ? opts->size : 64ULL * 1024ULL * 1024ULL;
    cfg.warmup = opts->warmup_set ? opts->warmup : 1;
    cfg.repeats = opts->repeats_set ? opts->repeats : 1;
    cfg.warmup_time_ns = opts->warmup_time_set ? seconds_to_ns(opts->warmup_time_seconds) : 0;
    cfg.duration_seconds = opts->duration_set ? opts->duration_seconds : 1.0;
    cfg.alignment = opts->align_set ? opts->align : default_alignment(env);
    cfg.inner_iterations = 1;
    cfg.placement = opts->shared_buffer ? MEMCAT_BUFFERS_SHARED : MEMCAT_BUFFERS_SEPARATE;
    cfg.kernel = opts->kernel;
    cfg.qos = opts->qos;
    cfg.affinity_cpus = mutable_opts->affinity;
    cfg.affinity_cpu_count = mutable_opts->affinity_count;
    cfg.write_seed = MEMCAT_DEFAULT_WRITE_SEED;
    cfg.thread_counts = counts;
    cfg.thread_count_count = count;

    char err[256] = "";
    if (!memcat_scale_validate(&cfg, err, sizeof(err))) {
        usage_die("%s", err);
    }
    warn_memory_pressure(bench_allocation_bytes(mode, cfg.placement, cfg.size_bytes,
                                                 counts[count - 1]),
                         env);

    memcat_scale_result res;
    if (!memcat_scale_run(&cfg, &res, err, sizeof(err))) {
        runtime_die("%s", err);
    }
    {
        uint64_t shortest = UINT64_MAX;
        for (size_t i = 0; i < res.run_count; i++) {
            const uint64_t t = bench_shortest_sample_ns(&res.runs[i].bench);
            shortest = t < shortest ? t : shortest;
        }
        warn_short_samples(shortest, env);
    }
    if (out->table) {
        memcat_print_scale_table(stdout, &res, env, opts->units);
    }
    if (out->json_file != NULL) {
        memcat_write_scale_json(out->json_file, &res, env);
    }
    if (out->csv_file != NULL) {
        memcat_write_scale_csv(out->csv_file, &res, env);
    }
    memcat_scale_result_free(&res);
}

static void run_compare_command(const cli_options *opts, cli_options *mutable_opts,
                                const memcat_env *env, cli_outputs *out)
{
    if (opts->kernel_set) {
        usage_die("'compare' measures every available kernel; --kernel is not applicable");
    }
    if (opts->factor_set || opts->min_set || opts->max_set || opts->bw_drop_set ||
        opts->lat_jump_set || has_latency_only_options(opts) || opts->min_sample_bytes_set ||
        opts->min_sample_accesses_set || opts->sample_time_set) {
        usage_die("sweep and latency options (--min/--max/--factor/--stride/--passes/--seed/"
                  "--min-sample-*/--sample-time) are not valid for 'compare'");
    }
    if (opts->threads_set && opts->thread_count != 1) {
        usage_die("'compare' takes a single --threads value");
    }
    memcat_bench_mode mode = MEMCAT_BENCH_READ;
    if (opts->mode_set && !memcat_bench_mode_parse(opts->mode_text, &mode)) {
        usage_die("invalid value for --mode: '%s' (compare supports read, write or copy)",
                  opts->mode_text);
    }
    warn_affinity_if_unsupported(mutable_opts);
    check_qos_supported(opts);

    memcat_bench_config base;
    memcat_bench_config_init(&base);
    base.mode = mode;
    base.size_bytes = opts->size_set ? opts->size : 64ULL * 1024ULL * 1024ULL;
    base.threads = opts->threads_set ? opts->threads[0] : 1;
    base.warmup = opts->warmup_set ? opts->warmup : 1;
    base.repeats = opts->repeats_set ? opts->repeats : 1;
    base.warmup_time_ns = opts->warmup_time_set ? seconds_to_ns(opts->warmup_time_seconds) : 0;
    base.min_sample_duration_ns = 0;
    base.run_mode = opts->duration_set ? MEMCAT_RUN_FIXED_DURATION : MEMCAT_RUN_FIXED_SIZE;
    base.duration_seconds = opts->duration_set ? opts->duration_seconds : 1.0;
    base.alignment = opts->align_set ? opts->align : default_alignment(env);
    base.placement = opts->shared_buffer ? MEMCAT_BUFFERS_SHARED : MEMCAT_BUFFERS_SEPARATE;
    base.inner_iterations = 1;
    base.kernel = MEMCAT_KERNEL_AUTO;
    base.qos = opts->qos;
    base.affinity_cpus = mutable_opts->affinity;
    base.affinity_cpu_count = mutable_opts->affinity_count;
    base.write_seed = MEMCAT_DEFAULT_WRITE_SEED;

    char err[256] = "";
    if (!memcat_bench_validate(&base, err, sizeof(err))) {
        usage_die("%s", err);
    }
    warn_oversubscription(base.threads, env);
    warn_memory_pressure(bench_allocation_bytes(base.mode, base.placement, base.size_bytes,
                                                 base.threads),
                         env);

    memcat_compare_result res;
    if (!memcat_compare_run(&base, &res, err, sizeof(err))) {
        runtime_die("%s", err);
    }
    {
        uint64_t shortest = UINT64_MAX;
        for (size_t i = 0; i < res.entry_count; i++) {
            if (res.entries[i].executed) {
                const uint64_t t = bench_shortest_sample_ns(&res.entries[i].bench);
                shortest = t < shortest ? t : shortest;
            }
        }
        warn_short_samples(shortest, env);
    }
    if (out->table) {
        memcat_print_compare_table(stdout, &res, env, opts->units);
    }
    if (out->json_file != NULL) {
        memcat_write_compare_json(out->json_file, &res, env);
    }
    if (out->csv_file != NULL) {
        memcat_write_compare_csv(out->csv_file, &res, env);
    }
    memcat_compare_result_free(&res);
}

static bool has_benchmark_options(const cli_options *opts)
{
    return opts->size_set || opts->threads_set || opts->duration_set || opts->repeats_set ||
           opts->warmup_set || opts->kernel_set || opts->align_set || opts->stride_set ||
           opts->passes_set || opts->seed_set || opts->factor_set || opts->min_set ||
           opts->max_set || opts->mode_set || opts->units_set || opts->qos_set ||
           opts->affinity_set || opts->shared_buffer || opts->bw_drop_set || opts->lat_jump_set ||
           opts->warmup_time_set || opts->min_sample_bytes_set ||
           opts->min_sample_accesses_set || opts->sample_time_set;
}

static bool is_known_command(const char *cmd)
{
    return strcmp(cmd, "read") == 0 || strcmp(cmd, "write") == 0 || strcmp(cmd, "copy") == 0 ||
           strcmp(cmd, "latency") == 0 || strcmp(cmd, "sweep") == 0 ||
           strcmp(cmd, "scale") == 0 || strcmp(cmd, "compare") == 0 ||
           strcmp(cmd, "info") == 0;
}

static int cli_main(int argc, char **argv)
{
    if (argc < 2) {
        print_help(stderr, NULL);
        return 2;
    }
    const char *cmd = argv[1];
    if (strcmp(cmd, "--help") == 0 || strcmp(cmd, "-h") == 0) {
        print_help(stdout, NULL);
        return 0;
    }
    if (strcmp(cmd, "--version") == 0 || strcmp(cmd, "version") == 0) {
        printf("%s %s\n", MEMCAT_NAME, MEMCAT_VERSION_STRING);
        return 0;
    }
    if (strcmp(cmd, "help") == 0) {
        const char *topic = argc >= 3 ? argv[2] : NULL;
        if (topic != NULL && !is_known_command(topic)) {
            fprintf(stderr, "memcat: error: unknown command '%s'\n", topic);
            fputs("Try 'memcat --help' for the list of commands.\n", stderr);
            return 2;
        }
        if (argc > 3) {
            usage_die("'help' takes at most one command name");
        }
        print_help(stdout, topic);
        return 0;
    }
    if (!is_known_command(cmd)) {
        fprintf(stderr, "memcat: error: unknown command '%s'\n", cmd);
        fputs("Try 'memcat --help' for the list of commands.\n", stderr);
        return 2;
    }

    cli_options opts;
    bool want_help = false;
    parse_options(cmd, argc, argv, &opts, &want_help);
    if (want_help) {
        print_help(stdout, cmd);
        options_free(&opts);
        return 0;
    }

    memcat_env env;
    memcat_env_collect(&env);

    if (strcmp(cmd, "info") == 0) {
        if (has_benchmark_options(&opts)) {
            usage_die("benchmark options are not valid for 'info'");
        }
        if (opts.csv_path != NULL) {
            usage_die("CSV export is not applicable to 'info'");
        }
        cli_outputs out;
        open_outputs(&opts, &out);
        if (out.table) {
            memcat_print_info_table(stdout, &env);
        }
        if (out.json_file != NULL) {
            memcat_write_info_json(out.json_file, &env);
        }
        close_outputs(&out);
        options_free(&opts);
        return 0;
    }

    cli_outputs out;
    open_outputs(&opts, &out);

    if (strcmp(cmd, "read") == 0) {
        run_bench_command(cmd, MEMCAT_BENCH_READ, &opts, &opts, &env, &out);
    } else if (strcmp(cmd, "write") == 0) {
        run_bench_command(cmd, MEMCAT_BENCH_WRITE, &opts, &opts, &env, &out);
    } else if (strcmp(cmd, "copy") == 0) {
        run_bench_command(cmd, MEMCAT_BENCH_COPY, &opts, &opts, &env, &out);
    } else if (strcmp(cmd, "latency") == 0) {
        run_latency_command(&opts, &opts, &env, &out);
    } else if (strcmp(cmd, "sweep") == 0) {
        run_sweep_command(&opts, &opts, &env, &out);
    } else if (strcmp(cmd, "scale") == 0) {
        run_scale_command(&opts, &opts, &env, &out);
    } else if (strcmp(cmd, "compare") == 0) {
        run_compare_command(&opts, &opts, &env, &out);
    }

    close_outputs(&out);
    options_free(&opts);
    return 0;
}

int memcat_cli_main(int argc, char **argv)
{
    const int rc = cli_main(argc, argv);
    /* Tables, help and info go to stdout; a failed write (full disk, closed
     * pipe, /dev/full) must not be reported as success. */
    if (fflush(stdout) != 0 || ferror(stdout)) {
        fprintf(stderr, "memcat: error: failed while writing to standard output: %s\n",
                strerror(errno));
        return rc != 0 ? rc : 1;
    }
    return rc;
}
