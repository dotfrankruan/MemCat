#include "memcat/feature.h"
#include "memcat/output.h"
#include "memcat/util.h"
#include "memcat/version.h"

#include <inttypes.h>
#include <math.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

/* ========================================================================= */
/* Low-level formatting helpers                                              */
/* ========================================================================= */

static void json_indent(FILE *f, int depth)
{
    for (int i = 0; i < depth; i++) {
        fputs("  ", f);
    }
}

static void json_double(FILE *f, double value)
{
    if (!isfinite(value)) {
        fputs("null", f);
    } else {
        fprintf(f, "%.12g", value);
    }
}

static void json_string(FILE *f, const char *text)
{
    fputc('"', f);
    if (text != NULL) {
        for (const unsigned char *p = (const unsigned char *)text; *p != '\0'; p++) {
            switch (*p) {
            case '"': fputs("\\\"", f); break;
            case '\\': fputs("\\\\", f); break;
            case '\b': fputs("\\b", f); break;
            case '\f': fputs("\\f", f); break;
            case '\n': fputs("\\n", f); break;
            case '\r': fputs("\\r", f); break;
            case '\t': fputs("\\t", f); break;
            default:
                if (*p < 0x20) {
                    fprintf(f, "\\u%04x", (unsigned)*p);
                } else {
                    fputc((int)*p, f);
                }
                break;
            }
        }
    }
    fputc('"', f);
}

static void json_kv_string(FILE *f, int depth, const char *key, const char *value, bool comma)
{
    json_indent(f, depth);
    json_string(f, key);
    fputs(": ", f);
    json_string(f, value);
    fputs(comma ? ",\n" : "\n", f);
}

static void json_kv_u64(FILE *f, int depth, const char *key, uint64_t value, bool comma)
{
    json_indent(f, depth);
    json_string(f, key);
    fprintf(f, ": %" PRIu64 "%s\n", value, comma ? "," : "");
}

static void json_kv_u64_or_null(FILE *f, int depth, const char *key, uint64_t value,
                                bool comma)
{
    json_indent(f, depth);
    json_string(f, key);
    if (value == 0) {
        fprintf(f, ": null%s\n", comma ? "," : "");
    } else {
        fprintf(f, ": %" PRIu64 "%s\n", value, comma ? "," : "");
    }
}

static void json_kv_double(FILE *f, int depth, const char *key, double value, bool comma)
{
    json_indent(f, depth);
    json_string(f, key);
    fputs(": ", f);
    json_double(f, value);
    fputs(comma ? ",\n" : "\n", f);
}

static void json_kv_bool(FILE *f, int depth, const char *key, bool value, bool comma)
{
    json_indent(f, depth);
    json_string(f, key);
    fprintf(f, ": %s%s\n", value ? "true" : "false", comma ? "," : "");
}

static void json_write_stats(FILE *f, const memcat_stats *s)
{
    fputs("{ \"median\": ", f);
    json_double(f, s->median);
    fputs(", \"min\": ", f);
    json_double(f, s->min);
    fputs(", \"max\": ", f);
    json_double(f, s->max);
    fputs(", \"mean\": ", f);
    json_double(f, s->mean);
    fputs(", \"stddev\": ", f);
    json_double(f, s->stddev);
    fprintf(f, ", \"count\": %llu }", (unsigned long long)s->count);
}

static void json_kv_stats(FILE *f, int depth, const char *key, const memcat_stats *s,
                          bool comma)
{
    json_indent(f, depth);
    json_string(f, key);
    fputs(": ", f);
    json_write_stats(f, s);
    fputs(comma ? ",\n" : "\n", f);
}

static void json_kv_string_or_null(FILE *f, int depth, const char *key, const char *value,
                                   bool comma)
{
    json_indent(f, depth);
    json_string(f, key);
    fputs(": ", f);
    if (value != NULL && value[0] != '\0') {
        json_string(f, value);
    } else {
        fputs("null", f);
    }
    fputs(comma ? ",\n" : "\n", f);
}

static void write_timestamp_utc(FILE *f)
{
    time_t now = time(NULL);
    struct tm tm;
#if defined(_WIN32)
    if (gmtime_s(&tm, &now) != 0) {
        fputs("unknown", f);
        return;
    }
#else
    if (gmtime_r(&now, &tm) == NULL) {
        fputs("unknown", f);
        return;
    }
#endif
    char buf[32];
    if (strftime(buf, sizeof(buf), "%Y-%m-%dT%H:%M:%SZ", &tm) == 0) {
        fputs("unknown", f);
        return;
    }
    fputs(buf, f);
}

static void csv_field(FILE *f, const char *text)
{
    if (text == NULL) {
        return;
    }
    bool needs_quotes = strpbrk(text, ",\"\r\n") != NULL;
    if (!needs_quotes) {
        fputs(text, f);
        return;
    }
    fputc('"', f);
    for (const char *p = text; *p != '\0'; p++) {
        if (*p == '"') {
            fputc('"', f);
        }
        fputc(*p, f);
    }
    fputc('"', f);
}

static void csv_meta(FILE *f, const char *command, const memcat_env *env)
{
    fputs(MEMCAT_VERSION_STRING, f);
    fputc(',', f);
    csv_field(f, command);
    fputc(',', f);
    csv_field(f, env->arch);
    fputc(',', f);
    csv_field(f, env->os);
    fputc(',', f);
    csv_field(f, env->cpu_model);
    fputc(',', f);
    csv_field(f, env->compiler);
    fputc(',', f);
}

static const char *qos_note(bool applied, memcat_qos_t qos)
{
    if (qos == MEMCAT_QOS_DEFAULT) {
        return "system default (no explicit QoS override)";
    }
#if defined(__APPLE__)
    return applied
               ? "applied per worker via pthread_set_qos_class_self_np; QoS biases P/E-core "
                 "scheduling but is not a hard affinity guarantee"
               : "QoS class requested but not applied";
#else
    (void)applied;
    return "QoS classes are only supported on macOS";
#endif
}

static const char *affinity_note(bool requested, bool applied)
{
#if defined(__APPLE__)
    (void)requested;
    (void)applied;
    return "strict CPU affinity is not supported on macOS (no CPU pinning API); workers are "
           "not pinned to cores; use --qos to influence P/E-core scheduling";
#elif defined(__linux__)
    return (requested && applied)
               ? "sched_setaffinity per worker; worker i is pinned to cpus[i % cpu_count]"
               : "not requested; workers are not pinned to CPUs";
#else
    (void)requested;
    (void)applied;
    return "CPU affinity is not supported on this platform";
#endif
}

static void print_rule(FILE *f, int width)
{
    for (int i = 0; i < width; i++) {
        fputc('-', f);
    }
    fputc('\n', f);
}

static void print_units_note(FILE *f)
{
    fputs("  GB/s = 10^9 bytes/s (decimal); GiB/s = 2^30 bytes/s (binary); 1 GiB/s = 1.073741824 GB/s.\n", f);
    fputs("  Latency is reported in nanoseconds (ns).\n", f);
}

static double primary_value(double gbps, memcat_units_t units)
{
    return units == MEMCAT_UNITS_GIB ? memcat_gbps_to_gibps(gbps) : gbps;
}

static const char *primary_unit(memcat_units_t units)
{
    return units == MEMCAT_UNITS_GIB ? "GiB/s" : "GB/s";
}

/* ========================================================================= */
/* Environment                                                               */
/* ========================================================================= */

static void json_write_backends(FILE *f, int depth, bool trailing_comma)
{
    const size_t count = memcat_kernel_status_count();
    json_indent(f, depth);
    fputs("\"backends\": [\n", f);
    for (size_t i = 0; i < count; i++) {
        memcat_kernel_status st;
        memcat_kernel_status_get(i, &st);
        const int d = depth + 2;
        json_indent(f, depth + 1);
        fputs("{\n", f);
        json_kv_string(f, d, "name", st.name, true);
        json_kv_string(f, d, "arch", st.arch, true);
        json_kv_string(f, d, "isa", st.isa, true);
        json_kv_string(f, d, "description", st.description, true);
        json_kv_bool(f, d, "compiled", st.compiled, true);
        json_kv_bool(f, d, "runtime_supported", st.runtime_supported, true);
        json_kv_bool(f, d, "available", st.available, true);
        json_kv_u64_or_null(f, d, "vector_length_bytes",
                            st.available ? st.vector_length_bytes : 0, true);
        json_kv_string_or_null(f, d, "reason", st.reason[0] != '\0' ? st.reason : NULL, false);
        json_indent(f, depth + 1);
        fputs(i + 1 < count ? "},\n" : "}\n", f);
    }
    json_indent(f, depth);
    fputs(trailing_comma ? "],\n" : "]\n", f);
}

static void json_write_environment(FILE *f, const memcat_env *env, int depth,
                                   bool trailing_comma)
{
    const int d = depth + 1;
    char summary[512];
    memcat_describe_cache(&env->cache, summary, sizeof(summary));

    json_indent(f, depth);
    fputs("\"environment\": {\n", f);
    json_kv_string(f, d, "arch", env->arch, true);
    json_kv_string(f, d, "os", env->os, true);
    json_kv_string(f, d, "kernel_release", env->kernel_release, true);
    json_kv_string(f, d, "cpu_model", env->cpu_model, true);

    json_indent(f, d);
    fputs("\"cores\": {\n", f);
    json_kv_u64(f, d + 1, "logical", env->cores_logical, true);
    json_kv_u64_or_null(f, d + 1, "physical", env->cores_physical, true);
    json_kv_u64_or_null(f, d + 1, "performance", env->perf_cores, true);
    json_kv_u64_or_null(f, d + 1, "efficiency", env->eff_cores, false);
    json_indent(f, d);
    fputs("},\n", f);

    json_kv_u64(f, d, "page_size_bytes", env->page_size, true);
    json_kv_u64(f, d, "total_memory_bytes", env->total_memory_bytes, true);

    json_indent(f, d);
    fputs("\"cache\": {\n", f);
    json_kv_bool(f, d + 1, "reported_by_os",
                 env->cache.generic_available || env->cache.cluster_available, true);
    json_kv_u64(f, d + 1, "line_size_bytes", env->cache.line_size_bytes, true);
    json_indent(f, d + 1);
    fputs("\"generic\": {\n", f);
    json_kv_u64_or_null(f, d + 2, "l1d_bytes", env->cache.l1d_bytes, true);
    json_kv_u64_or_null(f, d + 2, "l1i_bytes", env->cache.l1i_bytes, true);
    json_kv_u64_or_null(f, d + 2, "l2_bytes", env->cache.l2_bytes, true);
    json_kv_u64_or_null(f, d + 2, "l3_bytes", env->cache.l3_bytes, false);
    json_indent(f, d + 1);
    fputs("},\n", f);

    json_indent(f, d + 1);
    fputs("\"clusters\": {\n", f);
    json_kv_bool(f, d + 2, "available", env->cache.cluster_available, true);
    json_indent(f, d + 2);
    fputs("\"performance\": {\n", f);
    json_kv_string(f, d + 3, "name", env->cache.perf_name, true);
    json_kv_u64(f, d + 3, "cores", env->cache.perf_cores, true);
    json_kv_u64_or_null(f, d + 3, "l1d_bytes", env->cache.perf_l1d_bytes, true);
    json_kv_u64_or_null(f, d + 3, "l1i_bytes", env->cache.perf_l1i_bytes, true);
    json_kv_u64_or_null(f, d + 3, "l2_bytes", env->cache.perf_l2_bytes, false);
    json_indent(f, d + 2);
    fputs("},\n", f);
    json_indent(f, d + 2);
    fputs("\"efficiency\": {\n", f);
    json_kv_string(f, d + 3, "name", env->cache.eff_name, true);
    json_kv_u64(f, d + 3, "cores", env->cache.eff_cores, true);
    json_kv_u64_or_null(f, d + 3, "l1d_bytes", env->cache.eff_l1d_bytes, true);
    json_kv_u64_or_null(f, d + 3, "l1i_bytes", env->cache.eff_l1i_bytes, true);
    json_kv_u64_or_null(f, d + 3, "l2_bytes", env->cache.eff_l2_bytes, false);
    json_indent(f, d + 2);
    fputs("}\n", f);
    json_indent(f, d + 1);
    fputs("},\n", f);
    json_kv_string(f, d + 1, "summary", summary, false);
    json_indent(f, d);
    fputs("},\n", f);

    json_kv_string(f, d, "compiler", env->compiler, true);
    json_kv_string(f, d, "build_type", env->build_type, true);
    json_kv_bool(f, d, "neon_available", env->neon_available, true);
    json_kv_bool(f, d, "asm_backend_built", env->asm_backend_built, true);
    json_kv_string(f, d, "timer", env->timer_name, true);
    json_kv_u64_or_null(f, d, "timer_resolution_ns", env->timer_resolution_ns, true);
    json_kv_string(f, d, "default_backend", memcat_kernel_default_name(), true);
    json_write_backends(f, d, false);
    json_indent(f, depth);
    fputs(trailing_comma ? "},\n" : "}\n", f);
}

