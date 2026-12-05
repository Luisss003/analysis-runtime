#include "arena-model.h"
#include "smallbin_model.h"

#include <stdint.h>
#include <string.h>

ArenaMetadata arenaMetadata;
static ChunkMetadata chunks[ARENA_CHUNK_CAPACITY];
static size_t chunk_count;

//Ensures that given chunk address and size are valid before
//attempting to track it.
static bool valid_range(void *base, size_t size) {
    return base != NULL && (uintptr_t)base % SMALLBIN_WIDTH == 0 &&
        size >= ARENA_MIN_CHUNK_SIZE && size % SMALLBIN_WIDTH == 0 &&
        size <= UINTPTR_MAX - (uintptr_t)base;
}

static uintptr_t chunk_end(const ChunkMetadata *chunk) {
    return (uintptr_t)chunk->base + chunk->size;
}

//Gives a best estimate in regard to the heap range for the process
//by logging the earliest heap address returned by malloc + 
//the address returned by the newest, non-reused allocation
static void record_observed_range(ArenaMetadata *arena, const ChunkMetadata *chunk) {
    uintptr_t lowest = (uintptr_t)chunk->base;
    uintptr_t highest = chunk_end(chunk) - 1;
    if (arena->known_lowest_address == 0 || lowest < arena->known_lowest_address)
        arena->known_lowest_address = lowest;
    if (highest > arena->known_highest_address)
        arena->known_highest_address = highest;
}

// Appends new chunk metadata entry 
static ChunkMetadata *new_chunk(ArenaMetadata *arena, void *base, size_t size,
    CHUNK_ORIGIN origin, int event) {
    if (chunk_count == ARENA_CHUNK_CAPACITY)
        return NULL;

    ChunkMetadata *chunk = &chunks[chunk_count];
    *chunk = (ChunkMetadata){
        .id = chunk_count++,
        .base = base,
        .size = size,
        .arena = arena,
        .chunk_origin = origin,
        .chunk_state = CHUNK_UNKNOWN,
        .end = UNKNOWN_END,
        .created_event_id = event,
        .ended_event_id = -1,
    };
    return chunk;
}

ChunkMetadata *arena_chunk(size_t id) {
    return id < chunk_count ? &chunks[id] : NULL;
}

static void set_top(ArenaMetadata *arena, ChunkMetadata *chunk) {
    arena->top = chunk;
    arena->top_chunk_known = chunk != NULL;
    arena->top_chunk_base = chunk == NULL ? NULL : chunk->base;
    arena->top_chunk_size = chunk == NULL ? 0 : chunk->size;
    arena->heap_end = chunk == NULL ? NULL : (void *)chunk_end(chunk);
}

bool arena_init(ArenaMetadata *arena, bool bins_empty, void *top_base, size_t top_size) {
    if (arena == NULL || ((top_base != NULL || top_size != 0) &&
        (!valid_range(top_base, top_size) || chunk_count == ARENA_CHUNK_CAPACITY)))
        return false;

    for (size_t i = 0; i < chunk_count; i++) {
        if (chunks[i].arena == arena)
            chunks[i].chunk_state = CHUNK_RETIRED;
    }
    memset(arena, 0, sizeof *arena);
    sb_init(arena, bins_empty);
    arena->bins_known = bins_empty;
    arena->last_remainder_id = SIZE_MAX;
    if (top_base != NULL) {
        ChunkMetadata *top = new_chunk(arena, top_base, top_size, UNKNOWN_ORIGIN, -1);
        top->chunk_state = CHUNK_TOP;
        set_top(arena, top);
    }
    return true;
}

ChunkMetadata *arena_observe(ArenaMetadata *arena, void *base, size_t size) {
    if (!valid_range(base, size)) {
        base = NULL;
        size = 0;
        arena = NULL;
    }
    ChunkMetadata *chunk = new_chunk(arena, base, size, MALLOC, -1);
    if (chunk != NULL) {
        chunk->chunk_state = CHUNK_ALLOCATED;
        if (arena != NULL)
            record_observed_range(arena, chunk);
    }
    return chunk;
}

static bool is_binned(CHUNK_STATE state) {
    return state == CHUNK_SMALLBIN || state == CHUNK_UNSORTED_BIN || state == CHUNK_LARGEBIN;
}

static void link_head(ArenaBin *bin, ChunkMetadata *chunk) {
    chunk->bin_prev = NULL;
    chunk->bin_next = bin->head;
    if (bin->head != NULL)
        bin->head->bin_prev = chunk;
    else
        bin->tail = chunk;
    bin->head = chunk;
}

