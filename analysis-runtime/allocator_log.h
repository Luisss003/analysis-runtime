#ifndef ALLOCATOR_LOG_H
#define ALLOCATOR_LOG_H

#include "glibc-model/arena-model.h"

typedef struct {
    size_t predicted_prior_generation; // SIZE_MAX = unknown.
    size_t observed_prior_generation;
    int tcache_bin; // -1 = unknown.
    const char *prediction_result;
    const char *chunk_continuity;
    const char *predicted_source;
    size_t predicted_chunk_id;
    const char *source_prediction;
} AllocationReuseEvent;

typedef struct {
    const char *destination;
    const char *tcache_outcome;
} FreeTransitionEvent;

typedef struct {
    bool known;
    size_t head;
    size_t tail;
} BinSnapshot;

typedef struct {
    BinSnapshot tcache[TCACHE_BIN_COUNT];
    BinSnapshot smallbin[SMALLBIN_COUNT];
    BinSnapshot largebin[ARENA_BIN_COUNT];
    BinSnapshot unsorted;
    size_t next[ARENA_CHUNK_CAPACITY + 1];
    bool top_known;
    void *top_base;
    size_t top_size;
    void *heap_end;
    uintptr_t known_lowest;
    uintptr_t known_highest;
    void *observed_heap_break;
} AllocatorSnapshot;

typedef struct {
    CHUNK_STATE from;
    ChunkMetadata chunk;
} ChunkTransition;

const char *chunk_state_name(CHUNK_STATE state);
void open_allocator_log(void);
void close_allocator_log(void);
void begin_allocator_event(void);
void write_allocator_event(int event, const AllocationGeneration *binding,
    const AllocationReuseEvent *reuse, const FreeTransitionEvent *freed);

#endif
