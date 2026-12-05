/**
 * Test Case: UAF smallbin with no reuse
 * 
 * Description: This testcase demonstrates a UAF vulnerability where we assume
 * tcache is disabled, meaning a small allocation goes directly into smallbin.
 * 
 * A guard chunk is used to prevent consolidation.
 * 
 * Set glibc tunable `GLIBC_TUNABLES=glibc.malloc.tcache_count=0`
 */

#include "common.h"

int main(void) {
    char *target = malloc(272);
    assert(target != NULL);
    FILL_ALPHABET(target);

    char *guard = malloc(272); 
    assert(guard != NULL);
    free(target);

    char a = target[0];
    char b = target[31];
    char c = target[32];

    assert(a != 'A');
    assert(b != 'e');
    assert(c == 'f');

    return 0;
}