bool arena_place(ArenaMetadata *arena, ChunkMetadata *chunk, CHUNK_STATE state) {
    int index;
    if (chunk->arena != arena)
        return false;
    if (state == CHUNK_SMALLBIN) {
        if (!smallbin_bin_index(chunk->size, &index))
            return false;
        if (arena->smallbins[index].bin.known) {
            SmallbinResult result = smallbin_add(arena, index, chunk->id);
            if (result != SMALLBIN_ADDED && result != SMALLBIN_FULL)
                return false;
        }
    } else if (state == CHUNK_UNSORTED_BIN) {
        if (arena->bins_known)
            link_head(&arena->unsorted, chunk);
    } else if (state == CHUNK_LARGEBIN) {
        if (arena->bins_known)
            arena_insert_largebin(arena, chunk);
    } else if (state == CHUNK_TOP) {
        if (arena->top != NULL)
            return false;
        set_top(arena, chunk);
    } else {
        return false;
    }
    chunk->chunk_state = state;
    return true;
}

bool arena_unlink(ArenaMetadata *arena, ChunkMetadata *chunk) {
    if (chunk->arena != arena)
        return false;
    if (chunk->chunk_state == CHUNK_TOP) {
        if (arena->top != chunk)
            return false;
        set_top(arena, NULL);
        return true;
    }
    if (chunk->chunk_state == CHUNK_SMALLBIN) {
        int index;
        return smallbin_bin_index(chunk->size, &index) &&
            (!arena->smallbins[index].bin.known ||
             smallbin_unlink(arena, index, chunk->id) == SMALLBIN_UNLINKED);
    }
    if (chunk->chunk_state != CHUNK_UNSORTED_BIN && chunk->chunk_state != CHUNK_LARGEBIN)
        return false;
    if (!arena->bins_known)
        return true;

    ArenaBin *bin = chunk->chunk_state == CHUNK_UNSORTED_BIN ? &arena->unsorted :
        &arena->largebins[arena_largebin_index(chunk->size)];
    if (chunk->bin_prev != NULL)
        chunk->bin_prev->bin_next = chunk->bin_next;
    else if (bin->head == chunk)
        bin->head = chunk->bin_next;
    else
        return false;

    if (chunk->bin_next != NULL)
        chunk->bin_next->bin_prev = chunk->bin_prev;
    else
        bin->tail = chunk->bin_prev;
    chunk->bin_prev = NULL;
    chunk->bin_next = NULL;
    return true;
}

static void mark_unknown(ChunkMetadata *chunk, int event) {
    CHUNK_STATE from = chunk->chunk_state;
    chunk->bin_prev = NULL;
    chunk->bin_next = NULL;
    chunk->chunk_state = CHUNK_UNKNOWN;
    arena_transition(event, chunk, from);
}

void arena_invalidate_top(ArenaMetadata *arena, int event) {
    if (arena->top != NULL)
        mark_unknown(arena->top, event);
    set_top(arena, NULL);
}

void arena_invalidate(ArenaMetadata *arena, int event) {
    arena_invalidate_top(arena, event);
    for (size_t i = 0; i < chunk_count; i++) {
        if (chunks[i].arena == arena && is_binned(chunks[i].chunk_state))
            mark_unknown(&chunks[i], event);
    }
    if (arena->bins_known)
        smallbin_invalidate_all(arena);
    arena->bins_known = false;
    arena->unsorted = (ArenaBin){0};
    memset(arena->largebins, 0, sizeof arena->largebins);
    arena->last_remainder_id = SIZE_MAX;
}

static void retire(ChunkMetadata *chunk, CHUNK_END reason, int event) {
    CHUNK_STATE from = chunk->chunk_state;
    chunk->chunk_state = CHUNK_RETIRED;
    chunk->end = reason;
    chunk->ended_event_id = event;
    arena_transition(event, chunk, from);
}

void arena_reconcile_observation(ArenaMetadata *arena, void *base, size_t size, int event) {
    uintptr_t start = (uintptr_t)base;
    if (!valid_range(base, size))
        return;
    for (size_t i = 0; i < chunk_count; i++) {
        ChunkMetadata *chunk = &chunks[i];
        if (chunk->arena != arena || chunk->chunk_state == CHUNK_ALLOCATED ||
            chunk->chunk_state == CHUNK_RETIRED ||
            chunk_end(chunk) <= start || (uintptr_t)chunk->base >= start + size)
            continue;

        if (is_binned(chunk->chunk_state))
            arena_invalidate(arena, event);
        if (chunk == arena->top)
            arena_invalidate_top(arena, event);
        retire(chunk, UNKNOWN_END, event);
    }
}

