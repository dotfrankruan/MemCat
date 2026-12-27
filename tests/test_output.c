#include "test_helpers.h"

#include "memcat/bench.h"
#include "memcat/latency.h"
#include "memcat/output.h"
#include "memcat/platform.h"
#include "memcat/scale.h"
#include "memcat/sweep.h"

static char *slurp(FILE *f)
{
    if (fflush(f) != 0) {
        return NULL;
    }
    rewind(f);
    size_t cap = 4096;
    size_t len = 0;
    char *buf = (char *)malloc(cap);
    if (buf == NULL) {
        return NULL;
    }
    for (;;) {
        if (len + 2048 + 1 > cap) {
            cap *= 2;
            char *grown = (char *)realloc(buf, cap);
            if (grown == NULL) {
                free(buf);
                return NULL;
            }
            buf = grown;
        }
        size_t n = fread(buf + len, 1, 2048, f);
        len += n;
        if (n == 0) {
            break;
        }
    }
    buf[len] = '\0';
    return buf;
}

static size_t count_char(const char *text, char c)
{
    size_t n = 0;
    for (; *text != '\0'; text++) {
        if (*text == c) {
            n++;
        }
    }
    return n;
}

static void test_bench_output(void)
{
    memcat_env env;
    memcat_env_collect(&env);

    memcat_bench_config cfg;
    memcat_bench_config_init(&cfg);
    cfg.mode = MEMCAT_BENCH_READ;
    cfg.size_bytes = 64 * 1024;
    cfg.threads = 2;
    cfg.warmup = 0;
    cfg.repeats = 2;
    cfg.kernel = MEMCAT_KERNEL_SCALAR;
    memcat_bench_result res;
    char err[256] = "";
    bool ok = memcat_bench_run(&cfg, &res, err, sizeof(err));
    CHECK_MSG(ok, "bench failed: %s", err);
    if (!ok) {
        return;
    }

    FILE *f = tmpfile();
    CHECK(f != NULL);
    if (f != NULL) {
        memcat_print_bench_table(f, &res, &env, MEMCAT_UNITS_GB);
        char *text = slurp(f);
        CHECK(text != NULL);
        if (text != NULL) {
            CHECK(strstr(text, "Aggregate throughput") != NULL);
            CHECK(strstr(text, "GB/s") != NULL);
            CHECK(strstr(text, "GiB/s") != NULL);
            CHECK(strstr(text, "Per-thread performance") != NULL);
            CHECK(strstr(text, "Per-sample results") != NULL);
            CHECK(strstr(text, "effective application bandwidth") != NULL);
            CHECK(strstr(text, "CLOCK_MONOTONIC_RAW") != NULL);
            CHECK(strstr(text, env.cpu_model) != NULL);
            CHECK(strstr(text, env.compiler) != NULL);
            CHECK(strstr(text, "strict CPU affinity") == NULL ||
                  strstr(text, "not supported on macOS") != NULL);
            /* Two threads -> two per-thread rows between header and next section. */
            CHECK(strstr(text, "Thread") != NULL);
            free(text);
        }
        fclose(f);
    }

    f = tmpfile();
    CHECK(f != NULL);
    if (f != NULL) {
        memcat_write_bench_json(f, &res, &env);
        char *text = slurp(f);
        CHECK(text != NULL);
        if (text != NULL) {
            CHECK(strstr(text, "\"schema\": \"memcat.v1\"") != NULL);
            CHECK(strstr(text, "\"command\": \"read\"") != NULL);
            CHECK(strstr(text, "\"environment\"") != NULL);
            CHECK(strstr(text, "\"cpu_model\"") != NULL);
            CHECK(strstr(text, "\"compiler\"") != NULL);
            CHECK(strstr(text, "\"gbps\"") != NULL);
            CHECK(strstr(text, "\"gibps\"") != NULL);
            CHECK(strstr(text, "\"units\"") != NULL);
            CHECK(strstr(text, "\"bytes_basis\"") != NULL);
            CHECK(strstr(text, "\"per_thread\"") != NULL);
            CHECK(strstr(text, "\"samples\"") != NULL);
            CHECK(strstr(text, "\"checksum\"") != NULL);
            /* No trailing commas before closing braces/brackets. */
            CHECK(strstr(text, ",\n  }") == NULL);
            CHECK(strstr(text, ",\n}") == NULL);
            free(text);
        }
        fclose(f);
    }

    f = tmpfile();
    CHECK(f != NULL);
    if (f != NULL) {
        memcat_write_bench_csv(f, &res, &env);
        char *text = slurp(f);
        CHECK(text != NULL);
        if (text != NULL) {
            CHECK(strstr(text, "tool_version,command,arch,os,cpu_model,compiler") != NULL);
            CHECK(strstr(text, "aggregate_gbps,aggregate_gibps") != NULL);
            CHECK(strstr(text, "thread_gbps,thread_gibps") != NULL);
            /* 2 samples x 2 threads = 4 data rows + 1 header. */
            CHECK_U64(count_char(text, '\n'), 5);
            free(text);
        }
        fclose(f);
    }

    memcat_bench_result_free(&res);
}

