#ifndef MODEL_METADATA_H
#define MODEL_METADATA_H

#include "../alloc_metadata.h"
#include <stdbool.h>

#define TCACHE_BIN_COUNT 64
#define TCACHE_CAPACITY 16

#define SMALLBIN_COUNT 62
#define SMALLBIN_CAPACITY 400
#define SMALLBIN_MIN_SIZE 0x20
#define SMALLBIN_WIDTH 0x10
#define SMALLBIN_MIN_LARGE_SIZE 0x400
#define SMALLBIN_NO_ENTRY (-1)

typedef enum CHUNK_ORIGIN {
    MALLOC,
    CALLOC,
    REALLOC,
    MMAP,
    CONSOLIDATED,
    SPLIT,
    UNKNOWN_ORIGIN,
} CHUNK_ORIGIN;

typedef enum CHUNK_STATE {
    CHUNK_TCACHE,
    CHUNK_UNSORTED_BIN,
    CHUNK_SMALLBIN,
    CHUNK_LARGEBIN,
    CHUNK_TOP,
    CHUNK_UNKNOWN,
    CHUNK_ALLOCATED,
    CHUNK_RETIRED,
} CHUNK_STATE;

typedef enum CHUNK_END {
    CONSOLIDATED_END,
    SPLIT_END,
    TOP,
    UNMMAP,
    UNKNOWN_END,
} CHUNK_END; 

struct ArenaMetadata;

typedef struct ChunkMetadata {
    size_t id;
    void *base; //NULL when the physical range is unknown.
    size_t size;
    CHUNK_ORIGIN chunk_origin;
    CHUNK_STATE chunk_state;
    CHUNK_END end;
    struct ArenaMetadata *arena;
    struct ChunkMetadata *bin_prev;
    struct ChunkMetadata *bin_next;
    size_t parents[3];
    size_t parent_count;
    size_t children[2];
    size_t child_count;
    int created_event_id;
    int ended_event_id;
    AllocationGeneration *last_binding;
} ChunkMetadata;

typedef struct {
    size_t chunk_ids[TCACHE_CAPACITY];
    size_t count;
    bool known;
} TcacheBin;

typedef struct {
    size_t chunk_size;
    TcacheBin bin;
} TcacheMetadata;

typedef struct {
    size_t chunk_id;
    int next;
    int prev;
} SmallbinEntry;

typedef struct {
    SmallbinEntry entries[SMALLBIN_CAPACITY];
    size_t count;
    int head;
    int tail; 
    bool known;
} SmallbinBin;

typedef struct {
    size_t chunk_size;
    SmallbinBin bin;
} SmallbinMetadata;


extern TcacheMetadata tcacheMetadata[TCACHE_BIN_COUNT];
#endif