static void record_parent(ChunkMetadata *child, ChunkMetadata *parent) {
    child->parents[child->parent_count++] = parent->id;
    parent->children[parent->child_count++] = child->id;
}

ChunkMetadata *arena_split(ArenaMetadata *arena, ChunkMetadata *parent, size_t nb,
    CHUNK_STATE remainder_state, int event) {
    if (chunk_count > ARENA_CHUNK_CAPACITY - 2 ||
        nb < ARENA_MIN_CHUNK_SIZE || nb % SMALLBIN_WIDTH != 0 ||
        nb > parent->size || parent->size - nb < ARENA_MIN_CHUNK_SIZE ||
        remainder_state != (parent->chunk_state == CHUNK_TOP ? CHUNK_TOP : CHUNK_UNSORTED_BIN) ||
        !arena_unlink(arena, parent))
        return NULL;

    ChunkMetadata *allocated = new_chunk(arena, parent->base, nb, SPLIT, event);
    ChunkMetadata *remainder = new_chunk(arena, (void *)((uintptr_t)parent->base + nb),
        parent->size - nb, SPLIT, event);
    record_parent(allocated, parent);
    record_parent(remainder, parent);
    retire(parent, SPLIT_END, event);
    allocated->chunk_state = CHUNK_ALLOCATED;
    record_observed_range(arena, allocated);
    arena_place(arena, remainder, remainder_state);
    arena_transition(event, allocated, CHUNK_UNKNOWN);
    arena_transition(event, remainder, CHUNK_UNKNOWN);
    return allocated;
}

CHUNK_STATE arena_free(ArenaMetadata *arena, ChunkMetadata *chunk, bool previous_in_use, int event) {
    if (arena == NULL || chunk == NULL || chunk->arena != arena ||
        chunk->chunk_state != CHUNK_ALLOCATED || !valid_range(chunk->base, chunk->size))
        return CHUNK_UNKNOWN;

    /* The live header supplied PREV_INUSE; the model supplies the successor's
       physical extent and distinguishes regular free neighbors from tcache.
    */
    ChunkMetadata *previous = NULL;
    ChunkMetadata *next = NULL;
    for (size_t i = 0; i < chunk_count; i++) {
        ChunkMetadata *other = &chunks[i];
        if (other == chunk || other->arena != arena || other->chunk_state == CHUNK_RETIRED ||
            other->chunk_state == CHUNK_UNKNOWN)
            continue;
        if (chunk_end(other) == (uintptr_t)chunk->base && is_binned(other->chunk_state))
            previous = other;
        if ((uintptr_t)other->base == chunk_end(chunk))
            next = other;
    }

    if (previous_in_use != (previous == NULL) || next == NULL) {
        arena_invalidate(arena, event);
        mark_unknown(chunk, event);
        return CHUNK_UNKNOWN;
    }

    bool absorb_top = next == arena->top;
    ChunkMetadata *following = is_binned(next->chunk_state) || absorb_top ? next : NULL;
    ChunkMetadata *result = chunk;
    if (previous != NULL || following != NULL) {
        if (chunk_count == ARENA_CHUNK_CAPACITY ||
            (previous != NULL && !arena_unlink(arena, previous)) ||
            (following != NULL && !arena_unlink(arena, following))) {
            arena_invalidate(arena, event);
            mark_unknown(chunk, event);
            return CHUNK_UNKNOWN;
        }
        result = new_chunk(arena, previous == NULL ? chunk->base : previous->base,
            chunk->size + (previous == NULL ? 0 : previous->size) +
            (following == NULL ? 0 : following->size), CONSOLIDATED, event);
        ChunkMetadata *parents[] = {previous, chunk, following};
        for (size_t i = 0; i < sizeof parents / sizeof parents[0]; i++) {
            if (parents[i] == NULL)
                continue;
            record_parent(result, parents[i]);
            retire(parents[i], CONSOLIDATED_END, event);
        }
    }

    CHUNK_STATE destination = CHUNK_TOP;
    if (!absorb_top)
        destination = result->size < SMALLBIN_MIN_LARGE_SIZE ? CHUNK_SMALLBIN : CHUNK_UNSORTED_BIN;
    CHUNK_STATE from = result->chunk_state;
    if (!arena_place(arena, result, destination)) {
        arena_invalidate(arena, event);
        mark_unknown(result, event);
        return CHUNK_UNKNOWN;
    }
    arena_transition(event, result, from);
    return destination;
}