static void test_latency_output(void)
{
    memcat_env env;
    memcat_env_collect(&env);
    memcat_latency_config cfg;
    memcat_latency_config_init(&cfg);
    cfg.size_bytes = 8 * 1024;
    cfg.stride_bytes = 64;
    cfg.passes = 1;
    cfg.warmup = 0;
    cfg.repeats = 2;
    memcat_latency_result res;
    char err[256] = "";
    bool ok = memcat_latency_run(&cfg, &res, err, sizeof(err));
    CHECK_MSG(ok, "latency failed: %s", err);
    if (!ok) {
        return;
    }

    FILE *f = tmpfile();
    CHECK(f != NULL);
    if (f != NULL) {
        memcat_print_latency_table(f, &res, &env);
        char *text = slurp(f);
        CHECK(text != NULL);
        if (text != NULL) {
            CHECK(strstr(text, "Latency summary") != NULL);
            CHECK(strstr(text, "Latency (ns)") != NULL);
            CHECK(strstr(text, "Per-sample results") != NULL);
            CHECK(strstr(text, "dependency-chained pointer chase") != NULL);
            CHECK(strstr(text, "single dependency chain") != NULL);
            free(text);
        }
        fclose(f);
    }

    f = tmpfile();
    if (f != NULL) {
        memcat_write_latency_json(f, &res, &env);
        char *text = slurp(f);
        CHECK(text != NULL);
        if (text != NULL) {
            CHECK(strstr(text, "\"command\": \"latency\"") != NULL);
            CHECK(strstr(text, "\"latency_ns\"") != NULL);
            CHECK(strstr(text, "\"nodes\"") != NULL);
            CHECK(strstr(text, "\"stride_bytes\"") != NULL);
            CHECK(strstr(text, "\"seed\"") != NULL);
            CHECK(strstr(text, ",\n  }") == NULL);
            free(text);
        }
        fclose(f);
    }

    f = tmpfile();
    if (f != NULL) {
        memcat_write_latency_csv(f, &res, &env);
        char *text = slurp(f);
        CHECK(text != NULL);
        if (text != NULL) {
            CHECK(strstr(text, "latency_ns") != NULL);
            CHECK(strstr(text, "elapsed_ns") != NULL);
            CHECK_U64(count_char(text, '\n'), 3);
            free(text);
        }
        fclose(f);
    }
    memcat_latency_result_free(&res);
}

