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
    char *x = (char *)malloc(52);
    assert(x != NULL);

    free(x);

    char *y = (char *)malloc(52);
    assert(y != NULL);

    x[0] = 'A';
    x[15] = 'P';
    x[16] = 'Q';

    assert(x[0] == 'A');
    assert(x[15] == 'P');
    assert(x[16] == 'Q'); 
    return 0;
}