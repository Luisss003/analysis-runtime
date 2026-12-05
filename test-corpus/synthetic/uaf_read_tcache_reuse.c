/**
 * Test Case: Use After Free with no chunk reuse
 * Description: This test case allocates a buffer and fills it with the
 * letters A-Z and a-z. Then it frees the buffer, and the stale pointer
 * with no direct reuse of the original allocation's underlying chunk.
 * 
 * We'll read from the stale pointer to access the [0], [15], and [16] bytes
 * from the stale allocation. This is to highlight tcache's metadata overwritin
 * the first 16 bytes, while the rest of the stale allocation remains untouched.
 * 
 * [15] should always output "Q", while the other 2 may vary in output due to ASLR
 */

#include "common.h"

int main(void){
    assert(configure_tcache_model(true));
    assert(configure_arena_model(true, NULL, 0));
    
    char *x = (char *)malloc(52);
    assert(x != NULL);

    free(x);

    char *y = (char *)malloc(52);
    assert(y != NULL);

    for(int i = 65; i <= 90; i++) {
        y[i - 65] = i;
    }
    for(int i = 97; i <= 122; i++) {
        y[i - 97 + 26] = i;
    }

    char a = x[0];
    char b = x[15];
    char c = x[16];

    assert(a == 'A');
    assert(b == 'P');
    assert(c == 'Q');
    return 0;
}