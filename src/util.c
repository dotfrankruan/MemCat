#include "memcat/feature.h"
#include "memcat/util.h"

#include <ctype.h>
#include <errno.h>
#include <inttypes.h>
#include <limits.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static char *memcat_strdup_local(const char *text)
{
    size_t len = strlen(text) + 1;
    char *copy = (char *)malloc(len);
    if (copy != NULL) {
        memcpy(copy, text, len);
    }
    return copy;
}

void memcat_set_error(char *err, size_t errlen, const char *fmt, ...)
{
    if (err == NULL || errlen == 0) {
        return;
    }
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(err, errlen, fmt, ap);
    va_end(ap);
}

char *memcat_trim(char *text)
{
    while (*text != '\0' && isspace((unsigned char)*text)) {
        text++;
    }
    size_t len = strlen(text);
    while (len > 0 && isspace((unsigned char)text[len - 1])) {
        text[--len] = '\0';
    }
    return text;
}

bool memcat_str_ieq(const char *a, const char *b)
{
    while (*a != '\0' && *b != '\0') {
        if (tolower((unsigned char)*a) != tolower((unsigned char)*b)) {
            return false;
        }
        a++;
        b++;
    }
    return *a == '\0' && *b == '\0';
}

/* ------------------------------------------------------------------------- */
/* Enum names                                                                */
/* ------------------------------------------------------------------------- */

const char *memcat_kernel_name(memcat_kernel_t kernel)
{
    switch (kernel) {
    case MEMCAT_KERNEL_AUTO: return "auto";
    case MEMCAT_KERNEL_NEON: return "neon";
    case MEMCAT_KERNEL_SCALAR: return "scalar";
    case MEMCAT_KERNEL_ASM: return "asm";
    case MEMCAT_KERNEL_SVE: return "sve";
    case MEMCAT_KERNEL_SVE2: return "sve2";
    case MEMCAT_KERNEL_SSE2: return "sse2";
    case MEMCAT_KERNEL_AVX2: return "avx2";
    case MEMCAT_KERNEL_AVX512: return "avx512";
    case MEMCAT_KERNEL_RVV: return "rvv";
    case MEMCAT_KERNEL_VSX: return "vsx";
    case MEMCAT_KERNEL_SSE2_ASM: return "sse2-asm";
    case MEMCAT_KERNEL_AVX2_ASM: return "avx2-asm";
    case MEMCAT_KERNEL_AVX512_ASM: return "avx512-asm";
    case MEMCAT_KERNEL_SVE_ASM: return "sve-asm";
    case MEMCAT_KERNEL_SVE2_ASM: return "sve2-asm";
    case MEMCAT_KERNEL_RVV_ASM: return "rvv-asm";
    case MEMCAT_KERNEL_VSX_ASM: return "vsx-asm";
    case MEMCAT_KERNEL_COUNT: break;
    }
    return "unknown";
}

