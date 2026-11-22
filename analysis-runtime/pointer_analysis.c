#include "pointer_analysis.h"
#include "alloc_metadata.h"
#include "event_log.h"
#include <stdlib.h>
#include <stdio.h>
#include <stdint.h>

PointerMetadata ptr_metadata[100];
int id = 0;

// A storage location has one current association. NULL locations represent
// malloc results whose eventual destination is not yet observable; key those
// temporary associations by value instead of treating them as one location.
static PointerMetadata *assign_metadata(int generation, void *value, void *location) {
    PointerMetadata *metadata = NULL;
    for(int i = 0; i < id; i++) {
        if(ptr_metadata[i].location == location &&
            (location != NULL || ptr_metadata[i].points_to == value)) {
            metadata = &ptr_metadata[i];
            break;
        }
    }

    if(metadata == NULL) {
        if((size_t)id >= sizeof ptr_metadata / sizeof ptr_metadata[0]) {
            fprintf(stderr, "Pointer metadata capacity exceeded\n");
            exit(EXIT_FAILURE);
        }
        metadata = &ptr_metadata[id];
        metadata->id = id++;
        metadata->reassign_flag = 0;
    }
    else {
        metadata->reassign_flag = 1;
    }
    metadata->generation = generation;
    metadata->points_to = value;
    metadata->location = location;
    return metadata;
}

void ptr_invalidate(void *location) {
    if(location == NULL) {
        return;
    }
    for(int i = 0; i < id; i++) {
        if(ptr_metadata[i].location == location) {
            ptr_metadata[i].generation = -1;
            ptr_metadata[i].points_to = NULL;
        }
    }
}

PointerMetadata preprocess(AllocationGeneration *gen, void *points_to, void *location) {
    return *assign_metadata(gen->generation, points_to, location);
}

void ptr_shallow_copy(void *orig_location, void *copy_value, void *copy_location) {
    PointerMetadata *orig_ptr = resolve_metadata(orig_location, copy_value);
    if(orig_ptr == NULL) {
        ptr_invalidate(copy_location);
        return;
    }

    // Preserve the source for logging even for self-assignment.
    PointerMetadata original = *orig_ptr;
    PointerMetadata *copy = assign_metadata(original.generation, copy_value, copy_location);
    write_event_log(POINTER_PROVENANCE_PROPOGATION, &original, copy);
}

void ptr_arithmetic(void *src_location, void *src_value, void *derived_value,
    void *dst_location) {
    PointerMetadata *src_metadata = resolve_metadata(src_location, src_value);
    if(src_metadata == NULL) {
        ptr_invalidate(dst_location);
        return;
    }

    PointerMetadata original = *src_metadata;
    PointerMetadata *derived = assign_metadata(original.generation, derived_value, dst_location);
    write_event_log(POINTER_ARITHMETIC, &original, derived);
}

static void log_stale_access(EventType event_type, PointerMetadata *metadata,
    size_t access_size) {
    AllocationGeneration *intended_generation = NULL;
    uintptr_t address = (uintptr_t)metadata->points_to;
    for(int i = current_generation - 1; i >= 0; i--) {
        AllocationGeneration *generation = &alloc_gens[i];
        uintptr_t base = (uintptr_t)generation->usable_base;
        if(generation->state == LIVE && address >= base &&
            address - base < generation->requested_size) {
            intended_generation = generation;
            break;
        }
    }
    StaleAccessEvent stale_access = {
        .intended_generation = intended_generation,
        .access_size = access_size
    };
    write_event_log(event_type, metadata, &stale_access);
}

// Resolve provenance using the base pointer, but log the actual accessed address.
static void mem_access(EventType live_event, EventType stale_event,
    void *pointer_location, void *pointer_value, void *access_address, size_t access_size) {
    PointerMetadata *metadata = resolve_metadata(pointer_location, pointer_value);
    if(metadata == NULL) {
        return;
    }

    PointerMetadata access_metadata = *metadata;
    access_metadata.points_to = access_address;
    ALLOC_STATE state = resolve_state(metadata->generation);
    if(state == LIVE) {
        write_event_log(live_event, &access_metadata, NULL);
    }
    else if(state == FREED) {
        log_stale_access(stale_event, &access_metadata, access_size);
    }
}

void mem_read(void *pointer_location, void *pointer_value, void *access_address,
    size_t read_size) {
    mem_access(MEM_READ, MEM_READ_STALE, pointer_location, pointer_value,
        access_address, read_size);
}

void mem_write(void *pointer_location, void *pointer_value, void *access_address,
    size_t write_size) {
    mem_access(MEM_WRITE, MEM_WRITE_STALE, pointer_location, pointer_value,
        access_address, write_size);
}

PointerMetadata *resolve_metadata(void *location, void *value) {
    for(int i = 0; i < id; i++){
        if(ptr_metadata[i].generation >= 0 && ptr_metadata[i].location == location &&
            ptr_metadata[i].points_to == value){
            return &ptr_metadata[i];
        }
    }
    return NULL;
}

ALLOC_STATE resolve_state(size_t generation){
    for(int i = 0; i < current_generation; i++) {
        if(alloc_gens[i].generation == generation){
            return alloc_gens[i].state;
        }
    }
    return UNKNOWN;
}
