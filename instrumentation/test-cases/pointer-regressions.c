#include "analysis-runtime.h"
#include "event_log.h"
#include "pointer_analysis.h"
#include <assert.h>
#include <stdlib.h>

// Returning a pointer does not currently propagate provenance across calls.
// Keep the same bits while making the assignment's source unknown to the pass.
__attribute__((noinline)) static int *opaque_identity(int *value) {
    return value;
}

int main(void) {
    int *p = malloc(4 * sizeof(*p));
    assert(p != NULL);
    p[1] = 11;

    int before = event_id;
    assert(p[1] == 11);
    assert(event_id == before + 1); // Indexed live read must be logged.
    record_free(p);
    before = event_id;
    assert(p[1] == 11);
    assert(event_id == before + 1); // Indexed stale read, UNKNOWN target.
    record_malloc(p, 4 * sizeof(*p), NULL);
    before = event_id;
    assert(p[1] == 11);
    assert(event_id == before + 1); // Indexed stale read, resolved target.

    // Reusing the same address in the same variable replaces its association;
    // an alias copied beforehand must retain the original freed generation.
    record_free(p);
    int *dangling = p;
    int original_generation = resolve_metadata(&dangling, dangling)->generation;
    int slots = id;
    record_malloc(p, 4 * sizeof(*p), &p);
    assert(id == slots);
    assert(resolve_state(resolve_metadata(&p, p)->generation) == LIVE);
    assert(resolve_metadata(&p, p)->generation != original_generation);
    assert(resolve_metadata(&dangling, dangling)->generation == original_generation);
    assert(p[1] == 11);
    assert(dangling[1] == 11);
    dangling[1] = 12;

    // Replacing a derived pointer with the same address from a live generation
    // must update its provenance, including repeated and self assignments.
    int *derived = dangling + 1;
    assert(resolve_state(resolve_metadata(&derived, derived)->generation) == FREED);
    slots = id;
    derived = p + 1;
    assert(id == slots);
    assert(resolve_metadata(&derived, derived)->generation ==
        resolve_metadata(&p, p)->generation);
    assert(*derived == 12);
    derived++;
    derived--;
    assert(*derived == 12);
    for(int i = 0; i < 150; i++) {
        derived = p + (i % 4);
        assert(id == slots);
    }

    // Unknown assignments invalidate metadata even if the pointer bits match
    // an old association or a temporary malloc result at a NULL location.
    derived = p;
    derived = opaque_identity(p);
    assert(resolve_metadata(&derived, p) == NULL);
    derived = p + 1;
    derived = NULL;
    assert(resolve_metadata(&derived, p + 1) == NULL);
    assert(resolve_metadata(&derived, NULL) == NULL);

    int *unknown = opaque_identity(p + 1);
    derived = p + 1;
    derived = unknown;
    assert(resolve_metadata(&derived, p + 1) == NULL);
    before = event_id;
    *derived = 13;
    assert(*derived == 13);
    assert(event_id == before); // No access should inherit the old generation.

    derived = p + 2;
    derived = unknown + 1;
    assert(resolve_metadata(&derived, p + 2) == NULL);
    derived = p + 1;
    derived = opaque_identity(p) + 1;
    assert(resolve_metadata(&derived, p + 1) == NULL);

    // Failed malloc assignments also clear the previous association.
    derived = p;
    record_malloc(NULL, sizeof(*p), &derived);
    assert(resolve_metadata(&derived, p) == NULL);
    derived = p;
    assert(resolve_metadata(&derived, derived)->generation ==
        resolve_metadata(&p, p)->generation);
    free(p);
    return 0;
}
