#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <stdlib.h>
#include <stdint.h>
#include <stdio.h>
#include <sys/stat.h>

#include "event_log.h"
#include "allocator_log.h"

int event_log_fd = -1;
int event_id = 0;

int open_event_log(void) {
    if (event_log_fd != -1)
        return event_log_fd;
    event_log_fd = open(EVENT_LOG_PATH, O_RDWR | O_CREAT | O_TRUNC, S_IRUSR | S_IWUSR);
    if (event_log_fd == -1) {
        perror("Failed to open event log file");
        exit(EXIT_FAILURE);
    }
    open_allocator_log();
    return event_log_fd;
}

void close_event_log(void) {
    if (event_log_fd != -1) {
        close(event_log_fd);
        event_log_fd = -1;
    }
    close_allocator_log();
    event_id = 0;
}

int write_event_log(EventType event_type, void *ptr, void *ptr2){
    if(event_log_fd == -1){
        open_event_log();
    }
    char final_log[1024];
    int written;
    char ptr_str[256] = {0};

    if (event_type == GENERATION_CREATION || event_type == GENERATION_CREATION_REUSE) {
        const AllocationGeneration *alloc_gen = ptr;
        size_t offset = 0;
        int first = 1;

        int ptr_written = snprintf(ptr_str, sizeof(ptr_str), "Pointers=[");
        if (ptr_written < 0 || (size_t)ptr_written >= sizeof(ptr_str))
            exit(0);

        offset += (size_t)ptr_written;

        for (int i = 0; i < 10; i++) {
            void *ptr_local = alloc_gen->pointers[i].location;

            if (ptr_local == NULL)
                continue;

            ptr_written = snprintf(
                ptr_str + offset,
                sizeof(ptr_str) - offset,
                "%s%p",
                first ? "" : ",",
                ptr_local
            );

            if (ptr_written < 0 ||
                (size_t)ptr_written >= sizeof(ptr_str) - offset)
                exit(0);

            offset += (size_t)ptr_written;
            first = 0;
        }

        ptr_written = snprintf(
            ptr_str + offset,
            sizeof(ptr_str) - offset,
            "]"
        );

        if (ptr_written < 0 ||
            (size_t)ptr_written >= sizeof(ptr_str) - offset)
            exit(0);

        written = snprintf(
            final_log,
            sizeof(final_log),
            "[EventType=%s,EventID=%d,GenerationID=%zu,"
            "Base=%p,RequestedSize=%zu,%s]\n",
            event_type == GENERATION_CREATION ? "c" : "r",
            event_id,
            alloc_gen->generation,
            alloc_gen->usable_base,
            alloc_gen->requested_size,
            ptr_str
        );
    }
    else if(event_type == GENERATION_FREE){
        const AllocationGeneration *alloc_gen = ptr;
        written = snprintf(final_log, sizeof final_log,
            "[EventType=f,EventID=%d,GenerationID=%zu,Base=%p,RequestedSize=%zu]\n",
            event_id, alloc_gen->generation, alloc_gen->usable_base, alloc_gen->requested_size);
    }
    else if(event_type == FREE_NULL){
        written = snprintf(final_log, sizeof final_log, "[EventType=fn,EventID=%d]\n",
                    event_id);
    }
    else if(event_type == MALLOC_FAILED){
        written = snprintf(final_log, sizeof final_log, "[EventType=mf,EventID=%d]\n",
                    event_id);
    }
    else if(event_type == FREE_INVALID){
        written = snprintf(final_log, sizeof final_log, "[EventType=fi,EventID=%d]\n",
                    event_id);
    }
    else if(event_type == FREE_DOUBLE){
        written = snprintf(final_log, sizeof final_log, "[EventType=fd,EventID=%d]\n",
                    event_id);
    }
    else if(event_type == MALLOC_OVERLAP){
        written = snprintf(final_log, sizeof final_log, "[EventType=mo,EventID=%d]\n",
                    event_id);
    }
    else if(event_type == POINTER_PROVENANCE_PROPOGATION) {
        PointerMetadata *src = (PointerMetadata *)ptr;
        PointerMetadata *dst = (PointerMetadata *)ptr2;

        written = snprintf(final_log, sizeof final_log, "[EventType=pp,EventID=%d,OriginalPointer=%p,CopyPointer=%p]\n",
            event_id,
            src->location,
            dst->location);
    }
    else if(event_type == POINTER_ARITHMETIC) {
        PointerMetadata *src = (PointerMetadata *)ptr;
        PointerMetadata *dst = (PointerMetadata *)ptr2;

        written = snprintf(final_log, sizeof final_log, "[EventType=pa,EventID=%d,OriginalPointer=%p,DerivedPointer=%p]\n",
            event_id,
            src->points_to,
            dst->points_to);
    }
    else if(event_type == MEM_READ || event_type == MEM_WRITE) {
        PointerMetadata *src = (PointerMetadata *)ptr;
        written = snprintf(final_log, sizeof final_log, "[EventType=%s,EventID=%d,Pointer=%p]\n",
            event_type == MEM_READ ? "mr" : "mw",
            event_id,
            src->points_to);
    }
    else if(event_type == MEM_READ_STALE || event_type == MEM_WRITE_STALE) {
        PointerMetadata *src = (PointerMetadata *)ptr;
        StaleAccessEvent *stale_access = (StaleAccessEvent *)ptr2;
        AllocationGeneration *intended_generation = stale_access->intended_generation;
        char intended_generation_str[32] = "UNKNOWN";
        if(intended_generation != NULL) {
            snprintf(intended_generation_str, sizeof(intended_generation_str), "%zu",
                intended_generation->generation);
        }
        written = snprintf(final_log, sizeof final_log, "[EventType=%s,EventID=%d,Stale_Pointer=%p,Attempted_Generation=%zu,Intended_Generation=%s,Access_Size=%zu]\n",
            event_type == MEM_READ_STALE ? "msr" : "msw",
            event_id,
            src->points_to,
            (size_t)src->generation,
            intended_generation_str,
            stale_access->access_size);
    }
    else{
        fprintf(stderr, "Unknown event type: %d\n", event_type);
        exit(EXIT_FAILURE);
    }

    if (written < 0 || (size_t)written >= sizeof final_log) {
        fprintf(stderr, "Event log formatting failed or was truncated\n");
        exit(EXIT_FAILURE);
    }
    size_t offset = 0;
    while (offset < (size_t)written) {
        ssize_t count = write(event_log_fd, final_log + offset, (size_t)written - offset);
        if (count < 0 && errno == EINTR)
            continue;
        if (count <= 0) {
            perror("Failed to write to event log file");
            exit(EXIT_FAILURE);
        }
        offset += (size_t)count;
    }
    return event_id++;
}