bool memcat_kernel_parse(const char *text, memcat_kernel_t *out)
{
    if (memcat_str_ieq(text, "auto")) {
        *out = MEMCAT_KERNEL_AUTO;
    } else if (memcat_str_ieq(text, "neon")) {
        *out = MEMCAT_KERNEL_NEON;
    } else if (memcat_str_ieq(text, "scalar")) {
        *out = MEMCAT_KERNEL_SCALAR;
    } else if (memcat_str_ieq(text, "asm") || memcat_str_ieq(text, "assembly")) {
        *out = MEMCAT_KERNEL_ASM;
    } else if (memcat_str_ieq(text, "sve")) {
        *out = MEMCAT_KERNEL_SVE;
    } else if (memcat_str_ieq(text, "sve2")) {
        *out = MEMCAT_KERNEL_SVE2;
    } else if (memcat_str_ieq(text, "sse2")) {
        *out = MEMCAT_KERNEL_SSE2;
    } else if (memcat_str_ieq(text, "avx2")) {
        *out = MEMCAT_KERNEL_AVX2;
    } else if (memcat_str_ieq(text, "avx512") || memcat_str_ieq(text, "avx-512") ||
               memcat_str_ieq(text, "avx512f") || memcat_str_ieq(text, "avx-512f")) {
        *out = MEMCAT_KERNEL_AVX512;
    } else if (memcat_str_ieq(text, "rvv") || memcat_str_ieq(text, "rvv1.0") ||
               memcat_str_ieq(text, "riscv-v")) {
        *out = MEMCAT_KERNEL_RVV;
    } else if (memcat_str_ieq(text, "vsx") || memcat_str_ieq(text, "power-vsx")) {
        *out = MEMCAT_KERNEL_VSX;
    } else if (memcat_str_ieq(text, "sse2-asm")) {
        *out = MEMCAT_KERNEL_SSE2_ASM;
    } else if (memcat_str_ieq(text, "avx2-asm")) {
        *out = MEMCAT_KERNEL_AVX2_ASM;
    } else if (memcat_str_ieq(text, "avx512-asm") || memcat_str_ieq(text, "avx512f-asm")) {
        *out = MEMCAT_KERNEL_AVX512_ASM;
    } else if (memcat_str_ieq(text, "sve-asm")) {
        *out = MEMCAT_KERNEL_SVE_ASM;
    } else if (memcat_str_ieq(text, "sve2-asm")) {
        *out = MEMCAT_KERNEL_SVE2_ASM;
    } else if (memcat_str_ieq(text, "rvv-asm")) {
        *out = MEMCAT_KERNEL_RVV_ASM;
    } else if (memcat_str_ieq(text, "vsx-asm")) {
        *out = MEMCAT_KERNEL_VSX_ASM;
    } else {
        return false;
    }
    return true;
}

const char *memcat_bench_mode_name(memcat_bench_mode mode)
{
    switch (mode) {
    case MEMCAT_BENCH_READ: return "read";
    case MEMCAT_BENCH_WRITE: return "write";
    case MEMCAT_BENCH_COPY: return "copy";
    }
    return "unknown";
}

bool memcat_bench_mode_parse(const char *text, memcat_bench_mode *out)
{
    if (memcat_str_ieq(text, "read")) {
        *out = MEMCAT_BENCH_READ;
    } else if (memcat_str_ieq(text, "write")) {
        *out = MEMCAT_BENCH_WRITE;
    } else if (memcat_str_ieq(text, "copy")) {
        *out = MEMCAT_BENCH_COPY;
    } else {
        return false;
    }
    return true;
}

const char *memcat_run_mode_name(memcat_run_mode mode)
{
    switch (mode) {
    case MEMCAT_RUN_FIXED_SIZE: return "fixed transfer size";
    case MEMCAT_RUN_FIXED_DURATION: return "fixed duration";
    }
    return "unknown";
}

const char *memcat_qos_name(memcat_qos_t qos)
{
    switch (qos) {
    case MEMCAT_QOS_DEFAULT: return "default";
    case MEMCAT_QOS_USER_INTERACTIVE: return "user-interactive";
    case MEMCAT_QOS_USER_INITIATED: return "user-initiated";
    case MEMCAT_QOS_UTILITY: return "utility";
    case MEMCAT_QOS_BACKGROUND: return "background";
    }
    return "unknown";
}

bool memcat_qos_parse(const char *text, memcat_qos_t *out)
{
    if (memcat_str_ieq(text, "default") || memcat_str_ieq(text, "none")) {
        *out = MEMCAT_QOS_DEFAULT;
    } else if (memcat_str_ieq(text, "user-interactive") || memcat_str_ieq(text, "ui")) {
        *out = MEMCAT_QOS_USER_INTERACTIVE;
    } else if (memcat_str_ieq(text, "user-initiated") || memcat_str_ieq(text, "ut")) {
        *out = MEMCAT_QOS_USER_INITIATED;
    } else if (memcat_str_ieq(text, "utility")) {
        *out = MEMCAT_QOS_UTILITY;
    } else if (memcat_str_ieq(text, "background") || memcat_str_ieq(text, "bg")) {
        *out = MEMCAT_QOS_BACKGROUND;
    } else {
        return false;
    }
    return true;
}

