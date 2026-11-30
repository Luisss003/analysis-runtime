#include "analysis-runtime.h"
#include "pointer_analysis.h"
#include <assert.h>
#include <stdint.h>
#include <stdlib.h>

int main(void) {
    // Mark generations freed without releasing memory so sanitizer checks
    // can exercise the analysis without performing actual invalid accesses.
    uint8_t *p8 = malloc(sizeof(*p8));
    *p8 = 0;
    record_free(p8);
    *p8 = 1;

    uint16_t *p16 = malloc(sizeof(*p16));
    record_free(p16);
    *p16 = 2;

    uint32_t *p32 = malloc(4 * sizeof(*p32));
    record_free(p32);
    record_malloc(p32, 4 * sizeof(*p32), NULL);
    p32[2] = 3;
    *p32 = 4;
    volatile uint32_t read_back = *p32;
    assert(read_back == 4);

    uint64_t *p64 = malloc(sizeof(*p64));
    record_free(p64);
    *p64 = 5;

    int *target = malloc(sizeof(*target));
    int **slot = malloc(sizeof(*slot));
    *slot = target;
    int *alias = *slot;
    assert(resolve_metadata(&alias, alias)->generation ==
        resolve_metadata(&target, target)->generation);
    record_free(target);
    *alias = 6;

    // A pointer-valued stale store must both report the access and
    // propagate the stored pointer's provenance to the heap slot.
    record_free(slot);
    *slot = target;
    int *copy = *slot;
    assert(resolve_metadata(&copy, copy)->generation ==
        resolve_metadata(&target, target)->generation);
    *copy = 7;

    // Retain pointer-arithmetic propagation through a dangling destination.
    int *values = malloc(4 * sizeof(*values));
    *slot = values + 1;
    int *derived = *slot;
    assert(resolve_metadata(&derived, derived)->generation ==
        resolve_metadata(&values, values)->generation);
    record_free(values);
    *derived = 8;

    // malloc-result stores need the write check as well as their allocation
    // association, even though they skip ordinary shallow-copy handling.
    *slot = malloc(sizeof(int));
    int *fresh = *slot;
    assert(resolve_metadata(&fresh, fresh)->generation ==
        resolve_metadata(slot, *slot)->generation);
    record_free(fresh);
    *fresh = 9;

    free(fresh);
    free(values);
    free(slot);
    free(target);
    free(p64);
    free(p32);
    free(p16);
    free(p8);
    return 0;
}
