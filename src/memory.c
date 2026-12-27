#include "memcat/feature.h"
#include "memcat/memory.h"
#include "memcat/compiler.h"
#include "memcat/kernels.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>

#if MEMCAT_OS_WINDOWS
#include <malloc.h>
#endif

bool memcat_is_power_of_two(size_t value)
{
    return value != 0 && (value & (value - 1)) == 0;
}

int memcat_aligned_alloc(size_t alignment, size_t size, void **out)
{
    *out = NULL;
    if (!memcat_is_power_of_two(alignment) || alignment < sizeof(void *)) {
        return EINVAL;
    }
    if (size == 0) {
        size = 1; /* Always return a freeable, non-NULL pointer. */
    }
#if MEMCAT_OS_WINDOWS
    void *ptr = _aligned_malloc(size, alignment);
    if (ptr == NULL) {
        return ENOMEM;
    }
    *out = ptr;
    return 0;
#else
    void *ptr = NULL;
    int rc = posix_memalign(&ptr, alignment, size);
    if (rc != 0) {
        return rc;
    }
    *out = ptr;
    return 0;
#endif
}

void memcat_aligned_free(void *ptr)
{
#if MEMCAT_OS_WINDOWS
    _aligned_free(ptr);
#else
    free(ptr);
#endif
}

void memcat_init_buffer(void *ptr, size_t size, uint64_t seed)
{
    /*
     * Writing every byte both initializes the buffer with a deterministic
     * non-zero pattern and prefaults every page before timing starts.  The
     * pattern is a byte sequence derived from the seed; it is deliberately not
     * a single repeated byte so zero-page / trivial-pattern effects are
     * avoided.
     */
    uint8_t *bytes = (uint8_t *)ptr;
    uint64_t state = seed ^ 0x9E3779B97F4A7C15ULL;
    size_t offset = 0;
    while (offset + 8 <= size) {
        state += 0x9E3779B97F4A7C15ULL;
        uint64_t z = state;
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
        z = z ^ (z >> 31);
        memcpy(bytes + offset, &z, sizeof(z));
        offset += 8;
    }
    for (size_t i = offset; i < size; i++) {
        bytes[i] = (uint8_t)(seed >> ((i & 7u) * 8u));
    }
    memcat_keep(ptr, size);
}