static void print_environment(FILE *f, const memcat_env *env)
{
    char human[64];
    char cache_desc[512];
    memcat_describe_cache(&env->cache, cache_desc, sizeof(cache_desc));

    fputs("Environment\n", f);
    fprintf(f, "  CPU:                  %s\n", env->cpu_model);
    {
        char compiled[192];
        compiled[0] = '\0';
        size_t used = 0;
        const size_t status_count = memcat_kernel_status_count();
        for (size_t i = 0; i < status_count; i++) {
            memcat_kernel_status st;
            memcat_kernel_status_get(i, &st);
            if (!st.compiled) {
                continue;
            }
            int written = snprintf(compiled + used, sizeof(compiled) - used, "%s%s",
                                   used > 0 ? ", " : "", st.name);
            if (written > 0) {
                used += (size_t)written;
                if (used >= sizeof(compiled)) {
                    used = sizeof(compiled) - 1;
                }
            }
        }
        fprintf(f, "  Architecture:         %s; compiled backends: %s; auto selects: %s\n",
                env->arch, compiled[0] != '\0' ? compiled : "none",
                memcat_kernel_default_name());
    }
    if (env->perf_cores > 0 || env->eff_cores > 0) {
        fprintf(f,
                "  Cores:                %u logical, %u physical (%u performance + %u efficiency)\n",
                env->cores_logical, env->cores_physical, env->perf_cores, env->eff_cores);
    } else if (env->cores_physical > 0) {
        fprintf(f, "  Cores:                %u logical, %u physical\n", env->cores_logical,
                env->cores_physical);
    } else {
        fprintf(f, "  Cores:                %u logical (physical count not reported by OS)\n",
                env->cores_logical);
    }
    fprintf(f, "  OS:                   %s\n", env->os);
    memcat_format_bytes_exact(env->page_size, human, sizeof(human));
    fprintf(f, "  Page size:            %s\n", human);
    if (env->total_memory_bytes > 0) {
        memcat_format_bytes_exact(env->total_memory_bytes, human, sizeof(human));
        fprintf(f, "  Memory (OS-reported): %s\n", human);
    }
    fprintf(f, "  Cache (OS-reported):  %s\n", cache_desc);
    if (env->cache.cluster_available) {
        fputs("  Cache note:           on Apple Silicon, L2 is shared per cluster; OS values are\n"
              "                        informational and are not assumed to be per-core capacities.\n",
              f);
    }
    fprintf(f, "  Compiler:             %s\n", env->compiler);
    fprintf(f, "  Build:                %s\n", env->build_type);
    if (env->timer_resolution_ns > 0) {
        fprintf(f, "  Timer:                %s (monotonic, nanoseconds, resolution %" PRIu64
                   " ns)\n",
                env->timer_name, env->timer_resolution_ns);
    } else {
        fprintf(f, "  Timer:                %s (monotonic, nanoseconds, resolution unknown)\n",
                env->timer_name);
    }
}

/* ========================================================================= */
/* Info command                                                              */
/* ========================================================================= */

static void print_backend_table(FILE *f)
{
    fputs("Backend availability (compiled = built into this binary; runtime = CPU+OS support)\n", f);
    print_rule(f, 124);
    fprintf(f, "  %-10s %-9s %-19s %-8s %-8s %-9s %-7s %s\n", "Backend", "Arch", "ISA",
            "Compiled", "Runtime", "Available", "VLEN(B)", "Notes");
    print_rule(f, 124);
    const size_t count = memcat_kernel_status_count();
    for (size_t i = 0; i < count; i++) {
        memcat_kernel_status st;
        memcat_kernel_status_get(i, &st);
        char vlen[24] = "-";
        if (st.available && st.vector_length_bytes > 0) {
            snprintf(vlen, sizeof(vlen), "%llu", (unsigned long long)st.vector_length_bytes);
        }
        fprintf(f, "  %-10s %-9s %-19s %-8s %-8s %-9s %-7s %s\n", st.name, st.arch, st.isa,
                st.compiled ? "yes" : "no", st.runtime_supported ? "yes" : "no",
                st.available ? "yes" : "no", vlen,
                st.available ? st.description : st.reason);
    }
    print_rule(f, 124);
    fprintf(f, "  Default backend selected by --kernel auto: %s\n", memcat_kernel_default_name());
}

void memcat_print_info_table(FILE *f, const memcat_env *env)
{
    fprintf(f, "%s %s - environment information\n\n", MEMCAT_NAME, MEMCAT_VERSION_STRING);
    print_environment(f, env);
    fputc('\n', f);
    print_backend_table(f);
    fputs("\nNotes\n", f);
    fputs("  - This command runs no benchmarks; it reports build and OS information only.\n", f);
    fputs("  - Cache capacities are OS-reported values and may describe shared clusters,\n"
          "    per-core caches, or be absent. They are not measured by MemCat.\n", f);
    fputs("  - Cache line size is used as the default pointer-chasing stride.\n", f);
    fputs("  - Runtime-supported backends are detected via CPUID/XGETBV (x86-64), auxiliary\n"
          "    vectors/sysctl (ARM/RISC-V/POWER) and OS state; unsupported backends are never\n"
          "    executed. Explicit --kernel requests for unavailable backends are rejected.\n", f);
    fputs("  - auto never assumes the widest SIMD backend is fastest; use 'memcat compare'.\n", f);
}

void memcat_write_info_json(FILE *f, const memcat_env *env)
{
    fputs("{\n", f);
    fprintf(f, "  \"schema\": \"%s\",\n", MEMCAT_SCHEMA);
    fprintf(f, "  \"tool\": { \"name\": \"%s\", \"version\": \"%s\" },\n", MEMCAT_NAME,
            MEMCAT_VERSION_STRING);
    fputs("  \"command\": \"info\",\n", f);
    fputs("  \"generated_at_utc\": \"", f);
    write_timestamp_utc(f);
    fputs("\",\n", f);
    json_write_environment(f, env, 1, true);
    fputs("  \"results\": {\n", f);
    json_kv_string(f, 2, "default_backend", memcat_kernel_default_name(), true);
    fputs("    \"notes\": [\n", f);
    fputs("      \"Cache information is OS-reported and is not measured by MemCat.\",\n", f);
    fputs("      \"Cache line size is used as the default pointer-chasing stride.\",\n", f);
    fputs("      \"Environment.backends lists compiled, runtime-supported and available backends.\"\n", f);
    fputs("    ]\n", f);
    fputs("  }\n", f);
    fputs("}\n", f);
}

/* ========================================================================= */
/* JSON: shared benchmark fragments                                          */
/* ========================================================================= */

#define MEMCAT_BYTES_BASIS_TEXT                                                      \
    "payload: effective application bandwidth; each payload byte read, written or " \
    "copied is counted once (copy is NOT doubled for read+write); physical DRAM "   \
    "traffic can differ"

static void json_write_units(FILE *f, int depth, bool trailing_comma)
{
    json_indent(f, depth);
    fputs("\"units\": {\n", f);
    json_kv_string(f, depth + 1, "bandwidth_decimal", "GB/s = 10^9 bytes/s", true);
    json_kv_string(f, depth + 1, "bandwidth_binary", "GiB/s = 2^30 bytes/s", true);
    json_kv_string(f, depth + 1, "latency", "ns", false);
    json_indent(f, depth);
    fputs(trailing_comma ? "},\n" : "}\n", f);
}

static void json_write_qos_affinity(FILE *f, int depth, memcat_qos_t qos, bool qos_applied,
                                    bool affinity_requested, bool affinity_applied,
                                    const int *cpus, size_t cpu_count)
{
    json_indent(f, depth);
    fputs("\"qos\": {\n", f);
    json_kv_string(f, depth + 1, "class", memcat_qos_name(qos), true);
    json_kv_bool(f, depth + 1, "applied", qos_applied, true);
    json_kv_string(f, depth + 1, "note", qos_note(qos_applied, qos), false);
    json_indent(f, depth);
    fputs("},\n", f);
    json_indent(f, depth);
    fputs("\"affinity\": {\n", f);
    json_kv_bool(f, depth + 1, "requested", affinity_requested, true);
    json_kv_bool(f, depth + 1, "applied", affinity_applied, true);
    json_indent(f, depth + 1);
    fputs("\"cpus\": [", f);
    if (affinity_requested) {
        for (size_t i = 0; i < cpu_count; i++) {
            fprintf(f, "%s%d", i == 0 ? "" : ", ", cpus[i]);
        }
    }
    fputs("],\n", f);
    json_kv_string(f, depth + 1, "note", affinity_note(affinity_requested, affinity_applied),
                   false);
    json_indent(f, depth);
    fputs("},\n", f);
}

static void json_write_bench_config(FILE *f, const memcat_bench_result *r,
                                    const memcat_env *env)
{
    (void)env;
    json_indent(f, 1);
    fputs("\"config\": {\n", f);
    json_kv_string(f, 2, "benchmark", memcat_bench_mode_name(r->mode), true);
    json_kv_string(f, 2, "run_mode", memcat_run_mode_name(r->run_mode), true);
    json_kv_string(f, 2, "kernel", r->kernel_name, true);
    json_kv_string(f, 2, "kernel_description", r->kernel_description, true);
    json_kv_u64(f, 2, "threads", r->threads, true);
    json_kv_u64(f, 2, "size_bytes_per_thread", r->size_bytes, true);
    json_kv_u64(f, 2, "inner_iterations", r->inner_iterations, true);
    json_kv_u64(f, 2, "bytes_per_worker_sample", r->bytes_per_worker_sample, true);
    json_kv_u64(f, 2, "allocated_bytes_total", r->allocated_bytes_total, true);
    json_indent(f, 2);
    fputs("\"buffer_placement\": ", f);
    if (r->placement == MEMCAT_BUFFERS_SHARED) {
        json_string(f, r->mode == MEMCAT_BENCH_COPY
                           ? "shared source buffer (private destination per worker)"
                           : "shared source buffer");
    } else {
        json_string(f, "separate buffer per worker");
    }
    fputs(",\n", f);
    json_kv_u64(f, 2, "alignment_bytes", r->alignment, true);
    json_kv_u64(f, 2, "warmup", r->warmup, true);
    json_kv_u64(f, 2, "repeats", r->repeats, true);
    json_kv_double(f, 2, "warmup_time_seconds",
                   (double)r->warmup_time_ns / (double)MEMCAT_NS_PER_SECOND, true);
    if (r->run_mode == MEMCAT_RUN_FIXED_SIZE) {
        json_kv_double(f, 2, "min_sample_duration_seconds",
                       (double)r->min_sample_duration_ns / (double)MEMCAT_NS_PER_SECOND, true);
    } else {
        json_indent(f, 2);
        fputs("\"min_sample_duration_seconds\": null,\n", f);
    }
    if (r->run_mode == MEMCAT_RUN_FIXED_DURATION) {
        json_kv_double(f, 2, "duration_seconds", r->duration_seconds, true);
        json_kv_u64(f, 2, "duration_ns", r->duration_ns, true);
    } else {
        json_indent(f, 2);
        fputs("\"duration_seconds\": null,\n", f);
    }
    json_indent(f, 2);
    fprintf(f, "\"write_seed\": \"0x%016" PRIx64 "\",\n", r->write_seed);
    json_write_qos_affinity(f, 2, r->qos, r->qos_applied, r->affinity_requested,
                            r->affinity_applied, r->affinity_cpus, r->affinity_cpu_count);
    json_write_units(f, 2, false);
    json_indent(f, 1);
    fputs("},\n", f);
}

static void json_write_elapsed_fields(FILE *f, int depth, const char *key,
                                      const memcat_thread_result *tr, bool comma)
{
    json_indent(f, depth);
    json_string(f, key);
    fputs(": { \"median\": ", f);
    json_double(f, tr->elapsed_ms_median);
    fputs(", \"mean\": ", f);
    json_double(f, tr->elapsed_ms_mean);
    fputs(", \"min\": ", f);
    json_double(f, tr->elapsed_ms_min);
    fputs(", \"max\": ", f);
    json_double(f, tr->elapsed_ms_max);
    fputs(", \"stddev\": ", f);
    json_double(f, tr->elapsed_ms_stddev);
    fputs(comma ? " },\n" : " }\n", f);
}

static void json_write_bench_aggregate(FILE *f, const memcat_bench_result *r, int depth,
                                       bool trailing_comma)
{
    json_indent(f, depth);
    fputs("\"aggregate\": {\n", f);
    json_kv_stats(f, depth + 1, "gbps", &r->aggregate_gbps, true);
    json_kv_stats(f, depth + 1, "gibps", &r->aggregate_gibps, true);
    json_kv_stats(f, depth + 1, "wall_elapsed_ms", &r->wall_elapsed_ms, true);
    json_indent(f, depth + 1);
    fputs("\"raw_values_gbps\": [", f);
    for (unsigned s = 0; s < r->repeats; s++) {
        if (s > 0) {
            fputs(", ", f);
        }
        json_double(f, r->samples[s].aggregate_gbps);
    }
    fputs("]\n", f);
    json_indent(f, depth);
    fputs(trailing_comma ? "},\n" : "}\n", f);
}

static void json_write_bench_per_thread(FILE *f, const memcat_bench_result *r, int depth,
                                        bool trailing_comma)
{
    json_indent(f, depth);
    fputs("\"per_thread\": [\n", f);
    for (unsigned i = 0; i < r->threads; i++) {
        const memcat_thread_result *tr = &r->per_thread[i];
        const int d = depth + 2;
        json_indent(f, depth + 1);
        fputs("{\n", f);
        json_kv_u64(f, d, "thread", tr->thread, true);
        if (tr->cpu >= 0) {
            json_kv_u64(f, d, "cpu", (uint64_t)tr->cpu, true);
        } else {
            json_indent(f, d);
            fputs("\"cpu\": null,\n", f);
        }
        json_kv_u64(f, d, "bytes_per_sample", tr->bytes_per_sample, true);
        json_write_elapsed_fields(f, d, "elapsed_ms", tr, true);
        json_kv_stats(f, d, "gbps", &tr->gbps, true);
        json_kv_stats(f, d, "gibps", &tr->gibps, false);
        json_indent(f, depth + 1);
        fputs(i + 1 < r->threads ? "},\n" : "}\n", f);
    }
    json_indent(f, depth);
    fputs(trailing_comma ? "],\n" : "]\n", f);
}

