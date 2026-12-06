#include "allocator_log.h"
#include "event_log.h"
#include "glibc-model/smallbin_model.h"

#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static int allocator_log_fd = -1;
static bool event_pending;
static AllocatorSnapshot before, after;
static ChunkTransition transitions[2 * ARENA_CHUNK_CAPACITY];
static size_t transition_count;

static char output[4096];
static size_t output_length;

void open_allocator_log(void) {
    allocator_log_fd = open("allocator_log.jsonl", O_WRONLY | O_CREAT | O_TRUNC,
        S_IRUSR | S_IWUSR);
    if (allocator_log_fd == -1) {
        perror("Failed to open allocator log");
        exit(EXIT_FAILURE);
    }
}

void close_allocator_log(void) {
    if (allocator_log_fd != -1) {
        close(allocator_log_fd);
        allocator_log_fd = -1;
    }
}

static void flush_output(void) {
    size_t offset = 0;
    while (offset < output_length) {
        ssize_t written = write(allocator_log_fd, output + offset, output_length - offset);
        if (written < 0 && errno == EINTR)
            continue;
        if (written <= 0) {
            perror("Failed to write allocator log");
            exit(EXIT_FAILURE);
        }
        offset += (size_t)written;
    }
    output_length = 0;
}

static void append(const char *format, ...) {
    va_list args;
    va_list retry;
    va_start(args, format);
    va_copy(retry, args);
    int length = vsnprintf(output + output_length, sizeof output - output_length, format, args);
    va_end(args);
    if (length >= 0 && (size_t)length >= sizeof output - output_length) {
        flush_output();
        length = vsnprintf(output, sizeof output, format, retry);
    }
    va_end(retry);
    if (length < 0 || (size_t)length >= sizeof output - output_length) {
        fprintf(stderr, "Failed to format allocator log\n");
        exit(EXIT_FAILURE);
    }
    output_length += (size_t)length;
}

static void append_address(uintptr_t address) {
    if (address == 0)
        append("null");
    else
        append("\"0x%" PRIxPTR "\"", address);
}

const char *chunk_state_name(CHUNK_STATE state) {
    switch (state) {
    case CHUNK_TCACHE: return "tcache";
    case CHUNK_UNSORTED_BIN: return "unsorted";
    case CHUNK_SMALLBIN: return "smallbin";
    case CHUNK_LARGEBIN: return "largebin";
    case CHUNK_TOP: return "top";
    case CHUNK_ALLOCATED: return "allocated";
    case CHUNK_RETIRED: return "retired";
    default: return "unknown";
    }
}

void arena_transition(int event, ChunkMetadata *chunk, CHUNK_STATE from) {
    if (!event_pending || event < 0 || from == chunk->chunk_state)
        return;
    if (transition_count == sizeof transitions / sizeof transitions[0]) {
        fprintf(stderr, "Chunk transition log capacity exceeded\n");
        exit(EXIT_FAILURE);
    }
    transitions[transition_count++] = (ChunkTransition){from, *chunk};
}

static void add_member(AllocatorSnapshot *snapshot, BinSnapshot *bin, size_t id) {
    size_t entry = id + 1;
    if (bin->tail == 0)
        bin->head = entry;
    else
        snapshot->next[bin->tail] = entry;
    bin->tail = entry;
}

static void capture_list(AllocatorSnapshot *snapshot, BinSnapshot *bin,
    const ArenaBin *list, bool known) {
    bin->known = known;
    for (const ChunkMetadata *chunk = list->head; chunk != NULL; chunk = chunk->bin_next)
        add_member(snapshot, bin, chunk->id);
}

