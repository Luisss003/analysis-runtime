#ifndef METADATA_TYPES_H
#define METADATA_TYPES_H

#include <stddef.h>
#include "alloc_metadata.h"

typedef struct  {
    int id;
    int generation; 
    void *points_to; 
    void *location; //The address of where the pointer resides
    int reassign_flag; //Determine if a pointer was reassigned to a new value in its lifetime
} PointerMetadata;


typedef enum ALLOC_STATE {
    UNKNOWN,
    LIVE,
    FREED,
} ALLOC_STATE;


#endif