static void json_write_bench_samples(FILE *f, const memcat_bench_result *r, int depth,
                                     bool trailing_comma)
{
    json_indent(f, depth);
    fputs("\"samples\": [\n", f);
    for (unsigned s = 0; s < r->repeats; s++) {
        const memcat_sample *sm = &r->samples[s];
        const int d = depth + 2;
        json_indent(f, depth + 1);
        fputs("{\n", f);
        json_kv_u64(f, d, "repeat", s, true);
        json_kv_u64(f, d, "start_ns", sm->start_ns, true);
        json_kv_u64(f, d, "end_ns", sm->end_ns, true);
        json_kv_u64(f, d, "wall_elapsed_ns", sm->wall_elapsed_ns, true);
        json_kv_double(f, d, "wall_elapsed_ms", (double)sm->wall_elapsed_ns / 1e6, true);
        json_kv_u64(f, d, "total_bytes", sm->total_bytes, true);
        json_kv_double(f, d, "aggregate_gbps", sm->aggregate_gbps, true);
        json_kv_double(f, d, "aggregate_gibps", sm->aggregate_gibps, true);
        json_kv_double(f, d, "aggregate_bytes_per_sec", sm->aggregate_bytes_per_sec, true);
        json_indent(f, d);
        fputs("\"workers\": [\n", f);
        for (unsigned i = 0; i < r->threads; i++) {
            const memcat_worker_sample *ws = &sm->workers[i];
            double gbps = (double)ws->bytes / (double)(ws->elapsed_ns != 0 ? ws->elapsed_ns : 1);
            const int wd = d + 2;
            json_indent(f, d + 1);
            fputs("{\n", f);
            json_kv_u64(f, wd, "thread", i, true);
            json_kv_u64(f, wd, "elapsed_ns", ws->elapsed_ns, true);
            json_kv_double(f, wd, "elapsed_ms", (double)ws->elapsed_ns / 1e6, true);
            json_kv_u64(f, wd, "bytes", ws->bytes, true);
            json_kv_double(f, wd, "gbps", gbps, true);
            json_kv_double(f, wd, "gibps", memcat_gbps_to_gibps(gbps), false);
            json_indent(f, d + 1);
            fputs(i + 1 < r->threads ? "},\n" : "}\n", f);
        }
        json_indent(f, d);
        fputs("]\n", f);
        json_indent(f, depth + 1);
        fputs(s + 1 < r->repeats ? "},\n" : "}\n", f);
    }
    json_indent(f, depth);
    fputs(trailing_comma ? "],\n" : "]\n", f);
}

void memcat_write_bench_json(FILE *f, const memcat_bench_result *r, const memcat_env *env)
{
    fputs("{\n", f);
    fprintf(f, "  \"schema\": \"%s\",\n", MEMCAT_SCHEMA);
    fprintf(f, "  \"tool\": { \"name\": \"%s\", \"version\": \"%s\" },\n", MEMCAT_NAME,
            MEMCAT_VERSION_STRING);
    fprintf(f, "  \"command\": \"%s\",\n", memcat_bench_mode_name(r->mode));
    fputs("  \"generated_at_utc\": \"", f);
    write_timestamp_utc(f);
    fputs("\",\n", f);
    json_write_environment(f, env, 1, true);
    json_write_bench_config(f, r, env);
    fputs("  \"results\": {\n", f);
    json_kv_string(f, 2, "bytes_basis", MEMCAT_BYTES_BASIS_TEXT, true);
    json_kv_u64(f, 2, "bytes_per_worker_per_sample", r->bytes_per_worker_sample, true);
    json_kv_bool(f, 2, "bytes_per_worker_is_fixed",
                 r->run_mode == MEMCAT_RUN_FIXED_SIZE && r->min_sample_duration_ns == 0, true);
    json_kv_u64(f, 2, "allocated_bytes_total", r->allocated_bytes_total, true);
    json_write_bench_aggregate(f, r, 2, true);
    json_write_bench_per_thread(f, r, 2, true);
    json_write_bench_samples(f, r, 2, true);
    json_indent(f, 2);
    fprintf(f, "\"checksum\": \"0x%016" PRIx64 "\"\n", r->checksum);
    fputs("  }\n", f);
    fputs("}\n", f);
}

/* ========================================================================= */
/* Bench table / CSV                                                         */
/* ========================================================================= */

void memcat_print_bench_table(FILE *f, const memcat_bench_result *r, const memcat_env *env,
                              memcat_units_t units)
{
    char human[64];
    char a[256];

    fprintf(f, "%s %s - %s benchmark\n\n", MEMCAT_NAME, MEMCAT_VERSION_STRING,
            memcat_bench_mode_name(r->mode));
    fputs("Configuration\n", f);

    if (r->run_mode == MEMCAT_RUN_FIXED_DURATION) {
        snprintf(a, sizeof(a), "fixed duration (%.3f s per timed sample, %u sample%s)",
                 r->duration_seconds, r->repeats, r->repeats == 1 ? "" : "s");
    } else {
        snprintf(a, sizeof(a), "fixed transfer size (%u timed sample%s)", r->repeats,
                 r->repeats == 1 ? "" : "s");
    }
    fprintf(f, "  %-21s %s\n", "Run mode:", a);
    snprintf(a, sizeof(a), "%s - %s", r->kernel_name, r->kernel_description);
    fprintf(f, "  %-21s %s\n", "Kernel:", a);
    fprintf(f, "  %-21s %u\n", "Threads:", r->threads);
    memcat_format_bytes_exact(r->size_bytes, human, sizeof(human));
    fprintf(f, "  %-21s %s per thread\n", "Working set:", human);
    if (r->run_mode == MEMCAT_RUN_FIXED_SIZE) {
        memcat_format_bytes_exact(r->bytes_per_worker_sample, human, sizeof(human));
        if (r->min_sample_duration_ns > 0) {
            fprintf(f, "  %-21s nominal %s per worker per sample (extended samples vary)\n",
                    "Bytes transferred:", human);
        } else {
            fprintf(f, "  %-21s %s per worker per sample\n", "Bytes transferred:", human);
        }
    } else {
        fputs("  Bytes transferred:    variable per sample (workers run until the deadline)\n", f);
    }
    if (r->placement == MEMCAT_BUFFERS_SHARED) {
        memcat_format_bytes_exact(r->allocated_bytes_total, human, sizeof(human));
        if (r->mode == MEMCAT_BENCH_COPY) {
            fprintf(f, "  %-21s shared source + private destination per worker (%s)\n",
                    "Buffer placement:", human);
        } else {
            fprintf(f, "  %-21s shared source buffer (%s)\n", "Buffer placement:", human);
        }
    } else {
        memcat_format_bytes_exact(r->allocated_bytes_total, human, sizeof(human));
        fprintf(f, "  %-21s separate buffer per worker; total allocated %s\n",
                "Buffer placement:", human);
    }
    fprintf(f, "  %-21s %" PRIu64 " bytes\n", "Alignment:", r->alignment);
    if (r->run_mode == MEMCAT_RUN_FIXED_DURATION) {
        fprintf(f, "  %-21s %u pass%s per worker (untimed)\n", "Warm-up:", r->warmup,
                r->warmup == 1 ? "" : "es");
    } else {
        uint64_t warm_passes = (uint64_t)r->warmup * r->inner_iterations;
        if (r->inner_iterations == 1) {
            fprintf(f, "  %-21s %" PRIu64 " pass%s per worker (untimed)\n", "Warm-up:",
                    warm_passes, warm_passes == 1 ? "" : "es");
        } else {
            fprintf(f, "  %-21s %u sample%s x %" PRIu64 " inner passes = %" PRIu64
                       " pass%s per worker (untimed)\n",
                    "Warm-up:", r->warmup, r->warmup == 1 ? "" : "s", r->inner_iterations,
                    warm_passes, warm_passes == 1 ? "" : "es");
        }
    }
    if (r->warmup_time_ns > 0) {
        fprintf(f, "  %-21s at least %.3f s per worker (in addition to warm-up passes)\n",
                "Warm-up time:", (double)r->warmup_time_ns / 1e9);
    }
    if (r->run_mode == MEMCAT_RUN_FIXED_SIZE && r->min_sample_duration_ns > 0) {
        fprintf(f, "  %-21s each timed sample extended until >= %.3f ms (extra passes counted)\n",
                "Sample time floor:", (double)r->min_sample_duration_ns / 1e6);
    }
    if (r->mode == MEMCAT_BENCH_WRITE) {
        fprintf(f, "  %-21s 0x%016" PRIx64 " (repeating 16-byte {seed, ~seed} block per worker)\n",
                "Write pattern:", r->write_seed);
    }
    if (r->qos_applied) {
        snprintf(a, sizeof(a), "%s (applied per worker via pthread_set_qos_class_self_np)",
                 memcat_qos_name(r->qos));
    } else {
        snprintf(a, sizeof(a), "%s (system default; no override)", memcat_qos_name(r->qos));
    }
    fprintf(f, "  %-21s %s\n", "QoS:", a);
    fprintf(f, "  %-21s %s\n", "CPU affinity:", affinity_note(r->affinity_requested, r->affinity_applied));
    if (r->affinity_requested && r->affinity_applied && r->affinity_cpus != NULL) {
        fputs("                        requested CPU list:", f);
        for (size_t i = 0; i < r->affinity_cpu_count; i++) {
            fprintf(f, " %d", r->affinity_cpus[i]);
        }
        fputc('\n', f);
    }
    snprintf(a, sizeof(a), "%s primary in tables; GB/s and GiB/s both defined below",
             primary_unit(units));
    fprintf(f, "  %-21s %s\n", "Bandwidth units:", a);

    fputc('\n', f);
    print_environment(f, env);

    fputs("\nAggregate throughput (effective application bandwidth on payload bytes)\n", f);
    print_rule(f, 64);
    fprintf(f, "  %-16s %14s %14s\n", "Statistic", "GB/s", "GiB/s");
    print_rule(f, 64);
    fprintf(f, "  %-16s %14.2f %14.2f\n", "Median", r->aggregate_gbps.median,
            r->aggregate_gibps.median);
    fprintf(f, "  %-16s %14.2f %14.2f\n", "Mean", r->aggregate_gbps.mean,
            r->aggregate_gibps.mean);
    fprintf(f, "  %-16s %14.2f %14.2f\n", "Minimum", r->aggregate_gbps.min,
            r->aggregate_gibps.min);
    fprintf(f, "  %-16s %14.2f %14.2f\n", "Maximum", r->aggregate_gbps.max,
            r->aggregate_gibps.max);
    fprintf(f, "  %-16s %14.2f %14.2f\n", "Std deviation", r->aggregate_gbps.stddev,
            r->aggregate_gibps.stddev);
    fprintf(f, "  %-16s %14" PRIu64 "\n", "Samples", (uint64_t)r->aggregate_gbps.count);
    fprintf(f, "  %-16s %14.3f ms per timed sample (median wall time)\n", "Wall time",
            r->wall_elapsed_ms.median);
    fprintf(f, "  %-16s %14.3f ms per timed sample (mean wall time)\n", "Wall time (mean)",
            r->wall_elapsed_ms.mean);

    fputs("\nPer-thread performance (median and mean are reported separately)\n", f);
    print_rule(f, 124);
    fprintf(f, "  %6s  %-4s  %15s  %12s  %12s  %11s  %11s  %12s\n", "Thread", "CPU",
            "Bytes/sample", "Elapsed med", "Elapsed mean", "GB/s med", "GB/s mean", "GiB/s med");
    fprintf(f, "  %6s  %-4s  %15s  %12s  %12s  %11s  %11s  %12s\n", "", "", "(mean)",
            "(ms)", "(ms)", "", "", "");
    print_rule(f, 124);
    for (unsigned i = 0; i < r->threads; i++) {
        const memcat_thread_result *tr = &r->per_thread[i];
        char cpu[16];
        if (tr->cpu >= 0) {
            snprintf(cpu, sizeof(cpu), "%d", tr->cpu);
        } else {
            snprintf(cpu, sizeof(cpu), "-");
        }
        fprintf(f, "  %6u  %-4s  %15" PRIu64 "  %12.4f  %12.4f  %11.2f  %11.2f  %12.2f\n",
                tr->thread, cpu, tr->bytes_per_sample, tr->elapsed_ms_median, tr->elapsed_ms_mean,
                tr->gbps.median, tr->gbps.mean, tr->gibps.median);
    }

    fputs("\nPer-sample results (aggregate)\n", f);
    print_rule(f, 78);
    fprintf(f, "  %6s  %10s  %18s  %14s  %14s\n", "Sample", "Wall (ms)", "Total bytes", "GB/s",
            "GiB/s");
    print_rule(f, 78);
    for (unsigned s = 0; s < r->repeats; s++) {
        const memcat_sample *sm = &r->samples[s];
        fprintf(f, "  %6u  %10.4f  %18" PRIu64 "  %14.2f  %14.2f\n", s,
                (double)sm->wall_elapsed_ns / 1e6, sm->total_bytes, sm->aggregate_gbps,
                sm->aggregate_gibps);
    }

    fputs("\nNotes\n", f);
    print_units_note(f);
    fputs("  Reported bandwidth is effective application bandwidth on payload bytes, not\n"
          "  physical DRAM traffic. Copy counts each byte copied once (payload), while DRAM\n"
          "  sees both a read and a write (and possibly write-allocate/RFO traffic).\n", f);
    fputs("  Aggregate throughput = total payload bytes / wall time from the earliest worker\n"
          "  start to the last worker finishing (synchronized start); per-thread throughput\n"
          "  uses each worker's own elapsed time.\n", f);
    fputs("  Std deviation is the sample standard deviation (n - 1); it is 0 for one sample.\n", f);
    fputs("  Median and mean are computed over timed samples and labelled separately; per-thread\n"
          "  rows show the median of each worker's per-sample values and the mean of those samples.\n",
          f);
    if (r->run_mode == MEMCAT_RUN_FIXED_SIZE && r->min_sample_duration_ns > 0) {
        fputs("  Samples shorter than the configured --sample-time are extended with additional\n"
              "  kernel passes; actual bytes and elapsed time are counted per worker.\n", f);
    }
    if (r->warmup_time_ns > 0) {
        fputs("  Untimed warm-up continues until at least --warmup-time has elapsed.\n", f);
    }
    if (r->placement == MEMCAT_BUFFERS_SHARED) {
        fputs("  Shared-buffer mode makes workers contend for the same source lines; it is not\n"
              "  the default and does not represent private per-thread working sets.\n", f);
    }
}