const char *memcat_units_name(memcat_units_t units)
{
    switch (units) {
    case MEMCAT_UNITS_GB: return "gb";
    case MEMCAT_UNITS_GIB: return "gib";
    }
    return "unknown";
}

bool memcat_units_parse(const char *text, memcat_units_t *out)
{
    if (memcat_str_ieq(text, "gb") || memcat_str_ieq(text, "gbps") ||
        memcat_str_ieq(text, "decimal")) {
        *out = MEMCAT_UNITS_GB;
    } else if (memcat_str_ieq(text, "gib") || memcat_str_ieq(text, "gibps") ||
               memcat_str_ieq(text, "binary")) {
        *out = MEMCAT_UNITS_GIB;
    } else {
        return false;
    }
    return true;
}

/* ------------------------------------------------------------------------- */
/* Scalar parsers                                                            */
/* ------------------------------------------------------------------------- */

bool memcat_parse_u64(const char *text, uint64_t *out, char *err, size_t errlen)
{
    if (text == NULL) {
        memcat_set_error(err, errlen, "missing integer value");
        return false;
    }
    const char *p = text;
    while (*p != '\0' && isspace((unsigned char)*p)) {
        p++;
    }
    if (*p == '\0') {
        memcat_set_error(err, errlen, "empty integer value");
        return false;
    }
    if (!isdigit((unsigned char)*p)) {
        memcat_set_error(err, errlen, "invalid integer '%s' (expected unsigned decimal digits)", text);
        return false;
    }
    uint64_t value = 0;
    while (isdigit((unsigned char)*p)) {
        unsigned digit = (unsigned)(*p - '0');
        if (value > (UINT64_MAX - digit) / 10u) {
            memcat_set_error(err, errlen, "integer '%s' is out of range", text);
            return false;
        }
        value = value * 10u + digit;
        p++;
    }
    while (*p != '\0' && isspace((unsigned char)*p)) {
        p++;
    }
    if (*p != '\0') {
        memcat_set_error(err, errlen, "invalid integer '%s' (unexpected trailing characters)", text);
        return false;
    }
    *out = value;
    return true;
}

bool memcat_parse_uint_range(const char *text, uint64_t min_value, uint64_t max_value,
                             unsigned *out, char *err, size_t errlen)
{
    uint64_t value = 0;
    if (!memcat_parse_u64(text, &value, err, errlen)) {
        return false;
    }
    if (value < min_value || value > max_value) {
        memcat_set_error(err, errlen, "value %" PRIu64 " is outside the allowed range [%" PRIu64 ", %" PRIu64 "]",
                         value, min_value, max_value);
        return false;
    }
    *out = (unsigned)value;
    return true;
}

bool memcat_parse_double(const char *text, double *out, char *err, size_t errlen)
{
    if (text == NULL) {
        memcat_set_error(err, errlen, "missing number");
        return false;
    }
    const char *p = text;
    while (*p != '\0' && isspace((unsigned char)*p)) {
        p++;
    }
    if (*p == '\0' || *p == '-' || *p == '+') {
        memcat_set_error(err, errlen, "invalid number '%s' (expected non-negative value)", text);
        return false;
    }
    errno = 0;
    char *end = NULL;
    double value = strtod(p, &end);
    if (end == p) {
        memcat_set_error(err, errlen, "invalid number '%s'", text);
        return false;
    }
    while (*end != '\0' && isspace((unsigned char)*end)) {
        end++;
    }
    if (*end != '\0' || errno == ERANGE || !isfinite(value)) {
        memcat_set_error(err, errlen, "invalid number '%s'", text);
        return false;
    }
    *out = value;
    return true;
}

