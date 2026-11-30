#include "../analysis-runtime/analysis-runtime.h"
#include "../analysis-runtime/pointer_analysis.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>

// A short walkthrough. Detailed width/type checks and regression cases live
// in test-cases; run them with python3 test-cases/test-stale-writes.py.
int main(void) {
    // 1. Allocate memory, copy pointers, and perform live reads/writes.
    int *p = malloc(4 * sizeof(*p));
    assert(p != NULL);
    p[0] = 10;
    p[1] = 20;
    int *alias = p;
    assert(*alias == 10);

    // Arithmetic and casts keep the original pointer's generation.
    int *cursor = p + 1;
    *cursor = 21;
    cursor++;
    *cursor = 30;
    cursor--;
    assert(*cursor == 21);
    void *untyped = p;
    int *cast = untyped;
    assert(*cast == 10);

    // 2. Model a free without releasing the actual memory. This makes stale
    // accesses safe to execute: both events below have Intended_Generation=UNKNOWN.
    record_free(p);
    assert(p[1] == 21);           // Stale indexed read.
    p[1] = 22;                    // Stale indexed write.

    // Model reuse at the same address, assigning the fresh generation to p.
    // The old alias stays stale and now resolves a numeric intended generation.
    record_malloc(p, 4 * sizeof(*p), &p);
    assert(p[1] == 22);           // Live read through the fresh pointer.
    assert(alias[1] == 22);       // Stale read through the old alias.
    *alias = 11;                  // Stale write, Access_Size=sizeof(int).
    unsigned char *byte = (unsigned char *)alias;
    *byte = 1;                    // Stale write, Access_Size=1.
    assert(*byte == 1);

    // 3. Storing/loading pointers through a heap slot propagates provenance.
    int **slot = malloc(sizeof(*slot));
    assert(slot != NULL);
    *slot = p;
    int *copy = *slot;
    assert(copy[1] == 22);        // copy carries p's live generation.

    record_free(slot);
    *slot = alias;                // Stale pointer-valued write; still propagates.
    copy = *slot;                 // Stale read; copy now carries alias's generation.
    assert(copy[1] == 22);        // Stale indexed read through the copied pointer.

    // 4. Unknown assignments clear provenance; arithmetic restores it from p.
    copy = NULL;
    assert(resolve_metadata(&copy, p) == NULL);
    copy = p + 1;
    assert(*copy == 22);
    alias = p;                    // Reassignment replaces the old association.
    assert(resolve_metadata(&alias, alias)->generation ==
        resolve_metadata(&p, p)->generation);

    // 5. Exercise allocation diagnostics without passing invalid frees to libc.
    free(NULL);                   // FREE_NULL.
    int local = 0;
    record_free(&local);          // FREE_INVALID.
    record_malloc(NULL, 16, NULL); // MALLOC_FAILED.
    record_malloc(p, 4 * sizeof(*p), NULL); // MALLOC_OVERLAP.
    record_free(p);
    record_free(p);               // FREE_DOUBLE.

    // Release each real allocation once, after all simulated stale accesses.
    free(slot);
    free(p);
    puts("Framework walkthrough passed. See event_log.bin for the events.");
    return 0;
}