void memcat_write_bench_csv(FILE *f, const memcat_bench_result *r, const memcat_env *env)
{
    fputs("tool_version,command,arch,os,cpu_model,compiler,placement,run_mode,kernel,bench_mode,"
          "threads,size_bytes_per_thread,inner_iterations,bytes_per_worker_sample,alignment_bytes,"
          "warmup,repeats,duration_seconds,repeat,thread,cpu,qos,qos_applied,affinity_applied,"
          "wall_elapsed_ns,aggregate_gbps,aggregate_gibps,aggregate_bytes_per_sec,total_bytes,"
          "thread_elapsed_ns,thread_bytes,thread_gbps,thread_gibps,checksum,"
          "warmup_time_seconds,min_sample_duration_seconds,thread_elapsed_ms_median,"
          "thread_elapsed_ms_mean,thread_gbps_median,thread_gbps_mean,thread_gibps_median,"
          "thread_gibps_mean\n",
          f);
    const char *placement =
        r->placement == MEMCAT_BUFFERS_SHARED ? "shared-source" : "separate";
    for (unsigned s = 0; s < r->repeats; s++) {
        const memcat_sample *sm = &r->samples[s];
        for (unsigned i = 0; i < r->threads; i++) {
            const memcat_worker_sample *ws = &sm->workers[i];
            double gbps = (double)ws->bytes / (double)(ws->elapsed_ns != 0 ? ws->elapsed_ns : 1);
            csv_meta(f, memcat_bench_mode_name(r->mode), env);
            fprintf(f, "%s,%s,%s,%s,%u,%" PRIu64 ",%" PRIu64 ",%" PRIu64 ",%" PRIu64 ",%u,%u,",
                    placement,
                    r->run_mode == MEMCAT_RUN_FIXED_DURATION ? "fixed-duration" : "fixed-size",
                    r->kernel_name, memcat_bench_mode_name(r->mode), r->threads, r->size_bytes,
                    r->inner_iterations, r->bytes_per_worker_sample, r->alignment, r->warmup,
                    r->repeats);
            if (r->run_mode == MEMCAT_RUN_FIXED_DURATION) {
                fprintf(f, "%.9g,", r->duration_seconds);
            } else {
                fputc(',', f);
            }
            fprintf(f, "%u,%u,", s, i);
            if (r->per_thread[i].cpu >= 0) {
                fprintf(f, "%d,", r->per_thread[i].cpu);
            } else {
                fputc(',', f);
            }
            const memcat_thread_result *tr = &r->per_thread[i];
            char min_dur[32] = "";
            if (r->run_mode == MEMCAT_RUN_FIXED_SIZE) {
                snprintf(min_dur, sizeof(min_dur), "%.9g",
                         (double)r->min_sample_duration_ns / 1e9);
            }
            fprintf(f, "%s,%d,%d,%" PRIu64 ",%.9g,%.9g,%.9g,%" PRIu64 ",%" PRIu64 ",%" PRIu64
                       ",%.9g,%.9g,0x%016" PRIx64 ",%.9g,%s,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g\n",
                    memcat_qos_name(r->qos), r->qos_applied ? 1 : 0,
                    r->affinity_applied ? 1 : 0, sm->wall_elapsed_ns, sm->aggregate_gbps,
                    sm->aggregate_gibps, sm->aggregate_bytes_per_sec, sm->total_bytes,
                    ws->elapsed_ns, ws->bytes, gbps, memcat_gbps_to_gibps(gbps), r->checksum,
                    (double)r->warmup_time_ns / 1e9, min_dur, tr->elapsed_ms_median,
                    tr->elapsed_ms_mean, tr->gbps.median, tr->gbps.mean, tr->gibps.median,
                    tr->gibps.mean);
        }
    }
}

/* ========================================================================= */
/* Latency: JSON / table / CSV                                               */
/* ========================================================================= */

void memcat_write_latency_json(FILE *f, const memcat_latency_result *r, const memcat_env *env)
{
    fputs("{\n", f);
    fprintf(f, "  \"schema\": \"%s\",\n", MEMCAT_SCHEMA);
    fprintf(f, "  \"tool\": { \"name\": \"%s\", \"version\": \"%s\" },\n", MEMCAT_NAME,
            MEMCAT_VERSION_STRING);
    fputs("  \"command\": \"latency\",\n", f);
    fputs("  \"generated_at_utc\": \"", f);
    write_timestamp_utc(f);
    fputs("\",\n", f);
    json_write_environment(f, env, 1, true);

    fputs("  \"config\": {\n", f);
    json_kv_string(f, 2, "benchmark", "latency", true);
    json_kv_string(f, 2, "access_pattern",
                   "single-cycle random permutation; dependency-chained pointer chase (8x "
                   "unrolled), no independent chains",
                   true);
    json_kv_string(f, 2, "run_mode", memcat_run_mode_name(r->run_mode), true);
    json_kv_string(f, 2, "kernel", "pointer-chase (scalar dependent loads)", true);
    json_kv_u64(f, 2, "threads", 1, true);
    json_kv_u64(f, 2, "size_bytes", r->size_bytes, true);
    json_kv_u64(f, 2, "effective_bytes", r->effective_bytes, true);
    json_kv_u64(f, 2, "stride_bytes", r->stride_bytes, true);
    json_kv_u64(f, 2, "nodes", r->nodes, true);
    json_indent(f, 2);
    fprintf(f, "\"seed\": \"0x%016" PRIx64 "\",\n", r->seed);
    json_kv_u64(f, 2, "passes", r->passes, true);
    json_kv_u64(f, 2, "warmup", r->warmup, true);
    json_kv_u64(f, 2, "warmup_passes", r->warmup_passes, true);
    json_kv_u64(f, 2, "repeats", r->repeats, true);
    if (r->run_mode == MEMCAT_RUN_FIXED_DURATION) {
        json_kv_double(f, 2, "duration_seconds", r->duration_seconds, true);
        json_kv_u64(f, 2, "duration_ns", r->duration_ns, true);
        json_indent(f, 2);
        fputs("\"accesses_per_sample\": null,\n", f);
    } else {
        json_indent(f, 2);
        fputs("\"duration_seconds\": null,\n", f);
        json_kv_u64(f, 2, "accesses_per_sample", r->accesses_per_sample, true);
    }
    json_kv_double(f, 2, "warmup_time_seconds",
                   (double)r->warmup_time_ns / (double)MEMCAT_NS_PER_SECOND, true);
    if (r->run_mode == MEMCAT_RUN_FIXED_SIZE) {
        json_kv_double(f, 2, "min_sample_duration_seconds",
                       (double)r->min_sample_duration_ns / (double)MEMCAT_NS_PER_SECOND, true);
    } else {
        json_indent(f, 2);
        fputs("\"min_sample_duration_seconds\": null,\n", f);
    }
    json_write_qos_affinity(f, 2, r->qos, r->qos_applied, r->affinity_requested,
                            r->affinity_applied, r->affinity_cpus, r->affinity_cpu_count);
    json_indent(f, 2);
    fputs("\"units\": { \"latency\": \"ns\", \"stride\": \"bytes\", \"bandwidth\": \"not "
          "applicable (single dependency chain)\" },\n", f);
    json_indent(f, 2);
    fputs("\"cpu\": ", f);
    if (r->cpu_actual >= 0) {
        fprintf(f, "%d\n", r->cpu_actual);
    } else {
        fputs("null\n", f);
    }
    fputs("  },\n", f);

    fputs("  \"results\": {\n", f);
    json_kv_stats(f, 2, "latency_ns", &r->latency_ns, true);
    json_kv_double(f, 2, "median_accesses_per_second", r->median_accesses_per_second, true);
    json_indent(f, 2);
    fprintf(f, "\"checksum\": \"0x%016" PRIx64 "\",\n", r->checksum);
    json_indent(f, 2);
    fputs("\"samples\": [\n", f);
    for (unsigned s = 0; s < r->repeats; s++) {
        const memcat_latency_sample *sm = &r->samples[s];
        json_indent(f, 3);
        fputs("{\n", f);
        json_kv_u64(f, 4, "repeat", s, true);
        json_kv_u64(f, 4, "accesses", sm->accesses, true);
        json_kv_u64(f, 4, "elapsed_ns", sm->elapsed_ns, true);
        json_kv_double(f, 4, "elapsed_ms", (double)sm->elapsed_ns / 1e6, true);
        json_kv_double(f, 4, "latency_ns", sm->latency_ns, false);
        json_indent(f, 3);
        fputs(s + 1 < r->repeats ? "},\n" : "}\n", f);
    }
    json_indent(f, 2);
    fputs("]\n", f);
    fputs("  }\n", f);
    fputs("}\n", f);
}

void memcat_print_latency_table(FILE *f, const memcat_latency_result *r, const memcat_env *env)
{
    char human[64];
    char a[128];

    fprintf(f, "%s %s - latency benchmark\n\n", MEMCAT_NAME, MEMCAT_VERSION_STRING);
    fputs("Configuration\n", f);
    if (r->run_mode == MEMCAT_RUN_FIXED_DURATION) {
        snprintf(a, sizeof(a), "fixed duration (%.3f s per timed sample, %u sample%s)",
                 r->duration_seconds, r->repeats, r->repeats == 1 ? "" : "s");
    } else {
        snprintf(a, sizeof(a), "fixed transfer size (%u timed sample%s)", r->repeats,
                 r->repeats == 1 ? "" : "s");
    }
    fprintf(f, "  %-21s %s\n", "Run mode:", a);
    fputs("  Access pattern:       single-cycle random permutation, dependency-chained pointer chase\n"
          "                        (8x unrolled; one serial load chain, no independent chains)\n", f);
    memcat_format_bytes_exact(r->size_bytes, human, sizeof(human));
    snprintf(a, sizeof(a), "%s requested", human);
    fprintf(f, "  %-21s %s\n", "Working set:", a);
    memcat_format_bytes_exact(r->effective_bytes, human, sizeof(human));
    snprintf(a, sizeof(a), "%s effective (%" PRIu64 " nodes x %" PRIu64 " B stride)", human,
             r->nodes, r->stride_bytes);
    fprintf(f, "  %-21s %s\n", "Chain:", a);
    fprintf(f, "  %-21s %" PRIu64 " bytes\n", "Node stride:", r->stride_bytes);
    fprintf(f, "  %-21s 0x%016" PRIx64 " (deterministic shuffle)\n", "Permutation seed:", r->seed);
    if (r->run_mode == MEMCAT_RUN_FIXED_SIZE) {
        fprintf(f, "  %-21s %" PRIu64 " pass%s = %" PRIu64 " dependent loads per sample\n",
                "Passes per sample:", r->passes, r->passes == 1 ? "" : "es",
                r->accesses_per_sample);
    } else {
        fprintf(f, "  %-21s variable (workers run until each timed deadline)\n",
                "Accesses per sample:");
    }
    fprintf(f, "  %-21s %" PRIu64 " untimed pass%s over the chain\n", "Warm-up:", r->warmup_passes,
            r->warmup_passes == 1 ? "" : "es");
    if (r->warmup_time_ns > 0) {
        fprintf(f, "  %-21s at least %.3f s (in addition to warm-up passes)\n", "Warm-up time:",
                (double)r->warmup_time_ns / 1e9);
    }
    if (r->run_mode == MEMCAT_RUN_FIXED_SIZE && r->min_sample_duration_ns > 0) {
        fprintf(f, "  %-21s each timed sample extended until >= %.3f ms (extra passes counted)\n",
                "Sample time floor:", (double)r->min_sample_duration_ns / 1e6);
    }
    fprintf(f, "  %-21s 1 (dedicated benchmark thread; latency is not a multithreaded metric)\n",
            "Threads:");
    if (r->qos_applied) {
        snprintf(a, sizeof(a), "%s (applied on the benchmark thread)", memcat_qos_name(r->qos));
    } else {
        snprintf(a, sizeof(a), "%s (system default; no override)", memcat_qos_name(r->qos));
    }
    fprintf(f, "  %-21s %s\n", "QoS:", a);
    fprintf(f, "  %-21s %s\n", "CPU affinity:", affinity_note(r->affinity_requested, r->affinity_applied));
    if (r->affinity_requested && r->affinity_applied && r->affinity_cpus != NULL) {
        fputs("                        requested CPU list:", f);
        for (size_t i = 0; i < r->affinity_cpu_count; i++) {
            fprintf(f, " %d", r->affinity_cpus[i]);
        }
        fprintf(f, " -> actual CPU %d\n", r->cpu_actual);
    }
    fputs("  Latency definition:   elapsed time / dependent loads (nanoseconds per load)\n", f);

    fputc('\n', f);
    print_environment(f, env);

    fputs("\nLatency summary (per dependent load)\n", f);
    print_rule(f, 52);
    fprintf(f, "  %-18s %16s\n", "Statistic", "Latency (ns)");
    print_rule(f, 52);
    fprintf(f, "  %-18s %16.2f\n", "Median", r->latency_ns.median);
    fprintf(f, "  %-18s %16.2f\n", "Mean", r->latency_ns.mean);
    fprintf(f, "  %-18s %16.2f\n", "Minimum", r->latency_ns.min);
    fprintf(f, "  %-18s %16.2f\n", "Maximum", r->latency_ns.max);
    fprintf(f, "  %-18s %16.2f\n", "Std deviation", r->latency_ns.stddev);
    fprintf(f, "  %-18s %16" PRIu64 "\n", "Samples", (uint64_t)r->latency_ns.count);
    fprintf(f, "  %-18s %16.3f M accesses/s (from median latency)\n", "Median rate",
            r->median_accesses_per_second / 1e6);

    fputs("\nPer-sample results\n", f);
    print_rule(f, 68);
    fprintf(f, "  %6s  %14s  %14s  %14s\n", "Sample", "Accesses", "Elapsed (ms)",
            "Latency (ns)");
    print_rule(f, 68);
    for (unsigned s = 0; s < r->repeats; s++) {
        const memcat_latency_sample *sm = &r->samples[s];
        fprintf(f, "  %6u  %14" PRIu64 "  %14.4f  %14.2f\n", s, sm->accesses,
                (double)sm->elapsed_ns / 1e6, sm->latency_ns);
    }

    fputs("\nNotes\n", f);
    fputs("  Latency is the average time of one dependent load in a single pointer-chase chain.\n"
          "  Loads are serialized by the address dependency, so this measures load-to-use\n"
          "  latency, not memory-level parallelism. Hardware prefetchers may still observe the\n"
          "  access stream; a random single-cycle permutation minimizes, but does not eliminate,\n"
          "  predictable patterns. Effective size is rounded down to whole stride slots.\n"
          "  Scheduling controls (QoS/affinity) are applied on a dedicated benchmark thread before\n"
          "  warm-up; thread creation and chain construction are outside the timed samples.\n", f);
}