bool memcat_parse_size(const char *text, uint64_t *out, char *err, size_t errlen)
{
    if (text == NULL) {
        memcat_set_error(err, errlen, "missing size");
        return false;
    }
    const char *p = text;
    while (*p != '\0' && isspace((unsigned char)*p)) {
        p++;
    }
    if (*p == '\0' || *p == '-' || *p == '+') {
        memcat_set_error(err, errlen, "invalid size '%s'", text);
        return false;
    }

    /* Mantissa: digits [ . digits ], parsed exactly (no floating point) so that
     * every value up to 2^64 - 1 is accepted and never silently rounded. */
    uint64_t int_part = 0;
    bool int_overflow = false;
    bool saw_digit = false;
    while (isdigit((unsigned char)*p)) {
        saw_digit = true;
        const unsigned digit = (unsigned)(*p - '0');
        if (int_part > (UINT64_MAX - digit) / 10u) {
            int_overflow = true;
        } else {
            int_part = int_part * 10u + digit;
        }
        p++;
    }
    const char *frac_start = p;
    const char *frac_end = p;
    if (*p == '.') {
        p++;
        frac_start = p;
        while (isdigit((unsigned char)*p)) {
            saw_digit = true;
            p++;
        }
        frac_end = p;
    }
    if (!saw_digit) {
        memcat_set_error(err, errlen, "invalid size '%s'", text);
        return false;
    }

    const char *suffix_start = p;
    while (*p != '\0' && !isspace((unsigned char)*p)) {
        p++;
    }
    const char *suffix_end = p;
    while (*p != '\0' && isspace((unsigned char)*p)) {
        p++;
    }
    if (*p != '\0') {
        memcat_set_error(err, errlen, "invalid size '%s'", text);
        return false;
    }

    char suffix[8];
    size_t suffix_len = (size_t)(suffix_end - suffix_start);
    if (suffix_len >= sizeof(suffix)) {
        memcat_set_error(err, errlen, "unknown size suffix in '%s'", text);
        return false;
    }
    for (size_t i = 0; i < suffix_len; i++) {
        suffix[i] = (char)tolower((unsigned char)suffix_start[i]);
    }
    suffix[suffix_len] = '\0';

    uint64_t multiplier = 1;
    if (suffix_len == 0 || strcmp(suffix, "b") == 0) {
        multiplier = 1;
    } else if (strcmp(suffix, "k") == 0 || strcmp(suffix, "kib") == 0) {
        multiplier = 1ULL << 10;
    } else if (strcmp(suffix, "m") == 0 || strcmp(suffix, "mib") == 0) {
        multiplier = 1ULL << 20;
    } else if (strcmp(suffix, "g") == 0 || strcmp(suffix, "gib") == 0) {
        multiplier = 1ULL << 30;
    } else if (strcmp(suffix, "t") == 0 || strcmp(suffix, "tib") == 0) {
        multiplier = 1ULL << 40;
    } else if (strcmp(suffix, "kb") == 0) {
        multiplier = 1000ULL;
    } else if (strcmp(suffix, "mb") == 0) {
        multiplier = 1000000ULL;
    } else if (strcmp(suffix, "gb") == 0) {
        multiplier = 1000000000ULL;
    } else if (strcmp(suffix, "tb") == 0) {
        multiplier = 1000000000000ULL;
    } else {
        memcat_set_error(err, errlen, "unknown size suffix '%s' in '%s' (use B, K/KiB, M/MiB, G/GiB, T/TiB or KB/MB/GB/TB)",
                         suffix, text);
        return false;
    }

    if (int_overflow) {
        memcat_set_error(err, errlen, "size '%s' is out of range", text);
        return false;
    }

    /* Fractional part: digits F over 10^d.  Trailing zeros carry no value. */
    while (frac_end > frac_start && frac_end[-1] == '0') {
        frac_end--;
    }
    uint64_t frac_bytes = 0;
    const size_t frac_digits = (size_t)(frac_end - frac_start);
    if (frac_digits > 0) {
        if (frac_digits > 19) {
            memcat_set_error(err, errlen, "size '%s' has too many fractional digits", text);
            return false;
        }
        uint64_t numerator = 0;
        uint64_t denominator = 1;
        for (const char *q = frac_start; q < frac_end; q++) {
            numerator = numerator * 10u + (uint64_t)(*q - '0');
            denominator *= 10u;
        }
        /* bytes = numerator * multiplier / denominator must be a whole number.
         * Reduce by the gcd so the arithmetic cannot overflow. */
        uint64_t a = multiplier;
        uint64_t b = denominator;
        while (b != 0) {
            const uint64_t t = a % b;
            a = b;
            b = t;
        }
        const uint64_t den = denominator / a;
        if (numerator % den != 0) {
            memcat_set_error(err, errlen, "size '%s' does not resolve to a whole number of bytes",
                             text);
            return false;
        }
        frac_bytes = (numerator / den) * (multiplier / a);
    }

    if (int_part > (UINT64_MAX - frac_bytes) / multiplier) {
        memcat_set_error(err, errlen, "size '%s' is out of range", text);
        return false;
    }
    *out = int_part * multiplier + frac_bytes;
    return true;
}

