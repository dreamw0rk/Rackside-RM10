// SPDX-License-Identifier: GPL-2.0
#include "tiles.h"
#undef NDEBUG
#include <assert.h>
#include <stdio.h>
int main(int argc,char **argv) {
    struct text_map m={.sof=1000000000};
    float logits[NX*NY]={0};
    text_select(logits,&m);
    assert(m.count==0 && text_valid(&m,m.sof));
    for(int j=0;j<NY*NX;j++) logits[j]=6;
    text_select(logits,&m);
    assert(m.count==8 && text_valid(&m,m.sof+220000000));
    assert(!text_valid(&m,m.sof+220000001) && !text_valid(&m,m.sof-1));
    m.box[2]=m.box[1];
    assert(!text_valid(&m,m.sof));
    logits[0]=NAN;
    text_select(logits,&m);
    assert(m.count==0);
    for(int i=1;i<argc;i++) {
        FILE *f=fopen(argv[i],"rb");
        assert(f && fread(logits,sizeof(float),NX*NY,f)==NX*NY && fgetc(f)==EOF);
        fclose(f);
        text_select(logits,&m);
        assert(text_valid(&m,m.sof));
        printf("%s %u",argv[i],m.count);
        for(unsigned j=0;j<m.count;j++) {
            struct box b=m.box[j];
            printf(" %u,%u,%u,%u",b.x,b.y,b.w,b.h);
        }
        puts("");
    }
    return 0;
}