void memcat_write_latency_csv(FILE *f, const memcat_latency_result *r, const memcat_env *env)
{
    fputs("tool_version,command,arch,os,cpu_model,compiler,run_mode,threads,size_bytes,"
          "effective_bytes,stride_bytes,nodes,seed,passes,warmup_passes,repeats,duration_seconds,"
          "repeat,accesses,elapsed_ns,latency_ns,checksum,cpu,qos,qos_applied,affinity_requested,"
          "affinity_applied,warmup_time_seconds,min_sample_duration_seconds\n",
          f);
    for (unsigned s = 0; s < r->repeats; s++) {
        const memcat_latency_sample *sm = &r->samples[s];
        csv_meta(f, "latency", env);
        fprintf(f, "%s,1,%" PRIu64 ",%" PRIu64 ",%" PRIu64 ",%" PRIu64 ",0x%016" PRIx64
                   ",%" PRIu64 ",%" PRIu64 ",%u,",
                r->run_mode == MEMCAT_RUN_FIXED_DURATION ? "fixed-duration" : "fixed-size",
                r->size_bytes, r->effective_bytes, r->stride_bytes, r->nodes, r->seed,
                r->passes, r->warmup_passes, r->repeats);
        if (r->run_mode == MEMCAT_RUN_FIXED_DURATION) {
            fprintf(f, "%.9g,", r->duration_seconds);
        } else {
            fputc(',', f);
        }
        fprintf(f, "%u,%" PRIu64 ",%" PRIu64 ",%.9g,0x%016" PRIx64 ",", s, sm->accesses,
                sm->elapsed_ns, sm->latency_ns, r->checksum);
        if (r->cpu_actual >= 0) {
            fprintf(f, "%d,", r->cpu_actual);
        } else {
            fputc(',', f);
        }
        char min_dur[32] = "";
        if (r->run_mode == MEMCAT_RUN_FIXED_SIZE) {
            snprintf(min_dur, sizeof(min_dur), "%.9g",
                     (double)r->min_sample_duration_ns / 1e9);
        }
        fprintf(f, "%s,%d,%d,%d,%.9g,%s\n", memcat_qos_name(r->qos), r->qos_applied ? 1 : 0,
                r->affinity_requested ? 1 : 0, r->affinity_applied ? 1 : 0,
                (double)r->warmup_time_ns / 1e9, min_dur);
    }
}

/* ========================================================================= */
/* Sweep: JSON / table / CSV                                                 */
/* ========================================================================= */

static memcat_stats stats_gbps_to_gibps(memcat_stats in)
{
    in.median = memcat_gbps_to_gibps(in.median);
    in.min = memcat_gbps_to_gibps(in.min);
    in.max = memcat_gbps_to_gibps(in.max);
    in.mean = memcat_gbps_to_gibps(in.mean);
    in.stddev = memcat_gbps_to_gibps(in.stddev);
    return in;
}

static void json_kv_stats_or_null(FILE *f, int depth, const char *key, const memcat_stats *s,
                                  bool present, bool comma)
{
    json_indent(f, depth);
    json_string(f, key);
    fputs(": ", f);
    if (present) {
        json_write_stats(f, s);
    } else {
        fputs("null", f);
    }
    fputs(comma ? ",\n" : "\n", f);
}

void memcat_write_sweep_json(FILE *f, const memcat_sweep_result *r, const memcat_env *env)
{
    const bool is_bw = r->metric == MEMCAT_SWEEP_BANDWIDTH;
    fputs("{\n", f);
    fprintf(f, "  \"schema\": \"%s\",\n", MEMCAT_SCHEMA);
    fprintf(f, "  \"tool\": { \"name\": \"%s\", \"version\": \"%s\" },\n", MEMCAT_NAME,
            MEMCAT_VERSION_STRING);
    fputs("  \"command\": \"sweep\",\n", f);
    fputs("  \"generated_at_utc\": \"", f);
    write_timestamp_utc(f);
    fputs("\",\n", f);
    json_write_environment(f, env, 1, true);

    fputs("  \"config\": {\n", f);
    json_kv_string(f, 2, "benchmark", "sweep", true);
    json_kv_string(f, 2, "metric", is_bw ? "bandwidth" : "latency", true);
    json_kv_string(f, 2, "mode", is_bw ? memcat_bench_mode_name(r->bench_mode) : "latency", true);
    json_kv_string(f, 2, "kernel", r->kernel_name, true);
    json_kv_u64(f, 2, "threads", r->threads, true);
    json_kv_u64(f, 2, "min_size_bytes", r->min_size, true);
    json_kv_u64(f, 2, "max_size_bytes", r->max_size, true);
    json_kv_double(f, 2, "step_factor", r->factor, true);
    json_kv_u64(f, 2, "warmup_samples_per_point", r->warmup, true);
    json_kv_u64(f, 2, "timed_samples_per_point", r->repeats, true);
    json_kv_double(f, 2, "warmup_time_seconds",
                   (double)r->warmup_time_ns / (double)MEMCAT_NS_PER_SECOND, true);
    json_kv_double(f, 2, "min_sample_duration_seconds",
                   (double)r->min_sample_duration_ns / (double)MEMCAT_NS_PER_SECOND, true);
    json_kv_u64(f, 2, "alignment_bytes", r->alignment, true);
    json_kv_string(f, 2, "buffer_placement",
                   r->placement == MEMCAT_BUFFERS_SHARED ? "shared source buffer"
                                                         : "separate per worker",
                   true);
    json_kv_string(f, 2, "run_mode",
                   "fixed-work samples with adaptive inner iterations/passes and a minimum "
                   "sample duration floor (extra work is counted)",
                   true);
    if (is_bw) {
        json_kv_u64(f, 2, "min_sample_bytes_per_worker", r->min_sample_bytes, true);
        json_kv_u64(f, 2, "min_sample_accesses", 0, true);
    } else {
        json_kv_u64(f, 2, "min_sample_bytes_per_worker", 0, true);
        json_kv_u64(f, 2, "min_sample_accesses", r->min_sample_accesses, true);
        json_kv_u64(f, 2, "stride_bytes", r->stride_bytes, true);
        json_kv_u64(f, 2, "passes_configured", r->passes_configured, true);
        json_indent(f, 2);
        fprintf(f, "\"seed\": \"0x%016" PRIx64 "\",\n", r->seed);
    }
    json_indent(f, 2);
    fputs("\"units\": {\n", f);
    json_kv_string(f, 3, "bandwidth_decimal", "GB/s = 10^9 bytes/s", true);
    json_kv_string(f, 3, "bandwidth_binary", "GiB/s = 2^30 bytes/s", true);
    json_kv_string(f, 3, "latency", "ns", true);
    json_kv_string(f, 3, "bytes_basis", MEMCAT_BYTES_BASIS_TEXT, false);
    json_indent(f, 2);
    fputs("},\n", f);
    json_kv_double(f, 2, "bandwidth_drop_threshold_pct", r->bandwidth_drop_threshold_pct, true);
    json_kv_double(f, 2, "latency_increase_threshold_pct", r->latency_increase_threshold_pct,
                   false);
    fputs("  },\n", f);

    fputs("  \"results\": {\n", f);
    json_indent(f, 2);
    fputs("\"points\": [\n", f);
    for (size_t i = 0; i < r->point_count; i++) {
        const memcat_sweep_point *p = &r->points[i];
        const int d = 4;
        json_indent(f, 3);
        fputs("{\n", f);
        json_kv_u64(f, d, "size_bytes", p->size_bytes, true);
        json_kv_u64(f, d, "effective_bytes", p->effective_bytes, true);
        json_kv_u64(f, d, "inner_iterations", p->inner_iterations, true);
        json_kv_u64(f, d, "samples", p->sample_count, true);
        if (is_bw) {
            memcat_stats gib = stats_gbps_to_gibps(p->bandwidth);
            json_kv_stats(f, d, "bandwidth_gbps", &p->bandwidth, true);
            json_kv_stats(f, d, "bandwidth_gibps", &gib, true);
            json_kv_stats_or_null(f, d, "latency_ns", &p->latency_ns, false, true);
            json_kv_string(f, d, "raw_values_unit", "GB/s", true);
        } else {
            json_kv_stats_or_null(f, d, "bandwidth_gbps", &p->bandwidth, false, true);
            json_kv_stats_or_null(f, d, "bandwidth_gibps", &p->bandwidth, false, true);
            json_kv_stats(f, d, "latency_ns", &p->latency_ns, true);
            json_kv_string(f, d, "raw_values_unit", "ns", true);
        }
        json_indent(f, d);
        fputs("\"raw_values\": [", f);
        for (unsigned s = 0; s < p->sample_count; s++) {
            if (s > 0) {
                fputs(", ", f);
            }
            json_double(f, p->sample_values[s]);
        }
        fputs("],\n", f);
        if (i == 0) {
            json_indent(f, d);
            fputs("\"change_pct_from_previous\": null,\n", f);
        } else {
            json_kv_double(f, d, "change_pct_from_previous", p->change_pct, true);
        }
        json_kv_bool(f, d, "potential_boundary", p->candidate_boundary, true);
        json_kv_string_or_null(f, d, "near_reported_cache", p->near_cache, false);
        json_indent(f, 3);
        fputs(i + 1 < r->point_count ? "},\n" : "}\n", f);
    }
    json_indent(f, 2);
    fputs("],\n", f);

    json_indent(f, 2);
    fputs("\"potential_boundaries\": [\n", f);
    size_t emitted = 0;
    for (size_t i = 1; i < r->point_count; i++) {
        const memcat_sweep_point *p = &r->points[i];
        if (!p->candidate_boundary) {
            continue;
        }
        emitted++;
        json_indent(f, 3);
        fputs("{\n", f);
        json_kv_u64(f, 4, "from_size_bytes", r->points[i - 1].size_bytes, true);
        json_kv_u64(f, 4, "to_size_bytes", p->size_bytes, true);
        json_kv_double(f, 4, "change_pct", p->change_pct, true);
        json_kv_string_or_null(f, 4, "near_reported_cache", p->near_cache, true);
        json_kv_string(f, 4, "status",
                       "potential transition only; not a confirmed cache level", false);
        json_indent(f, 3);
        fputs(emitted < r->candidate_count ? "},\n" : "}\n", f);
    }
    json_indent(f, 2);
    fputs("],\n", f);

    json_indent(f, 2);
    fputs("\"transition_heuristic\": {\n", f);
    json_kv_double(f, 3, "bandwidth_drop_threshold_pct", r->bandwidth_drop_threshold_pct, true);
    json_kv_double(f, 3, "latency_increase_threshold_pct", r->latency_increase_threshold_pct,
                   true);
    json_kv_string(f, 3, "caveat",
                   "A flagged transition is only a heuristic change between adjacent working-set "
                   "sizes. Throughput drops or latency jumps can reflect cache capacity, "
                   "associativity, prefetchers, TLB reach, page size, clock/frequency behaviour, "
                   "shared-cache topology, thread contention or noise. Not every transition is "
                   "a cache level, and OS-reported cache sizes are informational only.",
                   false);
    json_indent(f, 2);
    fputs("}\n", f);
    fputs("  }\n", f);
    fputs("}\n", f);
}