static void capture_allocator(AllocatorSnapshot *snapshot) {
    const ArenaMetadata *arena = &arenaMetadata;
    memset(snapshot, 0, sizeof *snapshot);
    for (int i = 0; i < TCACHE_BIN_COUNT; i++) {
        const TcacheBin *bin = &tcacheMetadata[i].bin;
        snapshot->tcache[i].known = bin->known;
        for (size_t j = bin->count; j > 0; j--)
            add_member(snapshot, &snapshot->tcache[i], bin->chunk_ids[j - 1]);
    }
    for (int i = 0; i < SMALLBIN_COUNT; i++) {
        const SmallbinBin *bin = &arena->smallbins[i].bin;
        snapshot->smallbin[i].known = bin->known;
        int slot = bin->head;
        for (size_t j = 0; j < bin->count; j++) {
            add_member(snapshot, &snapshot->smallbin[i], bin->entries[slot].chunk_id);
            slot = bin->entries[slot].next;
        }
    }
    int first_largebin = arena_largebin_index(SMALLBIN_MIN_LARGE_SIZE);
    int last_largebin = arena_largebin_index(SIZE_MAX);
    for (int i = first_largebin; i <= last_largebin; i++)
        capture_list(snapshot, &snapshot->largebin[i], &arena->largebins[i], arena->bins_known);
    capture_list(snapshot, &snapshot->unsorted, &arena->unsorted, arena->bins_known);

    /* Unknown bins can still have individually classified chunks. The model
       has no list order for this partial membership. */
    const ChunkMetadata *chunk;
    for (size_t id = 0; (chunk = arena_chunk(id)) != NULL; id++) {
        if (chunk->arena != arena)
            continue;
        BinSnapshot *bin = NULL;
        int index;
        if (chunk->chunk_state == CHUNK_SMALLBIN && smallbin_bin_index(chunk->size, &index))
            bin = &snapshot->smallbin[index];
        else if (chunk->chunk_state == CHUNK_LARGEBIN)
            bin = &snapshot->largebin[arena_largebin_index(chunk->size)];
        else if (chunk->chunk_state == CHUNK_UNSORTED_BIN)
            bin = &snapshot->unsorted;
        if (bin != NULL && !bin->known)
            add_member(snapshot, bin, id);
    }
    snapshot->top_known = arena->top_chunk_known;
    snapshot->top_base = arena->top_chunk_base;
    snapshot->top_size = arena->top_chunk_size;
    snapshot->heap_end = arena->heap_end;
    snapshot->known_lowest = arena->known_lowest_address;
    snapshot->known_highest = arena->known_highest_address;
    snapshot->observed_heap_break = arena->observed_heap_break;
}

static bool same_bins(const BinSnapshot *a, const BinSnapshot *b, size_t count) {
    for (size_t i = 0; i < count; i++) {
        if (a[i].known != b[i].known || a[i].head != b[i].head)
            return false;
    }
    return true;
}

static bool same_snapshot(const AllocatorSnapshot *a, const AllocatorSnapshot *b) {
    return a->top_known == b->top_known && a->top_base == b->top_base &&
        a->top_size == b->top_size && a->heap_end == b->heap_end &&
        a->known_lowest == b->known_lowest && a->known_highest == b->known_highest &&
        a->observed_heap_break == b->observed_heap_break &&
        same_bins(&a->unsorted, &b->unsorted, 1) &&
        same_bins(a->tcache, b->tcache, TCACHE_BIN_COUNT) &&
        same_bins(a->smallbin, b->smallbin, SMALLBIN_COUNT) &&
        same_bins(a->largebin, b->largebin, ARENA_BIN_COUNT) &&
        memcmp(a->next, b->next, sizeof a->next) == 0;
}

void begin_allocator_event(void) {
    capture_allocator(&before);
    transition_count = 0;
    event_pending = true;
}

static void append_members(const AllocatorSnapshot *snapshot, const BinSnapshot *bin) {
    append("[");
    for (size_t entry = bin->head; entry != 0; entry = snapshot->next[entry]) {
        if (entry != bin->head)
            append(",");
        append_address((uintptr_t)arena_chunk(entry - 1)->base);
    }
    append("]");
}

static void append_bins(const AllocatorSnapshot *snapshot, const BinSnapshot *bins, size_t count) {
    append("{\"Known\":[");
    const char *separator = "";
    for (size_t i = 0; i < count; i++) {
        if (bins[i].known) {
            append("%s%zu", separator, i);
            separator = ",";
        }
    }
    append("],\"Chunks\":{");
    separator = "";
    for (size_t i = 0; i < count; i++) {
        if (bins[i].head != 0) {
            append("%s\"%zu\":", separator, i);
            append_members(snapshot, &bins[i]);
            separator = ",";
        }
    }
    append("}}");
}

