#ifndef MODEL_METADATA_H
#define MODEL_METADATA_H

#define TCACHE_MAX 

typedef enum CHUNK_ORIGIN {
    MALLOC,
    CALLOC,
    REALLOC,
    MMAP,
    CONSOLIDATED,
    SPLIT,
    UNKNOWN,
} CHUNK_ORIGIN;

//Only applied if chunk is freed
typedef enum FREE_STATE {
    CHUNK_TCACHE,
    CHUNK_UNSORTED_BIN,
    CHUNK_SMALLBIN,
    CHUNK_LARGEBIN,
    CHUNK_TOP,
} FREE_STATE;

//We stop tracking a chunk if it's memory loses its boundaries
typedef enum CHUNK_END {
    CONSOLIDATED,
    SPLIT,
    TOP,
    UNMMAP,
} CHUNK_END; 

typedef struct {
    int id;
    ALLOC_STATE state;
    void *base;
    size_t size; //range = [base, base + size)
    CHUNK_ORIGIN origin;
    CHUNK_STATE chunk_state;
    CHUNK_END end;
    AllocationGeneration *alloc_gen; //Associated allocation generation
} ChunkMetadata ;



#endif