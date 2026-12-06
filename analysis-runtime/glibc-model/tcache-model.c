#include "tcache-model.h"
#include <stdint.h>
#include <string.h>

//This model describes the 64 small tcache bins on x86-64 glibc
#define SIZE_SZ sizeof(size_t)
#define MINSIZE 32
#define MALLOC_ALIGN (2 * SIZE_SZ)
#define MALLOC_ALIGN_MASK (MALLOC_ALIGN - 1)
#define csize2tidx(x) (((x) - MINSIZE) / MALLOC_ALIGN)

TcacheMetadata tcacheMetadata[TCACHE_BIN_COUNT];
static size_t tcache_capacity;

/**
 * Normalize requested allocation size to aligned chunk size. 
 * 
 * Returns 0 if req is too large to be valid chunk size
 */
size_t round_req_size(size_t req) {
    if (req > PTRDIFF_MAX)
        return 0;

    return (req + SIZE_SZ + MALLOC_ALIGN_MASK < MINSIZE
        ? MINSIZE
        : (req + SIZE_SZ + MALLOC_ALIGN_MASK) & ~MALLOC_ALIGN_MASK);
}

/**
 * Given a normalized chunk size, returns corresponding tcache bin index.
 */
bool tcache_bin_index(size_t chunk_size, int *bin_index) {
    if (bin_index == NULL || chunk_size < MINSIZE ||
        chunk_size > MINSIZE + MALLOC_ALIGN * (TCACHE_BIN_COUNT - 1) ||
        (chunk_size & MALLOC_ALIGN_MASK) != 0)
        return false;

    *bin_index = (int)csize2tidx(chunk_size);
    return true;
}

/**
 * Verifies and sets requested tcache capacity, and inits the model by assinging
 * each bin a chunk size size. It also sets whether each bin has a known starting
 * state at the beginning of the modeling.
 */
bool tc_init(size_t capacity, bool initial_bins_empty) {
    if (capacity > TCACHE_CAPACITY)
        return false;

    tcache_capacity = capacity;
    memset(tcacheMetadata, 0, sizeof tcacheMetadata);
    for (int i = 0; i < TCACHE_BIN_COUNT; i++) {
        tcacheMetadata[i].chunk_size = MINSIZE + MALLOC_ALIGN * i;
        tcacheMetadata[i].bin.known = initial_bins_empty;
    }
    return true;
}

bool tc_isFull(const TcacheBin *bin) {
    return bin->count >= tcache_capacity;
}

TcacheResult tcache_add(int bin_index, size_t chunk_id) {
    if (bin_index < 0 || bin_index >= TCACHE_BIN_COUNT)
        return TCACHE_INVALID;

    TcacheBin *bin = &tcacheMetadata[bin_index].bin;
    if (tcache_capacity == 0)
        return TCACHE_FULL;
    if (!bin->known)
        return TCACHE_UNKNOWN;
    if (tc_isFull(bin))
        return TCACHE_FULL;

    bin->chunk_ids[bin->count++] = chunk_id;
    return TCACHE_ADDED;
}

TcacheResult tcache_peek(int bin_index, size_t *chunk_id) {
    if (bin_index < 0 || bin_index >= TCACHE_BIN_COUNT || chunk_id == NULL)
        return TCACHE_INVALID;

    TcacheBin *bin = &tcacheMetadata[bin_index].bin;
    if (tcache_capacity == 0)
        return TCACHE_EMPTY;
    if (!bin->known)
        return TCACHE_UNKNOWN;
    if (bin->count == 0)
        return TCACHE_EMPTY;

    *chunk_id = bin->chunk_ids[bin->count - 1];
    return TCACHE_POPPED;
}

TcacheResult tcache_pop(int bin_index, size_t *chunk_id) {
    TcacheResult result = tcache_peek(bin_index, chunk_id);
    if (result != TCACHE_POPPED)
        return result;

    TcacheBin *bin = &tcacheMetadata[bin_index].bin;
    bin->count--;
    bin->chunk_ids[bin->count] = 0;
    return TCACHE_POPPED;
}

/**
 * This will reset (clear) the existing model's metadata for a specific tcache
 * bin. The reason this would occur is because:
 * 1. A malloc() returns an address we predicted incorrectly
 * 2. We've reached the limit on model's supported tcache capacity, so it's likely
 *   that old metadata is no longer relevant to current state of heap.
 */
void tcache_invalidate(int bin_index) {
    if (bin_index < 0 || bin_index >= TCACHE_BIN_COUNT)
        return;
    memset(&tcacheMetadata[bin_index].bin, 0, sizeof(TcacheBin));
}

void tcache_invalidate_all(void) {
    for (int i = 0; i < TCACHE_BIN_COUNT; i++)
        tcache_invalidate(i);
}