void memcat_print_sweep_table(FILE *f, const memcat_sweep_result *r, const memcat_env *env,
                              memcat_units_t units)
{
    const bool is_bw = r->metric == MEMCAT_SWEEP_BANDWIDTH;
    const char *punit = primary_unit(units);
    const char *sunit = units == MEMCAT_UNITS_GB ? "GiB/s" : "GB/s";
    char a[192];
    char b[64];

    if (is_bw) {
        fprintf(f, "%s %s - working-set sweep (%s bandwidth)\n\n", MEMCAT_NAME,
                MEMCAT_VERSION_STRING, memcat_bench_mode_name(r->bench_mode));
    } else {
        fprintf(f, "%s %s - working-set sweep (latency)\n\n", MEMCAT_NAME, MEMCAT_VERSION_STRING);
    }
    fputs("Configuration\n", f);
    if (is_bw) {
        snprintf(a, sizeof(a), "%s bandwidth (effective aggregate throughput)",
                 memcat_bench_mode_name(r->bench_mode));
    } else {
        snprintf(a, sizeof(a), "dependent-load latency (pointer chasing)");
    }
    fprintf(f, "  %-21s %s\n", "Metric:", a);
    snprintf(a, sizeof(a), "%s", r->kernel_name);
    fprintf(f, "  %-21s %s\n", "Kernel:", a);
    if (is_bw) {
        fprintf(f, "  %-21s %u\n", "Threads:", r->threads);
    }
    /* Range line (built explicitly to avoid relying on evaluation order). */
    {
        char lo[32];
        char hi[32];
        memcat_format_bytes(r->min_size, lo, sizeof(lo));
        memcat_format_bytes(r->max_size, hi, sizeof(hi));
        snprintf(a, sizeof(a), "%s .. %s (%" PRIu64 " .. %" PRIu64 " bytes), geometric step factor %.6g",
                 lo, hi, r->min_size, r->max_size, r->factor);
        fprintf(f, "  %-21s %s\n", "Size range:", a);
    }
    fprintf(f, "  %-21s %u per point (median reported with min/max/stddev)\n", "Timed samples:",
            r->repeats);
    fprintf(f, "  %-21s %u per point (untimed warm-up samples)\n", "Warm-up:", r->warmup);
    if (r->warmup_time_ns > 0) {
        fprintf(f, "  %-21s at least %.3f s per point (in addition to warm-up samples)\n",
                "Warm-up time:", (double)r->warmup_time_ns / 1e9);
    }
    if (r->min_sample_duration_ns > 0) {
        fprintf(f, "  %-21s each timed sample extended until >= %.3f ms (extra passes counted)\n",
                "Sample time floor:", (double)r->min_sample_duration_ns / 1e6);
    }
    if (is_bw) {
        memcat_format_bytes_exact(r->min_sample_bytes, b, sizeof(b));
        snprintf(a, sizeof(a),
                 "at least %s per worker per timed sample (adaptive inner iterations; "
                 "tiny working sets repeat the kernel)",
                 b);
        fprintf(f, "  %-21s %s\n", "Sample sizing:", a);
    } else {
        snprintf(a, sizeof(a),
                 "at least %" PRIu64 " dependent loads per timed sample (adaptive passes per "
                 "sample)",
                 r->min_sample_accesses);
        fprintf(f, "  %-21s %s\n", "Sample sizing:", a);
        fprintf(f, "  %-21s %" PRIu64 " bytes\n", "Node stride:", r->stride_bytes);
        fprintf(f, "  %-21s %" PRIu64 " (raises small working sets to the minimum sample work)\n",
                "Passes configured:", r->passes_configured);
        fprintf(f, "  %-21s 0x%016" PRIx64 "\n", "Permutation seed:", r->seed);
    }
    if (is_bw) {
        snprintf(a, sizeof(a),
                 "candidate if median bandwidth drops >= %.2f%% between adjacent sizes",
                 r->bandwidth_drop_threshold_pct);
    } else {
        snprintf(a, sizeof(a),
                 "candidate if median latency rises >= %.2f%% between adjacent sizes",
                 r->latency_increase_threshold_pct);
    }
    fprintf(f, "  %-21s %s\n", "Transition flag:", a);
    if (is_bw) {
        fprintf(f, "  %-21s %s\n", "Buffer placement:",
                r->placement == MEMCAT_BUFFERS_SHARED ? "shared source buffer (contention mode)"
                                                      : "separate buffer per worker");
    }
    fprintf(f, "  %-21s %" PRIu64 " bytes\n", "Alignment:", r->alignment);
    fprintf(f, "  %-21s %s primary in table (secondary throughput column shown for reference)\n",
            "Table units:", punit);

    fputc('\n', f);
    print_environment(f, env);
    fputc('\n', f);
    if (is_bw) {
        fprintf(f, "Sweep results (bandwidth; * marks a candidate transition)\n");
        print_rule(f, 118);
        fprintf(f, "  %-10s %6s %11s %11s %11s %11s %11s %13s %9s %5s\n", "Size", "Iter",
                "Median", "Mean", "Min", "Max", "StdDev", "Median", "Change%", "Flag");
        fprintf(f, "  %-10s %6s %11s %11s %11s %11s %11s %13s %9s %5s\n", "", "", punit,
                punit, punit, punit, punit, sunit, "", "");
        print_rule(f, 126);
        for (size_t i = 0; i < r->point_count; i++) {
            const memcat_sweep_point *p = &r->points[i];
            char size[32];
            memcat_format_bytes(p->size_bytes, size, sizeof(size));
            double med = primary_value(p->bandwidth.median, units);
            double mean = primary_value(p->bandwidth.mean, units);
            double mn = primary_value(p->bandwidth.min, units);
            double mx = primary_value(p->bandwidth.max, units);
            double sd = primary_value(p->bandwidth.stddev, units);
            double other = p->bandwidth.median * (units == MEMCAT_UNITS_GB
                                                      ? MEMCAT_GB_TO_GIB
                                                      : MEMCAT_GIB_TO_GB);
            if (i == 0) {
                fprintf(f, "  %-10s %6" PRIu64 " %11.2f %11.2f %11.2f %11.2f %11.2f %13.2f %9s %5s\n",
                        size, p->inner_iterations, med, mean, mn, mx, sd, other, "-",
                        p->candidate_boundary ? "*" : "");
            } else {
                fprintf(f, "  %-10s %6" PRIu64 " %11.2f %11.2f %11.2f %11.2f %11.2f %13.2f %+8.2f%% %5s\n",
                        size, p->inner_iterations, med, mean, mn, mx, sd, other, p->change_pct,
                        p->candidate_boundary ? "*" : "");
            }
        }
        print_rule(f, 126);
    } else {
        fputs("Sweep results (latency in ns per dependent load; * marks a candidate transition)\n", f);
        print_rule(f, 104);
        fprintf(f, "  %-10s %7s %11s %11s %11s %11s %11s %9s %5s\n", "Size", "Passes",
                "Median ns", "Mean ns", "Min ns", "Max ns", "StdDev ns", "Change%", "Flag");
        print_rule(f, 104);
        for (size_t i = 0; i < r->point_count; i++) {
            const memcat_sweep_point *p = &r->points[i];
            char size[32];
            memcat_format_bytes(p->size_bytes, size, sizeof(size));
            if (i == 0) {
                fprintf(f, "  %-10s %7" PRIu64 " %11.2f %11.2f %11.2f %11.2f %11.2f %9s %5s\n", size,
                        p->inner_iterations, p->latency_ns.median, p->latency_ns.mean,
                        p->latency_ns.min, p->latency_ns.max, p->latency_ns.stddev, "-",
                        p->candidate_boundary ? "*" : "");
            } else {
                fprintf(f, "  %-10s %7" PRIu64 " %11.2f %11.2f %11.2f %11.2f %11.2f %+8.2f%% %5s\n",
                        size, p->inner_iterations, p->latency_ns.median, p->latency_ns.mean,
                        p->latency_ns.min, p->latency_ns.max, p->latency_ns.stddev, p->change_pct,
                        p->candidate_boundary ? "*" : "");
            }
        }
        print_rule(f, 104);
    }

    fputs("\nPotential transitions (heuristic candidates, not confirmed cache levels)\n", f);
    if (r->candidate_count == 0) {
        fputs("  No candidate transitions were flagged by the configured threshold.\n", f);
    } else {
        for (size_t i = 1; i < r->point_count; i++) {
            const memcat_sweep_point *p = &r->points[i];
            if (!p->candidate_boundary) {
                continue;
            }
            char lo[32];
            char hi[32];
            memcat_format_bytes(r->points[i - 1].size_bytes, lo, sizeof(lo));
            memcat_format_bytes(p->size_bytes, hi, sizeof(hi));
            fprintf(f, "  - %s -> %s: median %s %+.2f%%", lo, hi,
                    is_bw ? "bandwidth" : "latency", p->change_pct);
            if (p->near_cache[0] != '\0') {
                fprintf(f, " [%s]", p->near_cache);
            }
            fputc('\n', f);
        }
    }

    fputs("\nNotes\n", f);
    fputs("  - A flagged transition only means the median metric changed sharply between two\n"
          "    adjacent working-set sizes. It is NOT proof of a specific cache level: capacity,\n"
          "    associativity, prefetchers, TLB reach, page size, frequency behaviour, shared-cache\n"
          "    topology, contention and noise can all produce transitions. OS-reported cache\n"
          "    sizes in brackets are context only, not the basis of the flag.\n", f);
    fputs("  - Each point uses fixed-work samples with adaptive inner iterations/passes so tiny\n"
          "    working sets are not dominated by clock-call overhead, and extends each timed sample\n"
          "    to at least the sample-time floor; extra passes are counted. Kernel-call overhead\n"
          "    remains part of tiny-buffer throughput. Allocation, initialization and warm-up are\n"
          "    excluded; warm-up runs until both the sample count and warm-up time are satisfied.\n", f);
    print_units_note(f);
    fputs("  - Reported bandwidth is effective application bandwidth on payload bytes, not\n"
          "    physical DRAM traffic (copy counts payload once; DRAM sees read + write).\n", f);
}

void memcat_write_sweep_csv(FILE *f, const memcat_sweep_result *r, const memcat_env *env)
{
    const bool is_bw = r->metric == MEMCAT_SWEEP_BANDWIDTH;
    fputs("tool_version,command,arch,os,cpu_model,compiler,metric,bench_mode,threads,kernel,"
          "min_size_bytes,max_size_bytes,factor,warmup,repeats,size_bytes,effective_bytes,"
          "inner_iterations,sample_count,median_gbps,min_gbps,max_gbps,stddev_gbps,median_gibps,"
          "min_gibps,max_gibps,stddev_gibps,median_latency_ns,min_latency_ns,max_latency_ns,"
          "stddev_latency_ns,bandwidth_drop_threshold_pct,latency_increase_threshold_pct,"
          "change_pct,potential_boundary,near_reported_cache,mean_gbps,mean_gibps,"
          "mean_latency_ns,warmup_time_seconds,min_sample_duration_seconds,min_sample_bytes,"
          "min_sample_accesses\n",
          f);
    for (size_t i = 0; i < r->point_count; i++) {
        const memcat_sweep_point *p = &r->points[i];
        csv_meta(f, "sweep", env);
        fprintf(f, "%s,%s,%u,%s,%" PRIu64 ",%" PRIu64 ",%.9g,%u,%u,%" PRIu64 ",%" PRIu64
                   ",%" PRIu64 ",%u,",
                is_bw ? "bandwidth" : "latency", is_bw ? memcat_bench_mode_name(r->bench_mode) : "latency",
                r->threads, r->kernel_name, r->min_size, r->max_size, r->factor, r->warmup,
                r->repeats, p->size_bytes, p->effective_bytes, p->inner_iterations,
                p->sample_count);
        if (is_bw) {
            memcat_stats gib = stats_gbps_to_gibps(p->bandwidth);
            fprintf(f, "%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,,,,,",
                    p->bandwidth.median, p->bandwidth.min, p->bandwidth.max,
                    p->bandwidth.stddev, gib.median, gib.min, gib.max, gib.stddev);
        } else {
            fprintf(f, ",,,,,,,,%.9g,%.9g,%.9g,%.9g,", p->latency_ns.median, p->latency_ns.min,
                    p->latency_ns.max, p->latency_ns.stddev);
        }
        fprintf(f, "%.9g,%.9g,", r->bandwidth_drop_threshold_pct,
                r->latency_increase_threshold_pct);
        if (i == 0) {
            fputs(",", f);
        } else {
            fprintf(f, "%.9g,", p->change_pct);
        }
        fprintf(f, "%d,", p->candidate_boundary ? 1 : 0);
        csv_field(f, p->near_cache);
        if (is_bw) {
            memcat_stats gib = stats_gbps_to_gibps(p->bandwidth);
            fprintf(f, ",%.9g,%.9g,,", p->bandwidth.mean, gib.mean);
        } else {
            fprintf(f, ",,,%.9g,", p->latency_ns.mean);
        }
        fprintf(f, "%.9g,%.9g,%" PRIu64 ",%" PRIu64 "\n",
                (double)r->warmup_time_ns / 1e9,
                (double)r->min_sample_duration_ns / 1e9, r->min_sample_bytes,
                r->min_sample_accesses);
    }
}

/* ========================================================================= */
/* Scale: JSON / table / CSV                                                 */
/* ========================================================================= */

void memcat_write_scale_json(FILE *f, const memcat_scale_result *r, const memcat_env *env)
{
    const memcat_bench_result *first = r->run_count > 0 ? &r->runs[0].bench : NULL;
    fputs("{\n", f);
    fprintf(f, "  \"schema\": \"%s\",\n", MEMCAT_SCHEMA);
    fprintf(f, "  \"tool\": { \"name\": \"%s\", \"version\": \"%s\" },\n", MEMCAT_NAME,
            MEMCAT_VERSION_STRING);
    fputs("  \"command\": \"scale\",\n", f);
    fputs("  \"generated_at_utc\": \"", f);
    write_timestamp_utc(f);
    fputs("\",\n", f);
    json_write_environment(f, env, 1, true);

    fputs("  \"config\": {\n", f);
    json_kv_string(f, 2, "benchmark", "scale", true);
    json_kv_string(f, 2, "mode", memcat_bench_mode_name(r->mode), true);
    json_kv_string(f, 2, "run_mode", memcat_run_mode_name(r->run_mode), true);
    json_kv_string(f, 2, "kernel", r->kernel_name, true);
    json_kv_u64(f, 2, "size_bytes_per_thread", r->size_bytes, true);
    json_indent(f, 2);
    fputs("\"thread_counts\": [", f);
    for (size_t i = 0; i < r->run_count; i++) {
        fprintf(f, "%s%u", i == 0 ? "" : ", ", r->runs[i].threads);
    }
    fputs("],\n", f);
    json_kv_u64(f, 2, "inner_iterations", r->inner_iterations, true);
    json_kv_u64(f, 2, "warmup", r->warmup, true);
    json_kv_u64(f, 2, "repeats", r->repeats, true);
    json_kv_double(f, 2, "warmup_time_seconds",
                   (double)r->warmup_time_ns / (double)MEMCAT_NS_PER_SECOND, true);
    if (r->run_mode == MEMCAT_RUN_FIXED_DURATION) {
        json_kv_double(f, 2, "duration_seconds", r->duration_seconds, true);
    } else {
        json_indent(f, 2);
        fputs("\"duration_seconds\": null,\n", f);
    }
    json_kv_u64(f, 2, "alignment_bytes", r->alignment, true);
    json_kv_string(f, 2, "buffer_placement",
                   r->placement == MEMCAT_BUFFERS_SHARED
                       ? (r->mode == MEMCAT_BENCH_COPY
                              ? "shared source buffer (private destination per worker)"
                              : "shared source buffer")
                       : "separate buffer per worker",
                   true);
    json_kv_string(f, 2, "bytes_basis", MEMCAT_BYTES_BASIS_TEXT, true);
    if (first != NULL) {
        json_write_qos_affinity(f, 2, first->qos, first->qos_applied, first->affinity_requested,
                                first->affinity_applied, first->affinity_cpus,
                                first->affinity_cpu_count);
    } else {
        json_indent(f, 2);
        fputs("\"qos\": null,\n", f);
        json_indent(f, 2);
        fputs("\"affinity\": null,\n", f);
    }
    json_write_units(f, 2, false);
    json_indent(f, 1);
    fputs("},\n", f);

    fputs("  \"results\": {\n", f);
    if (r->has_baseline) {
        json_kv_u64(f, 2, "baseline_threads", r->baseline_threads, true);
    } else {
        json_indent(f, 2);
        fputs("\"baseline_threads\": null,\n", f);
    }
    json_indent(f, 2);
    fputs("\"runs\": [\n", f);
    for (size_t i = 0; i < r->run_count; i++) {
        const memcat_scale_entry *run = &r->runs[i];
        const memcat_bench_result *br = &run->bench;
        const int d = 4;
        json_indent(f, 3);
        fputs("{\n", f);
        json_kv_u64(f, d, "threads", run->threads, true);
        json_kv_u64(f, d, "allocated_bytes_total", run->allocated_bytes_total, true);
        json_kv_bool(f, d, "has_baseline", run->has_baseline, true);
        if (run->has_baseline) {
            json_kv_double(f, d, "speedup", run->speedup, true);
            json_kv_double(f, d, "efficiency_pct", run->efficiency_pct, true);
        } else {
            json_indent(f, d);
            fputs("\"speedup\": null,\n", f);
            json_indent(f, d);
            fputs("\"efficiency_pct\": null,\n", f);
        }
        json_indent(f, d);
        fputs("\"per_thread_summary\": {\n", f);
        json_kv_double(f, d + 1, "median_gbps", run->per_thread_median_gbps, true);
        json_kv_double(f, d + 1, "min_gbps", run->per_thread_min_gbps, true);
        json_kv_double(f, d + 1, "max_gbps", run->per_thread_max_gbps, true);
        json_kv_double(f, d + 1, "median_gibps",
                       memcat_gbps_to_gibps(run->per_thread_median_gbps), true);
        json_kv_double(f, d + 1, "min_gibps", memcat_gbps_to_gibps(run->per_thread_min_gbps), true);
        json_kv_double(f, d + 1, "max_gibps", memcat_gbps_to_gibps(run->per_thread_max_gbps),
                       false);
        json_indent(f, d);
        fputs("},\n", f);
        json_write_bench_aggregate(f, br, d, true);
        json_write_bench_per_thread(f, br, d, true);
        json_write_bench_samples(f, br, d, true);
        json_indent(f, d);
        fprintf(f, "\"checksum\": \"0x%016" PRIx64 "\"\n", br->checksum);
        json_indent(f, 3);
        fputs(i + 1 < r->run_count ? "},\n" : "}\n", f);
    }
    json_indent(f, 2);
    fputs("]\n", f);
    fputs("  }\n", f);
    fputs("}\n", f);
}

