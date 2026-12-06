#ifndef METADATA_H
#define METADATA_H

#include <sys/types.h>
#include "pointer_analysis.h"
#include "metadata_types.h"

struct ChunkMetadata;

typedef struct AllocationGeneration {
    size_t generation;
    void *usable_base;
    size_t requested_size;
    struct ChunkMetadata *chunk;
    struct AllocationGeneration *previous_chunk_binding;
    int creation_event_id;
    int free_event_id; 
    ALLOC_STATE state;
    PointerMetadata pointers[10];
} AllocationGeneration;

extern int current_generation;
extern AllocationGeneration alloc_gens[100];

#endif
