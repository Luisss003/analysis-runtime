#ifndef ARENA_MODEL_H
#define ARENA_MODEL_H

#include <stdint.h>
#include "model-metadata.h"

/**
 * Because the arena could potentially contain an infinite amount of 
 * chunks, we limit the capacity as to keep the metadata on the stack
 */
#define ARENA_CHUNK_CAPACITY 1000
#define ARENA_BIN_COUNT 128
#define ARENA_MIN_CHUNK_SIZE 0x20

typedef struct {
    ChunkMetadata *head;
    ChunkMetadata *tail;
} ArenaBin;

typedef struct ArenaMetadata {
    void *heap_end;
    void *observed_heap_break; //Last sampled process break, NULL until observed
    
    /**
     * Inclusive address bounds of observed arena allocations. These survive
     * top invalidation and reset when the arena is initialized
     * 
     * The purpose of these is, without instrumenting glibc itself, we cannot know
     * the true top chunk address, so the model makes its predictions based on what
     * its seen.
     */
    uintptr_t known_lowest_address;
    uintptr_t known_highest_address;

    void *top_chunk_base;
    size_t top_chunk_size;
    bool top_chunk_known;
    ChunkMetadata *top;

    bool bins_known;
    size_t last_remainder_id;
    ArenaBin unsorted;
    SmallbinMetadata smallbins[SMALLBIN_COUNT];
    ArenaBin largebins[ARENA_BIN_COUNT]; // Indexed as in glibc.
} ArenaMetadata;

extern ArenaMetadata arenaMetadata;

typedef struct {
    ChunkMetadata *allocated;
    ChunkMetadata *predicted_chunk;
    CHUNK_STATE predicted_source;
} ArenaMallocResult;

bool arena_init(ArenaMetadata *arena, bool bins_empty, void *top_base, size_t top_size);
ChunkMetadata *arena_chunk(size_t id);
ChunkMetadata *arena_observe(ArenaMetadata *arena, void *base, size_t size);
void arena_reconcile_observation(ArenaMetadata *arena, void *base, size_t size, int event);
void arena_invalidate(ArenaMetadata *arena, int event);
void arena_invalidate_top(ArenaMetadata *arena, int event);
CHUNK_STATE arena_free(ArenaMetadata *arena, ChunkMetadata *chunk, bool previous_in_use, int event);
ArenaMallocResult arena_malloc(ArenaMetadata *arena, size_t nb, int refill_bin,
    void *observed_base, size_t observed_size, int event);
bool arena_place(ArenaMetadata *arena, ChunkMetadata *chunk, CHUNK_STATE state);
bool arena_unlink(ArenaMetadata *arena, ChunkMetadata *chunk);
int arena_largebin_index(size_t size);
void arena_insert_largebin(ArenaMetadata *arena, ChunkMetadata *chunk);
ChunkMetadata *arena_split(ArenaMetadata *arena, ChunkMetadata *parent, size_t nb,
    CHUNK_STATE remainder_state, int event);
void arena_transition(int event, ChunkMetadata *chunk, CHUNK_STATE from);

#endif
