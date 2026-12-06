#include "arena-model.h"
#include "smallbin_model.h"
#include "tcache-model.h"
#include <stdint.h>

/**
 * glibc 2.44 malloc.c uses indices 2..63 for smallbins and 64..126 for
 * largebins on x86-64. Index 1 is unsorted. 
 */
enum {
    FIRST_SMALLBIN = 2,
    FIRST_LARGEBIN = 64,
    LAST_LARGEBIN = 126,
    MAX_UNSORTED_ITERS = 10000,
};

int arena_largebin_index(size_t size) {
    if ((size >> 6) <= 48)
        return (int)(48 + (size >> 6));
    if ((size >> 9) <= 20)
        return (int)(91 + (size >> 9));
    if ((size >> 12) <= 10)
        return (int)(110 + (size >> 12));
    if ((size >> 15) <= 4)
        return (int)(119 + (size >> 15));
    if ((size >> 18) <= 2)
        return (int)(124 + (size >> 18));
    return LAST_LARGEBIN;
}

void arena_insert_largebin(ArenaMetadata *arena, ChunkMetadata *chunk) {
    ArenaBin *bin = &arena->largebins[arena_largebin_index(chunk->size)];
    ChunkMetadata *next = bin->head;
    while (next != NULL && next->size > chunk->size)
        next = next->bin_next;

    //glibc inserts an equal size after the first member of its size group.
    //The first member represents the size in glibc's nextsize list. 
    if (next != NULL && next->size == chunk->size)
        next = next->bin_next;

    ChunkMetadata *prev = next == NULL ? bin->tail : next->bin_prev;
    chunk->bin_prev = prev;
    chunk->bin_next = next;
    if (prev == NULL)
        bin->head = chunk;
    else
        prev->bin_next = chunk;
    if (next == NULL)
        bin->tail = chunk;
    else
        next->bin_prev = chunk;
}

static ChunkMetadata *smallbin_tail(const ArenaMetadata *arena, int index) {
    const SmallbinBin *bin = &arena->smallbins[index].bin;
    if (bin->tail == SMALLBIN_NO_ENTRY)
        return NULL;
    return arena_chunk(bin->entries[bin->tail].chunk_id);
}

static ChunkMetadata *same_largebin_fit(const ArenaBin *bin, size_t size) {
    ChunkMetadata *best = NULL;
    for (ChunkMetadata *entry = bin->head; entry != NULL && entry->size >= size;
         entry = entry->bin_next) {
        if (best == NULL || entry->size < best->size)
            best = entry;
    }

    /* With duplicates glibc skips the representative of the chosen size. */
    if (best != NULL && best->bin_next != NULL && best->size == best->bin_next->size)
        best = best->bin_next;
    return best;
}

static ChunkMetadata *larger_bin_fit(const ArenaMetadata *arena, int index,
    bool *known) {
    for (int next = index + 1; next <= LAST_LARGEBIN; next++) {
        if (next < FIRST_LARGEBIN) {
            int small_index = next - FIRST_SMALLBIN;
            const SmallbinBin *bin = &arena->smallbins[small_index].bin;
            if (!bin->known) {
                *known = false;
                return NULL;
            }
            if (bin->count != 0)
                return smallbin_tail(arena, small_index);
        } else if (arena->largebins[next].tail != NULL) {
            return arena->largebins[next].tail;
        }
    }
    return NULL;
}

static bool refill_smallbin(ArenaMetadata *arena, int index, int refill_bin,
    int event) {
    if (refill_bin < 0)
        return true;
    if (refill_bin >= TCACHE_BIN_COUNT ||
        tcacheMetadata[refill_bin].chunk_size != arena->smallbins[index].chunk_size)
        return false;

    const TcacheBin *cache = &tcacheMetadata[refill_bin].bin;
    if (!cache->known)
        return false;
    while (!tc_isFull(cache)) {
        ChunkMetadata *chunk = smallbin_tail(arena, index);
        if (chunk == NULL)
            return true;
        if (!arena_unlink(arena, chunk) || tcache_add(refill_bin, chunk->id) != TCACHE_ADDED)
            return false;
        chunk->chunk_state = CHUNK_TCACHE;
        arena_transition(event, chunk, CHUNK_SMALLBIN);
    }
    return true;
}

static void invalidate_tentative_sorting(ArenaMetadata *arena,
    ChunkMetadata *const *sorted, size_t count, int event) {
    //The invalidation discards all list links. Restores the last established
    //state before it records the transitin to unknown. 
    for (size_t i = 0; i < count; i++)
        sorted[i]->chunk_state = CHUNK_UNSORTED_BIN;
    arena_invalidate(arena, event);
}

