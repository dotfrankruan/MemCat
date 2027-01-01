#ifndef MEMCAT_STATS_H
#define MEMCAT_STATS_H

#include "memcat/feature.h"

#include <stddef.h>

typedef struct {
    double median;
    double min;
    double max;
    double mean;
    double stddev; /* sample standard deviation (n - 1); 0 for n < 2 */
    size_t count;
} memcat_stats;

/*
 * Compute summary statistics over values[0..count-1].  The input array is not
 * modified.  For an empty input, all fields are zero.  The median is the
 * middle value for odd counts and the mean of the two middle values for even
 * counts.  The standard deviation is the sample standard deviation (n - 1
 * denominator), the same convention used by most measurement tools.  If the
 * temporary sort buffer for more than 64 values cannot be allocated, the
 * median is NaN (unknown); the other fields are still valid.
 */
memcat_stats memcat_stats_compute(const double *values, size_t count);

#endif /* MEMCAT_STATS_H */
