#ifndef MEMCAT_OUTPUT_H
#define MEMCAT_OUTPUT_H

#include "memcat/feature.h"
#include "memcat/bench.h"
#include "memcat/compare.h"
#include "memcat/latency.h"
#include "memcat/memcat.h"
#include "memcat/kernels.h"
#include "memcat/platform.h"
#include "memcat/scale.h"
#include "memcat/sweep.h"

#include <stdbool.h>
#include <stdio.h>

/* ------------------------------------------------------------------------- */
/* Human-readable tables                                                     */
/* ------------------------------------------------------------------------- */

void memcat_print_info_table(FILE *f, const memcat_env *env);
void memcat_print_bench_table(FILE *f, const memcat_bench_result *r, const memcat_env *env,
                              memcat_units_t units);
void memcat_print_latency_table(FILE *f, const memcat_latency_result *r, const memcat_env *env);
void memcat_print_sweep_table(FILE *f, const memcat_sweep_result *r, const memcat_env *env,
                              memcat_units_t units);
void memcat_print_scale_table(FILE *f, const memcat_scale_result *r, const memcat_env *env,
                              memcat_units_t units);
void memcat_print_compare_table(FILE *f, const memcat_compare_result *r, const memcat_env *env,
                                memcat_units_t units);

/* ------------------------------------------------------------------------- */
/* JSON export (schema memcat.v1)                                            */
/* ------------------------------------------------------------------------- */

void memcat_write_info_json(FILE *f, const memcat_env *env);
void memcat_write_bench_json(FILE *f, const memcat_bench_result *r, const memcat_env *env);
void memcat_write_latency_json(FILE *f, const memcat_latency_result *r, const memcat_env *env);
void memcat_write_sweep_json(FILE *f, const memcat_sweep_result *r, const memcat_env *env);
void memcat_write_scale_json(FILE *f, const memcat_scale_result *r, const memcat_env *env);
void memcat_write_compare_json(FILE *f, const memcat_compare_result *r, const memcat_env *env);

/* ------------------------------------------------------------------------- */
/* CSV export (RFC 4180 quoting; metadata columns repeated on every row)     */
/* ------------------------------------------------------------------------- */

void memcat_write_bench_csv(FILE *f, const memcat_bench_result *r, const memcat_env *env);
void memcat_write_latency_csv(FILE *f, const memcat_latency_result *r, const memcat_env *env);
void memcat_write_sweep_csv(FILE *f, const memcat_sweep_result *r, const memcat_env *env);
void memcat_write_scale_csv(FILE *f, const memcat_scale_result *r, const memcat_env *env);
void memcat_write_compare_csv(FILE *f, const memcat_compare_result *r, const memcat_env *env);

#endif /* MEMCAT_OUTPUT_H */