/* ------------------------------------------------------------------------- */
/* Lists                                                                     */
/* ------------------------------------------------------------------------- */

static bool grow_array(void **items, size_t *capacity, size_t elem_size, size_t needed)
{
    if (needed <= *capacity) {
        return true;
    }
    size_t new_capacity = (*capacity == 0) ? 8 : *capacity * 2;
    while (new_capacity < needed) {
        if (new_capacity > SIZE_MAX / 2) {
            return false;
        }
        new_capacity *= 2;
    }
    if (new_capacity > SIZE_MAX / elem_size) {
        return false;
    }
    void *grown = realloc(*items, new_capacity * elem_size);
    if (grown == NULL) {
        return false;
    }
    *items = grown;
    *capacity = new_capacity;
    return true;
}

bool memcat_parse_thread_list(const char *text, unsigned **out, size_t *count,
                              unsigned max_threads, char *err, size_t errlen)
{
    *out = NULL;
    *count = 0;
    if (text == NULL || *text == '\0') {
        memcat_set_error(err, errlen, "empty thread list (expected e.g. 1,2,4,8)");
        return false;
    }
    char *copy = memcat_strdup_local(text);
    if (copy == NULL) {
        memcat_set_error(err, errlen, "out of memory while parsing thread list");
        return false;
    }
    unsigned *items = NULL;
    size_t used = 0;
    size_t capacity = 0;
    char *cursor = copy;
    bool ok = true;
    for (;;) {
        char *comma = strchr(cursor, ',');
        if (comma != NULL) {
            *comma = '\0';
        }
        char *token = memcat_trim(cursor);
        unsigned value = 0;
        if (*token == '\0') {
            memcat_set_error(err, errlen, "empty entry in thread list '%s'", text);
            ok = false;
        } else if (!memcat_parse_uint_range(token, 1, max_threads, &value, err, errlen)) {
            ok = false;
        } else if (!grow_array((void **)&items, &capacity, sizeof(*items), used + 1)) {
            memcat_set_error(err, errlen, "out of memory while parsing thread list");
            ok = false;
        } else {
            items[used++] = value;
        }
        if (!ok || comma == NULL) {
            break;
        }
        cursor = comma + 1;
    }
    free(copy);
    if (!ok) {
        free(items);
        return false;
    }
    *out = items;
    *count = used;
    return true;
}