ArenaMallocResult arena_malloc(ArenaMetadata *arena, size_t nb, int refill_bin,
    void *observed_base, size_t observed_size, int event) {
    ArenaMallocResult result = {.predicted_source = CHUNK_UNKNOWN};
    if (arena == NULL || !arena->bins_known || nb < ARENA_MIN_CHUNK_SIZE ||
        nb % SMALLBIN_WIDTH != 0)
        return result;

    int small_index;
    bool small_request = smallbin_bin_index(nb, &small_index);
    int index = small_request ? small_index + FIRST_SMALLBIN : arena_largebin_index(nb);
    bool exact_smallbin = false;
    bool set_last_remainder = false;
    bool selection_known = true;
    ChunkMetadata *victim = NULL;
    if (small_request) {
        if (!arena->smallbins[small_index].bin.known) {
            arena_invalidate(arena, event);
            return result;
        }
        victim = smallbin_tail(arena, small_index);
        exact_smallbin = victim != NULL;
    }

    ChunkMetadata *sorted[ARENA_CHUNK_CAPACITY];
    size_t sorted_count = 0;
    ChunkMetadata *last_remainder = arena_chunk(arena->last_remainder_id);
    while (victim == NULL && arena->unsorted.tail != NULL &&
           sorted_count < MAX_UNSORTED_ITERS) {
        ChunkMetadata *candidate = arena->unsorted.tail;

        bool use_last_remainder = small_request && candidate == arena->unsorted.head &&
            last_remainder != NULL && candidate->base == last_remainder->base &&
            candidate->size > nb && candidate->size - nb > ARENA_MIN_CHUNK_SIZE;
        if (candidate->size == nb || use_last_remainder) {
            victim = candidate;
            set_last_remainder = use_last_remainder;
            break;
        }

        CHUNK_STATE bin = candidate->size < SMALLBIN_MIN_LARGE_SIZE
            ? CHUNK_SMALLBIN : CHUNK_LARGEBIN;
        if (sorted_count == ARENA_CHUNK_CAPACITY || !arena_unlink(arena, candidate) ||
            !arena_place(arena, candidate, bin)) {
            invalidate_tentative_sorting(arena, sorted, sorted_count, event);
            return result;
        }
        sorted[sorted_count++] = candidate;
    }

    if (victim == NULL && !small_request)
        victim = same_largebin_fit(&arena->largebins[index], nb);
    if (victim == NULL) {
        victim = larger_bin_fit(arena, index, &selection_known);
        set_last_remainder = small_request && victim != NULL;
    }
    if (victim == NULL && selection_known && arena->top_chunk_known &&
        arena->top != NULL && arena->top->size >= nb &&
        arena->top->size - nb >= ARENA_MIN_CHUNK_SIZE)
        victim = arena->top;

    bool split = false;
    if (victim != NULL) {
        result.predicted_chunk = victim;
        result.predicted_source = victim->chunk_state;
        split = victim->size - nb >= ARENA_MIN_CHUNK_SIZE;
        size_t expected_size = split ? nb : victim->size;
        if (observed_base != victim->base || observed_size != expected_size) {
            invalidate_tentative_sorting(arena, sorted, sorted_count, event);
            return result;
        }
    }

    for (size_t i = 0; i < sorted_count; i++)
        arena_transition(event, sorted[i], CHUNK_UNSORTED_BIN);

    if (victim == NULL) {
        if (selection_known)
            arena_invalidate_top(arena, event);
        else
            arena_invalidate(arena, event);
        return result;
    }

    if (split) {
        CHUNK_STATE remainder_state = result.predicted_source == CHUNK_TOP
            ? CHUNK_TOP : CHUNK_UNSORTED_BIN;
        result.allocated = arena_split(arena, victim, nb, remainder_state, event);
        if (result.allocated != NULL && set_last_remainder)
            arena->last_remainder_id = arena->unsorted.head->id;
    } else if (arena_unlink(arena, victim)) {
        victim->chunk_state = CHUNK_ALLOCATED;
        arena_transition(event, victim, result.predicted_source);
        result.allocated = victim;
    }

    if (result.allocated == NULL ||
        (exact_smallbin && !refill_smallbin(arena, small_index, refill_bin, event)))
        arena_invalidate(arena, event);
    return result;
}