static void test_sweep_output(void)
{
    memcat_env env;
    memcat_env_collect(&env);
    memcat_sweep_config cfg;
    memcat_sweep_config_init(&cfg);
    cfg.min_size = 64 * 1024;
    cfg.max_size = 64 * 1024;
    cfg.repeats = 1;
    cfg.warmup = 0;
    cfg.kernel = MEMCAT_KERNEL_SCALAR;
    memcat_sweep_result res;
    char err[256] = "";
    bool ok = memcat_sweep_run(&cfg, &env.cache, &res, err, sizeof(err));
    CHECK_MSG(ok, "sweep failed: %s", err);
    if (!ok) {
        return;
    }

    FILE *f = tmpfile();
    if (f != NULL) {
        memcat_print_sweep_table(f, &res, &env, MEMCAT_UNITS_GB);
        char *text = slurp(f);
        CHECK(text != NULL);
        if (text != NULL) {
            CHECK(strstr(text, "working-set sweep") != NULL);
            CHECK(strstr(text, "Potential transitions") != NULL);
            CHECK(strstr(text, "NOT proof of a specific cache level") != NULL);
            CHECK(strstr(text, "Median") != NULL);
            CHECK(strstr(text, "GB/s") != NULL);
            CHECK(strstr(text, "GiB/s") != NULL);
            free(text);
        }
        fclose(f);
    }

    f = tmpfile();
    if (f != NULL) {
        memcat_write_sweep_json(f, &res, &env);
        char *text = slurp(f);
        CHECK(text != NULL);
        if (text != NULL) {
            CHECK(strstr(text, "\"command\": \"sweep\"") != NULL);
            CHECK(strstr(text, "\"points\"") != NULL);
            CHECK(strstr(text, "\"potential_boundaries\"") != NULL);
            CHECK(strstr(text, "\"transition_heuristic\"") != NULL);
            CHECK(strstr(text, "\"caveat\"") != NULL);
            CHECK(strstr(text, "bandwidth_gbps") != NULL);
            CHECK(strstr(text, "bandwidth_gibps") != NULL);
            CHECK(strstr(text, ",\n  }") == NULL);
            free(text);
        }
        fclose(f);
    }

    f = tmpfile();
    if (f != NULL) {
        memcat_write_sweep_csv(f, &res, &env);
        char *text = slurp(f);
        CHECK(text != NULL);
        if (text != NULL) {
            CHECK(strstr(text, "median_gbps,min_gbps,max_gbps,stddev_gbps,median_gibps") != NULL);
            CHECK(strstr(text, "potential_boundary,near_reported_cache") != NULL);
            CHECK_U64(count_char(text, '\n'), 2);
            free(text);
        }
        fclose(f);
    }
    memcat_sweep_result_free(&res);
}

