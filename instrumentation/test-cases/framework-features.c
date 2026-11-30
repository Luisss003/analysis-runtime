#include "analysis-runtime.h"
#include "pointer_analysis.h"
#include <assert.h>
#include <stdint.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>

// Check provenance as well as values: a correct C result alone does not prove
// that the instrumentation propagated metadata to the new pointer location.
#define CHECK_PROVENANCE(pointer, original) do { \
    assert(resolve_metadata(&(pointer), (void *)(pointer)) != NULL); \
    assert(resolve_metadata(&(original), (void *)(original)) != NULL); \
    assert(resolve_metadata(&(pointer), (void *)(pointer))->generation == \
        resolve_metadata(&(original), (void *)(original))->generation); \
} while (0)

// Retain the actual allocation while marking its generation freed. This lets
// us check stale accesses under sanitizers without real use-after-free. A
// second record_malloc deterministically models reuse at the same address.
// Expect mr/mw while live, msr/msw with UNKNOWN after record_free, then
// msr/msw with a numeric Intended_Generation after the simulated reuse.
#define EXERCISE_ACCESSES(type, name, seed) \
    type *name = malloc(4 * sizeof(*name)); \
    assert(name != NULL); \
    *name = (seed); \
    assert(*name == (seed)); \
    name[2] = (seed) + 1; \
    assert(name[2] == (seed) + 1); \
    type *name##_interior = name + 2; \
    CHECK_PROVENANCE(name##_interior, name); \
    assert(*name##_interior == (seed) + 1); \
    record_free(name); \
    *name = (seed) + 2; \
    assert(*name == (seed) + 2); \
    assert(name[2] == (seed) + 1); \
    record_malloc(name, 4 * sizeof(*name), NULL); \
    *name = (seed) + 3; \
    assert(*name == (seed) + 3); \
    *name##_interior = (seed) + 4; \
    assert(*name##_interior == (seed) + 4); \
    assert(name[2] == (seed) + 4)

typedef uint32_t Vector4 __attribute__((vector_size(16)));

int main(void) {
    // Allocation creation, live accesses, and scalar pointer copies.
    int *numbers = malloc(8 * sizeof(*numbers));
    int *other = malloc(8 * sizeof(*other));
    assert(numbers != NULL && other != NULL);
    *numbers = 10;
    *other = 20;
    assert(*numbers == 10 && *other == 20);

    int *alias = numbers;
    CHECK_PROVENANCE(alias, numbers);
    *alias = 11;
    assert(*numbers == 11);
    alias = other;
    CHECK_PROVENANCE(alias, other);
    *alias = 21;
    assert(*other == 21);

    // Pointer casts, void-pointer round trips, arrays, and struct fields.
    void *opaque = numbers;
    int *round_trip = opaque;
    CHECK_PROVENANCE(round_trip, numbers);
    unsigned char *bytes = (unsigned char *)numbers;
    CHECK_PROVENANCE(bytes, numbers);
    *bytes = 1;
    assert(*bytes == 1);
    *numbers = 12;

    int *pointers[2];
    pointers[0] = numbers;
    pointers[1] = other;
    int *from_array = pointers[0];
    CHECK_PROVENANCE(from_array, numbers);
    struct { int *pointer; } holder;
    holder.pointer = other;
    int *from_field = holder.pointer;
    CHECK_PROVENANCE(from_field, other);
    assert(*from_array == 12 && *from_field == 21);

    // Derived pointers, nested GEPs, increment/decrement, and self reassignment.
    int *cursor = numbers + 1;
    CHECK_PROVENANCE(cursor, numbers);
    *cursor = 30;
    cursor++;
    *cursor = 31;
    cursor--;
    assert(*cursor == 30);
    cursor = cursor + 2;
    *cursor = 32;
    cursor = cursor - 1;
    assert(*cursor == 31);
    int *nested = (numbers + 1) + 2;
    CHECK_PROVENANCE(nested, numbers);
    assert(*nested == 32);
    numbers[4] = 33; // Indexed stores retain the base pointer's provenance.
    int *indexed = numbers + 4;
    assert(*indexed == 33);

    volatile int *volatile_alias = numbers;
    CHECK_PROVENANCE(volatile_alias, numbers);
    *volatile_alias = 13;
    assert(*volatile_alias == 13);

    // Integer widths, floating-point accesses, and ordinary atomic loads/stores.
    // Access_Size must be 1, 2, 4, 8, 4, 8, and 4 bytes, respectively.
    EXERCISE_ACCESSES(uint8_t, p8, 1);
    EXERCISE_ACCESSES(uint16_t, p16, 10);
    EXERCISE_ACCESSES(uint32_t, p32, 20);
    EXERCISE_ACCESSES(uint64_t, p64, 30);
    EXERCISE_ACCESSES(float, floats, 40);
    EXERCISE_ACCESSES(double, doubles, 50);
    EXERCISE_ACCESSES(_Atomic(uint32_t), atomics, 60);

    // Fixed-width vector loads/stores have a 16-byte access width.
    Vector4 *vectors = malloc(sizeof(*vectors));
    assert(vectors != NULL);
    *vectors = (Vector4){1, 2, 3, 4};
    Vector4 vector_read = *vectors;
    assert(vector_read[0] == 1 && vector_read[3] == 4);
    record_free(vectors);
    *vectors = (Vector4){5, 6, 7, 8};
    vector_read = *vectors;
    assert(vector_read[0] == 5 && vector_read[3] == 8);
    record_malloc(vectors, sizeof(*vectors), NULL);
    *vectors = (Vector4){9, 10, 11, 12};
    vector_read = *vectors;
    assert(vector_read[0] == 9 && vector_read[3] == 12);

    // Pointer-valued live and stale stores must propagate the stored pointer's
    // provenance independently of the destination allocation's generation.
    int *target = malloc(sizeof(*target));
    int **slot = malloc(sizeof(*slot));
    assert(target != NULL && slot != NULL);
    *target = 70;
    *slot = target;
    int *loaded = *slot;
    CHECK_PROVENANCE(loaded, target);
    assert(*loaded == 70);
    record_free(target);
    *loaded = 71;
    assert(*loaded == 71);

    record_free(slot);
    *slot = target;
    int *stale_copy = *slot;
    CHECK_PROVENANCE(stale_copy, target);
    *stale_copy = 72;
    assert(*stale_copy == 72);

    *slot = numbers + 1;
    int *derived_copy = *slot;
    CHECK_PROVENANCE(derived_copy, numbers);
    assert(*derived_copy == 30);

    // malloc results stored through a dangling pointer need both the stale
    // write event and an association with the newly allocated generation.
    *slot = malloc(sizeof(int));
    int *fresh = *slot;
    assert(fresh != NULL);
    CHECK_PROVENANCE(fresh, *slot);
    *fresh = 73;
    assert(*fresh == 73);
    record_free(fresh);
    *fresh = 74;
    assert(*fresh == 74);

    // Lifecycle diagnostics: fn, fi, mf, mo, and fd. Invoke runtime hooks for
    // errors that would otherwise abort libc or depend on allocator behavior.
    free(NULL);
    int stack_value = 0;
    record_free(&stack_value);
    record_free(numbers + 1);
    record_malloc(NULL, 64, NULL);
    int *overlap = malloc(sizeof(*overlap));
    assert(overlap != NULL);
    record_malloc(overlap, sizeof(*overlap), NULL);
    record_free(overlap);
    record_free(overlap);

    // Each real allocation is released exactly once. Those already marked
    // freed in the analysis also exercise the double-free diagnostic here.
    free(overlap);
    free(fresh);
    free(slot);
    free(target);
    free(vectors);
    free(atomics);
    free(doubles);
    free(floats);
    free(p64);
    free(p32);
    free(p16);
    free(p8);
    free(other);
    free(numbers);

    puts("All supported allocation, provenance, and memory-access checks passed.");
    return 0;
}
