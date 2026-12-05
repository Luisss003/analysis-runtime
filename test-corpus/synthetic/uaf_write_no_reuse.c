/**
 * Test Case: UAF stale read with no chunk reuse
 * Description: This test case allocates a buffer and fills it with the
 * letters A-Z and a-z. Then it frees the buffer, and the stale pointer
 * with no direct reuse of the original allocation's underlying chunk.
 * 
 * Because bytes [0] - [16] are overwritten by tcache metadata, we cannot
 * overwrite them without triggering a crash. Therefore, the first non-metadata
 * byte, [16], is what we will overwrite.
 */

#include "common.h"

int main(void){
    char *arr = (char *)malloc(52);
    assert(arr != NULL);

    for(int i = 65; i <= 90; i++) {
        arr[i - 65] = i;
    }
    for(int i = 97; i <= 122; i++) {
        arr[i - 97 + 26] = i;
    }

    free(arr);

    arr[16] = 'X';
    assert(arr[16] == 'X');
    return 0;
}