static void test_scale_output(void)
{
    memcat_env env;
    memcat_env_collect(&env);
    const unsigned counts[] = { 1, 2 };
    memcat_scale_config cfg;
    memcat_scale_config_init(&cfg);
    cfg.size_bytes = 64 * 1024;
    cfg.warmup = 0;
    cfg.repeats = 1;
    cfg.kernel = MEMCAT_KERNEL_SCALAR;
    cfg.thread_counts = counts;
    cfg.thread_count_count = 2;
    memcat_scale_result res;
    char err[256] = "";
    bool ok = memcat_scale_run(&cfg, &res, err, sizeof(err));
    CHECK_MSG(ok, "scale failed: %s", err);
    if (!ok) {
        return;
    }

    FILE *f = tmpfile();
    if (f != NULL) {
        memcat_print_scale_table(f, &res, &env, MEMCAT_UNITS_GB);
        char *text = slurp(f);
        CHECK(text != NULL);
        if (text != NULL) {
            CHECK(strstr(text, "Scaling results") != NULL);
            CHECK(strstr(text, "Speedup") != NULL);
            CHECK(strstr(text, "Efficiency") != NULL);
            CHECK(strstr(text, "GB/s") != NULL);
            CHECK(strstr(text, "GiB/s") != NULL);
            CHECK(strstr(text, "Baseline:") != NULL);
            free(text);
        }
        fclose(f);
    }

    f = tmpfile();
    if (f != NULL) {
        memcat_write_scale_json(f, &res, &env);
        char *text = slurp(f);
        CHECK(text != NULL);
        if (text != NULL) {
            CHECK(strstr(text, "\"command\": \"scale\"") != NULL);
            CHECK(strstr(text, "\"runs\"") != NULL);
            CHECK(strstr(text, "\"speedup\"") != NULL);
            CHECK(strstr(text, "\"efficiency_pct\"") != NULL);
            CHECK(strstr(text, "\"per_thread_summary\"") != NULL);
            CHECK(strstr(text, "\"per_thread\"") != NULL);
            CHECK(strstr(text, ",\n  }") == NULL);
            free(text);
        }
        fclose(f);
    }

    f = tmpfile();
    if (f != NULL) {
        memcat_write_scale_csv(f, &res, &env);
        char *text = slurp(f);
        CHECK(text != NULL);
        if (text != NULL) {
            CHECK(strstr(text, "per_thread_min_gbps,per_thread_median_gbps") != NULL);
            CHECK(strstr(text, "speedup,efficiency_pct") != NULL);
            /* 2 thread counts x 1 repeat = 2 data rows + 1 header. */
            CHECK_U64(count_char(text, '\n'), 3);
            free(text);
        }
        fclose(f);
    }
    memcat_scale_result_free(&res);
}

static void test_escaping_and_info(void)
{
    memcat_env env;
    memcat_env_collect(&env);
    snprintf(env.cpu_model, sizeof(env.cpu_model), "CPU \"X\"\n\\path, rev 2");

    FILE *f = tmpfile();
    CHECK(f != NULL);
    if (f != NULL) {
        memcat_write_info_json(f, &env);
        char *text = slurp(f);
        CHECK(text != NULL);
        if (text != NULL) {
            CHECK(strstr(text, "\"command\": \"info\"") != NULL);
            CHECK(strstr(text, "\"cpu_model\": \"CPU \\\"X\\\"\\n\\\\path, rev 2\"") != NULL);
            CHECK(strstr(text, "\"environment\"") != NULL);
            free(text);
        }
        fclose(f);
    }

    f = tmpfile();
    if (f != NULL) {
        memcat_print_info_table(f, &env);
        char *text = slurp(f);
        CHECK(text != NULL);
        if (text != NULL) {
            CHECK(strstr(text, "environment information") != NULL);
            CHECK(strstr(text, "Cache (OS-reported)") != NULL);
            CHECK(strstr(text, "Timer:") != NULL);
            free(text);
        }
        fclose(f);
    }

    /* CSV quoting of a field containing both a comma and double quotes. */
    memcat_bench_config cfg;
    memcat_bench_config_init(&cfg);
    cfg.size_bytes = 64 * 1024;
    cfg.warmup = 0;
    cfg.kernel = MEMCAT_KERNEL_SCALAR;
    memcat_bench_result res;
    char err[256] = "";
    CHECK(memcat_bench_run(&cfg, &res, err, sizeof(err)));
    snprintf(env.cpu_model, sizeof(env.cpu_model), "CPU \"X\", rev 2");
    f = tmpfile();
    if (f != NULL) {
        memcat_write_bench_csv(f, &res, &env);
        char *text = slurp(f);
        CHECK(text != NULL);
        if (text != NULL) {
            CHECK(strstr(text, "\"CPU \"\"X\"\", rev 2\"") != NULL);
            free(text);
        }
        fclose(f);
    }
    memcat_bench_result_free(&res);
}

int main(void)
{
    RUN_TEST(test_bench_output);
    RUN_TEST(test_latency_output);
    RUN_TEST(test_sweep_output);
    RUN_TEST(test_scale_output);
    RUN_TEST(test_escaping_and_info);
    return TEST_SUMMARY();
}
