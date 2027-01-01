#include "memcat/feature.h"
#include "memcat/stats.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

static int compare_double(const void *lhs, const void *rhs)
{
    double a = *(const double *)lhs;
    double b = *(const double *)rhs;
    if (a < b) {
        return -1;
    }
    if (a > b) {
        return 1;
    }
    return 0;
}

memcat_stats memcat_stats_compute(const double *values, size_t count)
{
    memcat_stats stats;
    memset(&stats, 0, sizeof(stats));
    if (values == NULL || count == 0) {
        return stats;
    }

    stats.count = count;
    stats.min = values[0];
    stats.max = values[0];
    double sum = 0.0;
    for (size_t i = 0; i < count; i++) {
        double v = values[i];
        if (v < stats.min) {
            stats.min = v;
        }
        if (v > stats.max) {
            stats.max = v;
        }
        sum += v;
    }
    stats.mean = sum / (double)count;

    if (count > 1) {
        double sq = 0.0;
        for (size_t i = 0; i < count; i++) {
            double d = values[i] - stats.mean;
            sq += d * d;
        }
        stats.stddev = sqrt(sq / (double)(count - 1));
    } else {
        stats.stddev = 0.0;
    }

    double stack_buf[64];
    double *sorted = stack_buf;
    if (count > sizeof(stack_buf) / sizeof(stack_buf[0])) {
        sorted = (double *)malloc(count * sizeof(double));
        if (sorted == NULL) {
            /* The median needs a sorted copy.  Report it as unknown (NaN, which
             * exports write as null) rather than substituting the mean under
             * the "median" label. */
            stats.median = NAN;
            return stats;
        }
    }
    memcpy(sorted, values, count * sizeof(double));
    qsort(sorted, count, sizeof(double), compare_double);
    if ((count & 1u) != 0u) {
        stats.median = sorted[count / 2];
    } else {
        stats.median = 0.5 * (sorted[count / 2 - 1] + sorted[count / 2]);
    }
    if (sorted != stack_buf) {
        free(sorted);
    }
    return stats;
}
