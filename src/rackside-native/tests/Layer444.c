// SPDX-License-Identifier: GPL-3.0-or-later
// Reconstruct the two uncompressed inputs of the offline HD RGB pipeline.
// Compare the measured suffix with both chroma coefficient conventions.
#include "wire.h"
#include <assert.h>
#include <stdio.h>

static uint8_t rgb[FP4*3], base[FN4], matched[FN4], direct[FN4];
static uint8_t suffix[AU_BUDGET4], idr[DETAIL_LIMIT], mask[GRID_BYTES];

int main(void) {
    assert(fread(rgb,1,sizeof(rgb),stdin)==sizeof(rgb));
    size_t len=fread(suffix,1,sizeof(suffix),stdin);
    assert(len>=6 && fgetc(stdin)==EOF && !ferror(stdin));
    assert(!memcmp(suffix,"\0\0\0\1",4));
    uint32_t generation=0;
    size_t n=0;
    assert(read4(suffix+4,len-4,&generation,idr,&n,mask) && generation && n);
    for (int i=0;i<NT4;i++) assert(mask[i/8]&(1<<(i%8)));
    pack4(rgb,base,matched);
    pack4(rgb,NULL,direct);
    assert(fwrite(base,1,FN4,stdout)==FN4);
    assert(fwrite(matched,1,FN4,stdout)==FN4);
    assert(fwrite(direct,1,FN4,stdout)==FN4);
    assert(fwrite(idr,1,n,stdout)==n);
}