static void append_snapshot(const AllocatorSnapshot *snapshot) {
    append("\"Bins\":{\"tcache\":");
    append_bins(snapshot, snapshot->tcache, TCACHE_BIN_COUNT);
    append(",\"smallbin\":");
    append_bins(snapshot, snapshot->smallbin, SMALLBIN_COUNT);
    append(",\"largebin\":");
    append_bins(snapshot, snapshot->largebin, ARENA_BIN_COUNT);
    append(",\"unsorted\":{\"Known\":%s,\"Chunks\":", snapshot->unsorted.known ? "true" : "false");
    append_members(snapshot, &snapshot->unsorted);
    append("},\"top\":{\"Known\":%s,\"Base\":", snapshot->top_known ? "true" : "false");
    append_address((uintptr_t)snapshot->top_base);
    append(",\"Size\":");
    if (snapshot->top_known)
        append("%zu", snapshot->top_size);
    else
        append("null");
    append(",\"HeapEnd\":");
    append_address((uintptr_t)snapshot->heap_end);
    append(",\"KnownLowestAddress\":");
    append_address(snapshot->known_lowest);
    append(",\"KnownHighestAddress\":");
    append_address(snapshot->known_highest);
    append(",\"ObservedHeapBreak\":");
    append_address((uintptr_t)snapshot->observed_heap_break);
    append("}}");
}

static void append_ids(const size_t *ids, size_t count) {
    for (size_t i = 0; i < count; i++)
        append("%s%zu", i == 0 ? "" : "|", ids[i]);
}

static void append_transitions(void) {
    append(",\"Transitions\":[");
    for (size_t i = 0; i < transition_count; i++) {
        const ChunkTransition *item = &transitions[i];
        const ChunkMetadata *chunk = &item->chunk;
        append("%s{\"ChunkID\":\"%zu\",\"ChunkBase\":\"%p\",\"ChunkSize\":\"%zu\","
            "\"From\":\"%s\",\"To\":\"%s\",\"Parents\":\"", i == 0 ? "" : ",", chunk->id,
            chunk->base, chunk->size, chunk_state_name(item->from), chunk_state_name(chunk->chunk_state));
        append_ids(chunk->parents, chunk->parent_count);
        append("\",\"Children\":\"");
        append_ids(chunk->children, chunk->child_count);
        append("\"}");
    }
    append("]");
}

static void append_optional_id(const char *name, size_t id) {
    if (id == SIZE_MAX)
        append(",\"%s\":\"unknown\"", name);
    else
        append(",\"%s\":\"%zu\"", name, id);
}

static void append_allocation(const ChunkMetadata *chunk, const AllocationReuseEvent *reuse) {
    append(",\"Allocation\":{\"ChunkID\":\"%zu\"", chunk->id);
    if (chunk->size == 0)
        append(",\"ChunkBase\":\"unknown\",\"ChunkSize\":\"unknown\"");
    else
        append(",\"ChunkBase\":\"%p\",\"ChunkSize\":\"%zu\"", chunk->base, chunk->size);
    append_optional_id("TcacheBin", reuse->tcache_bin < 0 ? SIZE_MAX : (size_t)reuse->tcache_bin);
    append_optional_id("PredictedPriorGeneration", reuse->predicted_prior_generation);
    append_optional_id("ObservedPriorGeneration", reuse->observed_prior_generation);
    append_optional_id("PredictedChunkID", reuse->predicted_chunk_id);
    append(",\"TcachePrediction\":\"%s\",\"ChunkContinuity\":\"%s\",\"PredictedSource\":\"%s\","
        "\"SourcePrediction\":\"%s\"}", reuse->prediction_result, reuse->chunk_continuity,
        reuse->predicted_source, reuse->source_prediction);
}

void write_allocator_event(int event, const AllocationGeneration *binding,
    const AllocationReuseEvent *reuse, const FreeTransitionEvent *freed) {
    if (!event_pending)
        return;
    event_pending = false;
    if (event < 0)
        return;
    capture_allocator(&after);
    if (transition_count == 0 && same_snapshot(&before, &after))
        return;

    append("{\"EventID\":%d,\"EventRef\":\"" EVENT_LOG_PATH "#L%zu\",", event, (size_t)event + 1);
    append_snapshot(&after);
    if (reuse != NULL)
        append_allocation(binding->chunk, reuse);
    if (freed != NULL)
        append(",\"Free\":{\"ChunkID\":\"%zu\",\"FreeDestination\":\"%s\",\"FreeTcacheOutcome\":\"%s\"}",
            binding->chunk->id, freed->destination, freed->tcache_outcome);
    append_transitions();
    append("}\n");
    flush_output();
}
