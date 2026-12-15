// SPDX-License-Identifier: GPL-2.0
#include "residual.h"
#include <assert.h>
#include <stdlib.h>
#include <string.h>
static uint8_t src[P], base[P/2], aux[P/2], dst[P], plain[P/2];
int main(void) {
    // Exercise every pair, both layouts, both components, including saturation.
    for (int i=0; i<P/2; i++) {
        int j = i/W*2*W+i%W;
        src[j]=(uint8_t)i;
        src[j+W]=(uint8_t)(i>>8);
    }
    split_uv(src,base,aux);
    split_uv(src,plain,NULL);
    assert(memcmp(plain,base,sizeof(base)) == 0);
    join_uv(base,W,aux,W,aux+AH*W,W,dst);
    for (int i=0; i<P/2; i++) {
        int j = i/W*2*W+i%W;
        assert(base[i] == (src[j]+src[j+W]+1)/2);
        assert(src[j] == dst[j] && abs(src[j+W]-dst[j+W]) <= 1);
    }
    return 0;
}
