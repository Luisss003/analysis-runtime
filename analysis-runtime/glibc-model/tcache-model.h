#ifndef TCACHE_MODEL_H
#define TCACHE_MODEL_H

#include "model-metadata.h"

typedef enum {
    TCACHE_ADDED,
    TCACHE_POPPED,
    TCACHE_FULL,
    TCACHE_EMPTY,
    TCACHE_UNKNOWN,
    TCACHE_INVALID,
    TCACHE_BYPASS,
} TcacheResult;

size_t round_req_size(size_t req);
bool tcache_bin_index(size_t chunk_size, int *bin_index);
bool tc_init(size_t capacity, bool initial_bins_empty);
bool tc_isFull(const TcacheBin *bin);
TcacheResult tcache_add(int bin_index, size_t chunk_id);
TcacheResult tcache_peek(int bin_index, size_t *chunk_id);
TcacheResult tcache_pop(int bin_index, size_t *chunk_id);
void tcache_invalidate(int bin_index);
void tcache_invalidate_all(void);

#endif