void memcat_print_scale_table(FILE *f, const memcat_scale_result *r, const memcat_env *env,
                              memcat_units_t units)
{
    const char *punit = primary_unit(units);
    const char *sunit = units == MEMCAT_UNITS_GB ? "GiB/s" : "GB/s";
    char human[64];
    char a[192];

    fprintf(f, "%s %s - thread scaling (%s)\n\n", MEMCAT_NAME, MEMCAT_VERSION_STRING,
            memcat_bench_mode_name(r->mode));
    fputs("Configuration\n", f);
    if (r->run_mode == MEMCAT_RUN_FIXED_DURATION) {
        snprintf(a, sizeof(a), "fixed duration (%.3f s per timed sample, %u sample%s)",
                 r->duration_seconds, r->repeats, r->repeats == 1 ? "" : "s");
    } else {
        snprintf(a, sizeof(a), "fixed transfer size per thread (%u timed sample%s)", r->repeats,
                 r->repeats == 1 ? "" : "s");
    }
    fprintf(f, "  %-22s %s\n", "Run mode:", a);
    fprintf(f, "  %-22s %s (%s)\n", "Kernel:", r->kernel_name,
            r->run_mode == MEMCAT_RUN_FIXED_SIZE ? "see read/write/copy configuration" : "");
    memcat_format_bytes_exact(r->size_bytes, human, sizeof(human));
    fprintf(f, "  %-22s %s per thread\n", "Working set:", human);
    fputs("  Thread counts:         ", f);
    for (size_t i = 0; i < r->run_count; i++) {
        fprintf(f, "%s%u", i == 0 ? "" : ", ", r->runs[i].threads);
    }
    fputc('\n', f);
    fprintf(f, "  %-22s %s\n", "Buffer placement:",
            r->placement == MEMCAT_BUFFERS_SHARED ? "shared source buffer (contention mode)"
                                                  : "separate buffer per worker");
    fprintf(f, "  %-22s %" PRIu64 " bytes\n", "Alignment:", r->alignment);
    fprintf(f, "  %-22s %u untimed pass%s per run\n", "Warm-up:", r->warmup,
            r->warmup == 1 ? "" : "es");
    if (r->warmup_time_ns > 0) {
        fprintf(f, "  %-22s at least %.3f s per run\n", "Warm-up time:",
                (double)r->warmup_time_ns / 1e9);
    }
    fprintf(f, "  %-22s %u\n", "Timed samples/run:", r->repeats);
    if (r->run_mode == MEMCAT_RUN_FIXED_SIZE && r->inner_iterations > 1) {
        fprintf(f, "  %-22s %" PRIu64 "\n", "Inner iterations:", r->inner_iterations);
    }
    fputs("  Baseline:              ", f);
    if (r->has_baseline) {
        fputs("1-thread run; speedup = aggregate / baseline aggregate, efficiency = speedup / threads\n", f);
    } else {
        fputs("no 1-thread run included (speedup and efficiency unavailable)\n", f);
    }
    fprintf(f, "  %-22s %s primary\n", "Table bandwidth unit:", punit);

    fputc('\n', f);
    print_environment(f, env);
    fputc('\n', f);
    fputs("Scaling results (effective application payload bandwidth)\n", f);
    print_rule(f, 132);
    fprintf(f, "  %7s  %15s  %15s  %11s  %11s  %12s  %15s  %8s  %10s\n", "Threads",
            "Per-thread median", "Aggregate median", "Min", "Max", "StdDev", "Aggregate",
            "Speedup", "Efficiency");
    fprintf(f, "  %7s  %15s  %15s  %11s  %11s  %12s  %15s  %8s  %10s\n", "", punit, punit, punit,
            punit, punit, sunit, "", "");
    print_rule(f, 132);
    for (size_t i = 0; i < r->run_count; i++) {
        const memcat_scale_entry *run = &r->runs[i];
        const memcat_bench_result *br = &run->bench;
        double pt = primary_value(run->per_thread_median_gbps, units);
        double agg = primary_value(br->aggregate_gbps.median, units);
        double mn = primary_value(br->aggregate_gbps.min, units);
        double mx = primary_value(br->aggregate_gbps.max, units);
        double sd = primary_value(br->aggregate_gbps.stddev, units);
        double other = br->aggregate_gbps.median * (units == MEMCAT_UNITS_GB
                                                        ? MEMCAT_GB_TO_GIB
                                                        : MEMCAT_GIB_TO_GB);
        if (run->has_baseline) {
            fprintf(f,
                    "  %7u  %15.2f  %15.2f  %11.2f  %11.2f  %12.2f  %15.2f  %8.3f  %9.2f%%\n",
                    run->threads, pt, agg, mn, mx, sd, other, run->speedup, run->efficiency_pct);
        } else {
            fprintf(f, "  %7u  %15.2f  %15.2f  %11.2f  %11.2f  %12.2f  %15.2f  %8s  %10s\n",
                    run->threads, pt, agg, mn, mx, sd, other, "-", "-");
        }
    }
    print_rule(f, 132);

    fputs("\nNotes\n", f);
    fputs("  - Each thread count is measured in its own run with fresh allocation, initialization,\n"
          "    warm-up and synchronised timed samples. Speedup and efficiency are relative to the\n"
          "    1-thread run when it is included in the list.\n", f);
    fputs("  - Per-thread median is the median across workers of each worker's median throughput;\n"
          "    full per-thread statistics and raw samples are in the JSON output.\n", f);
    print_units_note(f);
    fputs("  - Aggregate throughput is effective application bandwidth on payload bytes, not\n"
          "    physical DRAM traffic. Memory-controller contention, shared caches, frequency\n"
          "    changes, QoS scheduling and (on macOS) P/E-core placement all affect scaling.\n", f);
}

void memcat_write_scale_csv(FILE *f, const memcat_scale_result *r, const memcat_env *env)
{
    fputs("tool_version,command,arch,os,cpu_model,compiler,placement,run_mode,bench_mode,kernel,"
          "threads,size_bytes_per_thread,inner_iterations,warmup,repeats,duration_seconds,repeat,"
          "aggregate_gbps,aggregate_gibps,wall_elapsed_ns,total_bytes,per_thread_min_gbps,"
          "per_thread_median_gbps,per_thread_max_gbps,speedup,efficiency_pct,"
          "allocated_bytes_total,checksum,warmup_time_seconds\n",
          f);
    for (size_t i = 0; i < r->run_count; i++) {
        const memcat_scale_entry *run = &r->runs[i];
        const memcat_bench_result *br = &run->bench;
        for (unsigned s = 0; s < br->repeats; s++) {
            const memcat_sample *sm = &br->samples[s];
            csv_meta(f, "scale", env);
            fprintf(f, "%s,%s,%s,%s,%u,%" PRIu64 ",%" PRIu64 ",%u,%u,",
                    r->placement == MEMCAT_BUFFERS_SHARED ? "shared-source" : "separate",
                    r->run_mode == MEMCAT_RUN_FIXED_DURATION ? "fixed-duration" : "fixed-size",
                    memcat_bench_mode_name(r->mode), r->kernel_name, run->threads, r->size_bytes,
                    r->inner_iterations, r->warmup, r->repeats);
            if (r->run_mode == MEMCAT_RUN_FIXED_DURATION) {
                fprintf(f, "%.9g,", r->duration_seconds);
            } else {
                fputc(',', f);
            }
            fprintf(f, "%u,%.9g,%.9g,%" PRIu64 ",%" PRIu64 ",%.9g,%.9g,%.9g,",
                    s, sm->aggregate_gbps, sm->aggregate_gibps, sm->wall_elapsed_ns,
                    sm->total_bytes, run->per_thread_min_gbps, run->per_thread_median_gbps,
                    run->per_thread_max_gbps);
            if (run->has_baseline) {
                fprintf(f, "%.9g,%.9g,", run->speedup, run->efficiency_pct);
            } else {
                fputs(",," , f);
            }
            fprintf(f, "%" PRIu64 ",0x%016" PRIx64 ",%.9g\n", run->allocated_bytes_total,
                    br->checksum, (double)r->warmup_time_ns / 1e9);
        }
    }
}

/* ========================================================================= */
/* Compare: JSON / table / CSV                                               */
/* ========================================================================= */

static void compare_placement_string(const memcat_compare_result *r, char *buf, size_t buflen)
{
    if (r->placement == MEMCAT_BUFFERS_SHARED) {
        snprintf(buf, buflen, "%s",
                 r->mode == MEMCAT_BENCH_COPY
                     ? "shared source buffer (private destination per worker)"
                     : "shared source buffer");
    } else {
        snprintf(buf, buflen, "separate buffer per worker");
    }
}

void memcat_write_compare_json(FILE *f, const memcat_compare_result *r, const memcat_env *env)
{
    char placement[96];
    compare_placement_string(r, placement, sizeof(placement));

    fputs("{\n", f);
    fprintf(f, "  \"schema\": \"%s\",\n", MEMCAT_SCHEMA);
    fprintf(f, "  \"tool\": { \"name\": \"%s\", \"version\": \"%s\" },\n", MEMCAT_NAME,
            MEMCAT_VERSION_STRING);
    fputs("  \"command\": \"compare\",\n", f);
    fputs("  \"generated_at_utc\": \"", f);
    write_timestamp_utc(f);
    fputs("\",\n", f);
    json_write_environment(f, env, 1, true);

    fputs("  \"config\": {\n", f);
    json_kv_string(f, 2, "benchmark", "compare", true);
    json_kv_string(f, 2, "mode", memcat_bench_mode_name(r->mode), true);
    json_kv_string(f, 2, "run_mode", memcat_run_mode_name(r->run_mode), true);
    json_kv_u64(f, 2, "threads", r->threads, true);
    json_kv_u64(f, 2, "size_bytes_per_thread", r->size_bytes, true);
    json_kv_u64(f, 2, "alignment_bytes", r->alignment, true);
    json_kv_u64(f, 2, "warmup", r->warmup, true);
    json_kv_u64(f, 2, "repeats", r->repeats, true);
    json_kv_double(f, 2, "warmup_time_seconds",
                   (double)r->warmup_time_ns / (double)MEMCAT_NS_PER_SECOND, true);
    if (r->run_mode == MEMCAT_RUN_FIXED_SIZE) {
        json_kv_double(f, 2, "min_sample_duration_seconds",
                       (double)r->min_sample_duration_ns / (double)MEMCAT_NS_PER_SECOND, true);
    } else {
        json_indent(f, 2);
        fputs("\"min_sample_duration_seconds\": null,\n", f);
    }
    if (r->run_mode == MEMCAT_RUN_FIXED_DURATION) {
        json_kv_double(f, 2, "duration_seconds", r->duration_seconds, true);
        json_kv_u64(f, 2, "duration_ns", r->duration_ns, true);
    } else {
        json_indent(f, 2);
        fputs("\"duration_seconds\": null,\n", f);
    }
    json_kv_string(f, 2, "buffer_placement", placement, true);
    json_kv_string(f, 2, "bytes_basis", MEMCAT_BYTES_BASIS_TEXT, true);
    json_write_qos_affinity(f, 2, r->qos, r->qos_applied, r->affinity_requested,
                            r->affinity_applied, r->affinity_cpus, r->affinity_cpu_count);
    json_write_units(f, 2, false);
    fputs("  },\n", f);

    fputs("  \"results\": {\n", f);
    json_kv_string(f, 2, "scalar_baseline", "scalar", true);
    if (r->has_scalar_baseline) {
        json_kv_double(f, 2, "scalar_median_gbps", r->scalar_median_gbps, true);
        json_kv_double(f, 2, "scalar_median_gibps",
                       memcat_gbps_to_gibps(r->scalar_median_gbps), true);
    } else {
        json_indent(f, 2);
        fputs("\"scalar_median_gbps\": null,\n", f);
        json_indent(f, 2);
        fputs("\"scalar_median_gibps\": null,\n", f);
    }
    json_kv_u64(f, 2, "executed_kernel_count", r->executed_count, true);
    json_indent(f, 2);
    fputs("\"entries\": [\n", f);
    size_t executed_seen = 0;
    for (size_t i = 0; i < r->entry_count; i++) {
        const memcat_compare_entry *e = &r->entries[i];
        const int d = 4;
        json_indent(f, 3);
        fputs("{\n", f);
        json_kv_string(f, d, "kernel", e->name, true);
        json_kv_string(f, d, "arch", e->arch, true);
        json_kv_string(f, d, "isa", e->isa, true);
        json_kv_string(f, d, "description", e->description, true);
        json_kv_bool(f, d, "compiled", e->compiled, true);
        json_kv_bool(f, d, "runtime_supported", e->runtime_supported, true);
        json_kv_bool(f, d, "available", e->available, true);
        json_kv_bool(f, d, "executed", e->executed, true);
        json_kv_string_or_null(f, d, "skip_reason",
                               e->executed ? NULL : (e->skip_reason[0] ? e->skip_reason : NULL),
                               true);
        if (e->executed) {
            json_kv_double(f, d, "median_gbps", e->median_gbps, true);
            if (e->has_scalar_baseline) {
                json_kv_double(f, d, "speedup_vs_scalar", e->speedup_vs_scalar, true);
                json_kv_bool(f, d, "checksum_matches_scalar", e->checksum_matches_scalar, true);
            } else {
                json_indent(f, d);
                fputs("\"speedup_vs_scalar\": null,\n", f);
                json_indent(f, d);
                fputs("\"checksum_matches_scalar\": null,\n", f);
            }
            json_write_bench_aggregate(f, &e->bench, d, true);
            json_write_bench_per_thread(f, &e->bench, d, true);
            json_write_bench_samples(f, &e->bench, d, true);
            json_indent(f, d);
            fprintf(f, "\"checksum\": \"0x%016" PRIx64 "\"\n", e->bench.checksum);
        } else {
            json_indent(f, d);
            fputs("\"median_gbps\": null,\n", f);
            json_indent(f, d);
            fputs("\"speedup_vs_scalar\": null,\n", f);
            json_indent(f, d);
            fputs("\"checksum_matches_scalar\": null,\n", f);
            json_indent(f, d);
            fputs("\"aggregate\": null,\n", f);
            json_indent(f, d);
            fputs("\"per_thread\": null,\n", f);
            json_indent(f, d);
            fputs("\"samples\": null,\n", f);
            json_indent(f, d);
            fputs("\"checksum\": null\n", f);
        }
        json_indent(f, 3);
        if (e->executed) {
            executed_seen++;
        }
        const bool last = (i + 1 == r->entry_count);
        fputs(last ? "}\n" : "},\n", f);
    }
    json_indent(f, 2);
    fputs("]\n", f);
    fputs("  }\n", f);
    fputs("}\n", f);
    (void)executed_seen;
}

