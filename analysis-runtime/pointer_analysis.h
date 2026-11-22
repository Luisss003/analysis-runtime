#ifndef POINTER_ANALYSIS_H
#define POINTER_ANALYSIS_H

#include <sys/types.h>
#include "metadata_types.h"

struct AllocationGeneration;

extern int id;

PointerMetadata preprocess(struct AllocationGeneration *gen, void *points_to, void *location);
void ptr_shallow_copy(void *orig_location, void *copy_value, void *copy_location);
void ptr_arithmetic(void *src_location, void *src_value, void *derived_value, void *dst_location);
void ptr_invalidate(void *location);

void ptr_aliasing(void *src, void *dst);
void ptr2int(void *ptr);
void int2ptr(int ptr);
void ptr_casting(void *ptr);

// Resolve provenance from pointer_value; log the possibly indexed access_address.
void mem_read(void *pointer_location, void *pointer_value, void *access_address, size_t read_size);
void mem_write(void *pointer_location, void *pointer_value, void *access_address, size_t write_size);

PointerMetadata *resolve_metadata(void *location, void *value);
ALLOC_STATE resolve_state(size_t generation);
#endif