bool memcat_parse_affinity_list(const char *text, int **out, size_t *count,
                                unsigned max_cpu, char *err, size_t errlen)
{
    *out = NULL;
    *count = 0;
    if (text == NULL || *text == '\0') {
        memcat_set_error(err, errlen, "empty CPU list (expected e.g. 0-3,6)");
        return false;
    }
    char *copy = memcat_strdup_local(text);
    if (copy == NULL) {
        memcat_set_error(err, errlen, "out of memory while parsing CPU list");
        return false;
    }
    int *items = NULL;
    size_t used = 0;
    size_t capacity = 0;
    char *cursor = copy;
    bool ok = true;
    for (;;) {
        char *comma = strchr(cursor, ',');
        if (comma != NULL) {
            *comma = '\0';
        }
        char *token = memcat_trim(cursor);
        if (*token == '\0') {
            memcat_set_error(err, errlen, "empty entry in CPU list '%s'", text);
            ok = false;
        } else {
            char *dash = strchr(token, '-');
            uint64_t first = 0;
            uint64_t last = 0;
            bool parsed = false;
            if (dash == NULL) {
                parsed = memcat_parse_u64(token, &first, err, errlen);
                last = first;
            } else {
                if (strchr(dash + 1, '-') != NULL) {
                    memcat_set_error(err, errlen, "invalid CPU range '%s'", token);
                } else {
                    *dash = '\0';
                    char *left = memcat_trim(token);
                    char *right = memcat_trim(dash + 1);
                    parsed = memcat_parse_u64(left, &first, err, errlen) &&
                             memcat_parse_u64(right, &last, err, errlen);
                    if (parsed && first > last) {
                        memcat_set_error(err, errlen, "invalid CPU range '%s-%s' (start exceeds end)",
                                         left, right);
                        parsed = false;
                    }
                }
            }
            if (parsed && last >= max_cpu) {
                memcat_set_error(err, errlen, "CPU id %" PRIu64 " is out of range (allowed 0-%u)",
                                 last, max_cpu > 0 ? max_cpu - 1 : 0);
                parsed = false;
            }
            if (parsed) {
                for (uint64_t cpu = first; cpu <= last && ok; cpu++) {
                    bool duplicate = false;
                    for (size_t i = 0; i < used; i++) {
                        if (items[i] == (int)cpu) {
                            duplicate = true;
                            break;
                        }
                    }
                    if (duplicate) {
                        continue;
                    }
                    if (!grow_array((void **)&items, &capacity, sizeof(*items), used + 1)) {
                        memcat_set_error(err, errlen, "out of memory while parsing CPU list");
                        ok = false;
                        break;
                    }
                    items[used++] = (int)cpu;
                }
            }
            if (!parsed) {
                ok = false;
            }
        }
        if (!ok || comma == NULL) {
            break;
        }
        cursor = comma + 1;
    }
    free(copy);
    if (!ok) {
        free(items);
        return false;
    }
    *out = items;
    *count = used;
    return true;
}

/* ------------------------------------------------------------------------- */
/* Formatting                                                                */
/* ------------------------------------------------------------------------- */

void memcat_format_bytes(uint64_t bytes, char *buf, size_t buflen)
{
    static const char *const units[] = { "B", "KiB", "MiB", "GiB", "TiB", "PiB" };
    double value = (double)bytes;
    size_t unit = 0;
    while (value >= 1024.0 && unit + 1 < sizeof(units) / sizeof(units[0])) {
        value /= 1024.0;
        unit++;
    }
    if (unit == 0) {
        snprintf(buf, buflen, "%" PRIu64 " B", bytes);
        return;
    }
    char number[32];
    snprintf(number, sizeof(number), "%.2f", value);
    /* Trim trailing zeros and a trailing decimal point. */
    size_t len = strlen(number);
    while (len > 0 && number[len - 1] == '0') {
        number[--len] = '\0';
    }
    if (len > 0 && number[len - 1] == '.') {
        number[--len] = '\0';
    }
    snprintf(buf, buflen, "%s %s", number, units[unit]);
}

void memcat_format_bytes_exact(uint64_t bytes, char *buf, size_t buflen)
{
    char human[32];
    memcat_format_bytes(bytes, human, sizeof(human));
    snprintf(buf, buflen, "%s (%" PRIu64 " bytes)", human, bytes);
}

void memcat_format_bytes_compact(uint64_t bytes, char *buf, size_t buflen)
{
    static const char *const units[] = { "B", "KiB", "MiB", "GiB", "TiB", "PiB" };
    double value = (double)bytes;
    size_t unit = 0;
    while (value >= 1024.0 && unit + 1 < sizeof(units) / sizeof(units[0])) {
        value /= 1024.0;
        unit++;
    }
    if (unit == 0) {
        snprintf(buf, buflen, "%" PRIu64 "B", bytes);
        return;
    }
    char number[32];
    snprintf(number, sizeof(number), "%.2f", value);
    size_t len = strlen(number);
    while (len > 0 && number[len - 1] == '0') {
        number[--len] = '\0';
    }
    if (len > 0 && number[len - 1] == '.') {
        number[--len] = '\0';
    }
    snprintf(buf, buflen, "%s%s", number, units[unit]);
}
