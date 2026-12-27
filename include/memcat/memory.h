#ifndef MEMCAT_MEMORY_H
#define MEMCAT_MEMORY_H

#include "memcat/feature.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Aligned allocation via posix_memalign.  Returns 0 on success or an errno. */
int memcat_aligned_alloc(size_t alignment, size_t size, void **out);
void memcat_aligned_free(void *ptr);

bool memcat_is_power_of_two(size_t value);

/*
 * Initialize and prefault a buffer before any timed region.  Every page is
 * touched by writing a non-zero deterministic pattern, so first-touch page
 * faults, zero-page mappings and cold cache lines never occur inside the
 * measurement window.
 */
void memcat_init_buffer(void *ptr, size_t size, uint64_t seed);

#endif /* MEMCAT_MEMORY_H */
