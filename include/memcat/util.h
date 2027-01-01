#ifndef MEMCAT_UTIL_H
#define MEMCAT_UTIL_H

#include "memcat/feature.h"
#include "memcat/memcat.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/*
 * Parse a byte size.  Supported suffixes:
 *   B, K, M, G, T, KiB, MiB, GiB, TiB  -> binary powers of 1024
 *   KB, MB, GB, TB                     -> decimal powers of 1000
 * No suffix means bytes.  Fractional values (e.g. "1.5M") are accepted when
 * the result is a whole number of bytes.  Out-of-range or malformed strings
 * are rejected.
 */
bool memcat_parse_size(const char *text, uint64_t *out, char *err, size_t errlen);

/* Unsigned decimal integer (no sign, no suffix). */
bool memcat_parse_u64(const char *text, uint64_t *out, char *err, size_t errlen);

/* Unsigned integer in [min_value, max_value], formatted into unsigned. */
bool memcat_parse_uint_range(const char *text, uint64_t min_value, uint64_t max_value,
                             unsigned *out, char *err, size_t errlen);

/* Non-negative finite floating point number. */
bool memcat_parse_double(const char *text, double *out, char *err, size_t errlen);

/*
 * Comma-separated list of positive thread counts, e.g. "1,2,4,8,10".
 * Returns a heap-allocated array (caller frees) in the given order.
 */
bool memcat_parse_thread_list(const char *text, unsigned **out, size_t *count,
                              unsigned max_threads, char *err, size_t errlen);

/*
 * Comma-separated list of CPU ids and inclusive ranges, e.g. "0-3,6".
 * Valid ids are 0 .. max_cpu - 1.  Returns a heap-allocated, de-duplicated
 * array preserving order.
 */
bool memcat_parse_affinity_list(const char *text, int **out, size_t *count,
                                unsigned max_cpu, char *err, size_t errlen);

/* Human-readable binary size such as "256 MiB" or "1.5 GiB". */
void memcat_format_bytes(uint64_t bytes, char *buf, size_t buflen);

/* Human-readable binary size followed by the exact byte count. */
void memcat_format_bytes_exact(uint64_t bytes, char *buf, size_t buflen);

/* Human-readable binary size without a space, e.g. "256MiB" (headers). */
void memcat_format_bytes_compact(uint64_t bytes, char *buf, size_t buflen);

/* Write an error message if err != NULL and errlen > 0. */
void memcat_set_error(char *err, size_t errlen, const char *fmt, ...)
#if defined(__GNUC__) || defined(__clang__)
    __attribute__((format(printf, 3, 4)))
#endif
    ;

/* Case-insensitive ASCII string comparison. */
bool memcat_str_ieq(const char *a, const char *b);

/* Trim leading/trailing ASCII whitespace in place; returns pointer into text. */
char *memcat_trim(char *text);

/* Order-dependent checksum fold.  Unlike a plain XOR, folding the same value
 * an even number of times does not cancel to zero. */
static inline uint64_t memcat_checksum_mix(uint64_t acc, uint64_t value)
{
    return ((acc << 1) | (acc >> 63)) ^ value;
}

#endif /* MEMCAT_UTIL_H */
