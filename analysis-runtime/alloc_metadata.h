#ifndef METADATA_H
#define METADATA_H

#include <sys/types.h>
#include "pointer_analysis.h"
#include "metadata_types.h"


typedef struct AllocationGeneration {
    size_t generation;
    void *usable_base;
    size_t requested_size;
    size_t chunk_size; // Zero when the physical glibc size class is unknown.
    int creation_event_id; //The event ID that created this generation
    int free_event_id; //The event ID that freed this generation 
    ALLOC_STATE state;
    //ChunkMetadata *chunk_meta; //Associated chunk metadata
    PointerMetadata pointers[10];
} AllocationGeneration;

extern int current_generation;
extern AllocationGeneration alloc_gens[100];

#endif
