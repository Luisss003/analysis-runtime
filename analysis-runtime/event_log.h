#ifndef EVENT_LOG_H
#define EVENT_LOG_H

#include <stddef.h>
#include <stdint.h>

#define EVENT_LOG_PATH "event_log.bin"

typedef enum  {
    GENERATION_CREATION,
    GENERATION_CREATION_REUSE,
    GENERATION_FREE,
    FREE_NULL,
    FREE_DOUBLE,
    MALLOC_OVERLAP,
    POINTER_PROVENANCE_PROPOGATION,
    MALLOC_FAILED,
    FREE_INVALID,
    POINTER_COPY,
    POINTER_ALLOCATION,
    POINTER_ARITHMETIC,
    MEM_READ_STALE,
    MEM_READ,
    MEM_WRITE_STALE,
    MEM_WRITE
    
} EventType;

// Stale reads and writes pass this context as write_event_log's ptr2 argument.
typedef struct {
    struct AllocationGeneration *intended_generation;
    size_t access_size; // Bytes accessed by the attempted read or write.
} StaleAccessEvent;

int write_event_log(EventType event_type, void *ptr, void *ptr2);
void read_event_log();
void close_event_log(void);
int open_event_log(void);

extern int event_log_fd;
extern int event_id;

#endif 