void memcat_print_compare_table(FILE *f, const memcat_compare_result *r, const memcat_env *env,
                                memcat_units_t units)
{
    const char *punit = primary_unit(units);
    const char *sunit = units == MEMCAT_UNITS_GB ? "GiB/s" : "GB/s";
    char human[64];
    char a[256];

    fprintf(f, "%s %s - backend comparison (%s)\n\n", MEMCAT_NAME, MEMCAT_VERSION_STRING,
            memcat_bench_mode_name(r->mode));
    fputs("Configuration\n", f);
    if (r->run_mode == MEMCAT_RUN_FIXED_DURATION) {
        snprintf(a, sizeof(a), "fixed duration (%.3f s per timed sample, %u sample%s)",
                 r->duration_seconds, r->repeats, r->repeats == 1 ? "" : "s");
    } else {
        snprintf(a, sizeof(a), "fixed transfer size (%u timed sample%s)", r->repeats,
                 r->repeats == 1 ? "" : "s");
    }
    fprintf(f, "  %-22s %s\n", "Run mode:", a);
    fprintf(f, "  %-22s all compiled + runtime-supported backends (identical config)\n",
            "Kernels measured:");
    fprintf(f, "  %-22s %u\n", "Threads:", r->threads);
    memcat_format_bytes_exact(r->size_bytes, human, sizeof(human));
    fprintf(f, "  %-22s %s per thread\n", "Working set:", human);
    compare_placement_string(r, a, sizeof(a));
    fprintf(f, "  %-22s %s\n", "Buffer placement:", a);
    fprintf(f, "  %-22s %" PRIu64 " bytes\n", "Alignment:", r->alignment);
    fprintf(f, "  %-22s %u untimed pass%s", "Warm-up:", r->warmup, r->warmup == 1 ? "" : "es");
    if (r->warmup_time_ns > 0) {
        fprintf(f, " + at least %.3f s", (double)r->warmup_time_ns / 1e9);
    }
    fputc('\n', f);
    if (r->run_mode == MEMCAT_RUN_FIXED_SIZE && r->min_sample_duration_ns > 0) {
        fprintf(f, "  %-22s at least %.3f ms per timed sample (extra passes counted)\n",
                "Sample time floor:", (double)r->min_sample_duration_ns / 1e6);
    }
    if (r->qos_applied) {
        snprintf(a, sizeof(a), "%s (applied per worker)", memcat_qos_name(r->qos));
    } else {
        snprintf(a, sizeof(a), "%s (system default; no override)", memcat_qos_name(r->qos));
    }
    fprintf(f, "  %-22s %s\n", "QoS:", a);
    fprintf(f, "  %-22s %s\n", "CPU affinity:",
            affinity_note(r->affinity_requested, r->affinity_applied));
    fprintf(f, "  %-22s %s primary (secondary unit also shown)\n", "Table bandwidth unit:",
            punit);

    fputc('\n', f);
    print_environment(f, env);
    fputc('\n', f);
    fputs("Backend comparison (aggregate effective payload bandwidth)\n", f);
    print_rule(f, 163);
    fprintf(f, "  %-10s %-8s %-19s %12s %12s %12s %11s %11s %11s %10s %-8s\n", "Backend",
            "Arch", "ISA", "Median", "Median", "Mean", "Min", "Max", "StdDev", "Speedup",
            "Checksum");
    fprintf(f, "  %-10s %-8s %-19s %12s %12s %12s %11s %11s %11s %10s %-8s\n", "", "", "",
            punit, sunit, punit, punit, punit, punit, "vs scalar", "== scalar");
    print_rule(f, 163);
    for (size_t i = 0; i < r->entry_count; i++) {
        const memcat_compare_entry *e = &r->entries[i];
        if (!e->executed) {
            continue;
        }
        const memcat_bench_result *br = &e->bench;
        double med = primary_value(br->aggregate_gbps.median, units);
        double other = br->aggregate_gbps.median * (units == MEMCAT_UNITS_GB
                                                        ? MEMCAT_GB_TO_GIB
                                                        : MEMCAT_GIB_TO_GB);
        double mean = primary_value(br->aggregate_gbps.mean, units);
        double mn = primary_value(br->aggregate_gbps.min, units);
        double mx = primary_value(br->aggregate_gbps.max, units);
        double sd = primary_value(br->aggregate_gbps.stddev, units);
        char speedup[32];
        if (!e->has_scalar_baseline) {
            snprintf(speedup, sizeof(speedup), "-");
        } else if (e->kernel == MEMCAT_KERNEL_SCALAR) {
            snprintf(speedup, sizeof(speedup), "1.000x");
        } else {
            snprintf(speedup, sizeof(speedup), "%.3fx", e->speedup_vs_scalar);
        }
        fprintf(f, "  %-10s %-8s %-19s %12.2f %12.2f %12.2f %11.2f %11.2f %11.2f %10s %-8s\n",
                e->name, e->arch, e->isa, med, other, mean, mn, mx, sd, speedup,
                e->has_scalar_baseline && e->checksum_matches_scalar ? "yes" : "-");
    }
    print_rule(f, 163);

    fputs("\nUnavailable backends (not executed)\n", f);
    size_t skipped = 0;
    for (size_t i = 0; i < r->entry_count; i++) {
        const memcat_compare_entry *e = &r->entries[i];
        if (e->executed) {
            continue;
        }
        skipped++;
        fprintf(f, "  %-10s %-8s %-19s compiled=%s runtime=%s: %s\n", e->name, e->arch, e->isa,
                e->compiled ? "yes" : "no", e->runtime_supported ? "yes" : "no",
                e->skip_reason[0] != '\0' ? e->skip_reason : "not available");
    }
    if (skipped == 0) {
        fputs("  (none; every compiled backend is supported by this CPU/OS)\n", f);
    }

    fputs("\nNotes\n", f);
    fputs("  - Every executed backend ran with the same mode, size, threads, warm-up, timing and\n"
          "    alignment; each run allocates/initializes fresh buffers and warms up before timing.\n"
          "  - Speedup is aggregate median bandwidth relative to the scalar backend. Checksum\n"
          "    agreement compares the read sink (all backends must return the identical XOR\n"
          "    checksum; write/copy return 0 with verified memory contents in unit tests).\n"
          "  - 'auto' is a conservative architecture default; the widest ISA is not assumed to be\n"
          "    the fastest. Use this table to decide which backend is fastest on this machine.\n", f);
    print_units_note(f);
    fputs("  - Bandwidth is effective application payload bandwidth, not physical DRAM traffic.\n", f);
}

void memcat_write_compare_csv(FILE *f, const memcat_compare_result *r, const memcat_env *env)
{
    fputs("tool_version,command,arch,os,cpu_model,compiler,placement,run_mode,bench_mode,threads,"
          "size_bytes_per_thread,alignment_bytes,warmup,repeats,duration_seconds,kernel,"
          "kernel_arch,isa,compiled,runtime_supported,available,executed,skip_reason,repeat,"
          "thread,cpu,wall_elapsed_ns,total_bytes,aggregate_gbps,aggregate_gibps,"
          "aggregate_bytes_per_sec,thread_elapsed_ns,thread_bytes,thread_gbps,thread_gibps,"
          "speedup_vs_scalar,checksum_matches_scalar,checksum\n",
          f);
    char placement[96];
    compare_placement_string(r, placement, sizeof(placement));
    for (size_t i = 0; i < r->entry_count; i++) {
        const memcat_compare_entry *e = &r->entries[i];
        if (!e->executed) {
            csv_meta(f, "compare", env);
            fprintf(f, "%s,%s,%s,%u,%" PRIu64 ",%" PRIu64 ",%u,%u,",
                    r->placement == MEMCAT_BUFFERS_SHARED ? "shared-source" : "separate",
                    r->run_mode == MEMCAT_RUN_FIXED_DURATION ? "fixed-duration" : "fixed-size",
                    memcat_bench_mode_name(r->mode), r->threads, r->size_bytes, r->alignment,
                    r->warmup, r->repeats);
            if (r->run_mode == MEMCAT_RUN_FIXED_DURATION) {
                fprintf(f, "%.9g,", r->duration_seconds);
            } else {
                fputc(',', f);
            }
            csv_field(f, e->name);
            fputc(',', f);
            csv_field(f, e->arch);
            fputc(',', f);
            csv_field(f, e->isa);
            fprintf(f, ",%d,%d,%d,0,", e->compiled ? 1 : 0, e->runtime_supported ? 1 : 0,
                    e->available ? 1 : 0);
            csv_field(f, e->skip_reason);
            fputs(",,,,,,,,,,,,,,,\n", f);
            continue;
        }
        const memcat_bench_result *br = &e->bench;
        for (unsigned s = 0; s < br->repeats; s++) {
            const memcat_sample *sm = &br->samples[s];
            for (unsigned t = 0; t < br->threads; t++) {
                const memcat_worker_sample *ws = &sm->workers[t];
                double gbps =
                    (double)ws->bytes / (double)(ws->elapsed_ns != 0 ? ws->elapsed_ns : 1);
                csv_meta(f, "compare", env);
                fprintf(f, "%s,%s,%s,%u,%" PRIu64 ",%" PRIu64 ",%u,%u,",
                        r->placement == MEMCAT_BUFFERS_SHARED ? "shared-source" : "separate",
                        r->run_mode == MEMCAT_RUN_FIXED_DURATION ? "fixed-duration"
                                                                 : "fixed-size",
                        memcat_bench_mode_name(r->mode), r->threads, r->size_bytes, r->alignment,
                        r->warmup, r->repeats);
                if (r->run_mode == MEMCAT_RUN_FIXED_DURATION) {
                    fprintf(f, "%.9g,", r->duration_seconds);
                } else {
                    fputc(',', f);
                }
                csv_field(f, e->name);
                fputc(',', f);
                csv_field(f, e->arch);
                fputc(',', f);
                csv_field(f, e->isa);
                fprintf(f, ",%d,%d,%d,1,", e->compiled ? 1 : 0, e->runtime_supported ? 1 : 0,
                        e->available ? 1 : 0);
                csv_field(f, e->skip_reason);
                fprintf(f, ",%u,%u,", s, t);
                if (br->per_thread[t].cpu >= 0) {
                    fprintf(f, "%d,", br->per_thread[t].cpu);
                } else {
                    fputc(',', f);
                }
                fprintf(f, "%" PRIu64 ",%" PRIu64 ",%.9g,%.9g,%.9g,%" PRIu64 ",%" PRIu64
                           ",%.9g,%.9g,",
                        sm->wall_elapsed_ns, sm->total_bytes, sm->aggregate_gbps,
                        sm->aggregate_gibps, sm->aggregate_bytes_per_sec, ws->elapsed_ns,
                        ws->bytes, gbps, memcat_gbps_to_gibps(gbps));
                if (e->has_scalar_baseline) {
                    fprintf(f, "%.9g,%d,", e->speedup_vs_scalar,
                            e->checksum_matches_scalar ? 1 : 0);
                } else {
                    fputs(",,", f);
                }
                fprintf(f, "0x%016" PRIx64 "\n", e->bench.checksum);
            }
        }
    }
}
