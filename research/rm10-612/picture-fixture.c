// SPDX-License-Identifier: GPL-2.0
// Synthetic NV12 only. No capture device is opened.
#define VE_HEVC_MAX_KBPS 60000
#define LAB_RATE 60000
#define LAB_GOP 1
#include "line-common.h"
#include "idr-pair.h"
enum { TOP=448 };
static void emit(const uint8_t *data,int n) {
 CHECK(n>0 && fwrite(&n,4,1,stdout)==1 && fwrite(data,n,1,stdout)==1);
}
int main(void){
 CHECK(getuid()!=0);
 verify_crop(TOP);
 Encoder *a=ve_create(W,TOP,265,TOP*LAB_RATE/H,1),*b=cropped(TOP);
 CHECK(a && b);
 MppBuffer whole=NULL;
 CHECK(!mpp_buffer_get(b->group,&whole,FULL));
 uint8_t *dst=mpp_buffer_get_ptr(whole);
 uint8_t *tmp=malloc(FULL), *oa=malloc(FULL), *ob=malloc(FULL), *out=malloc(FULL);
 CHECK(dst&&tmp&&oa&&ob&&out);
 for(int i=0;i<20;i++){
    CHECK(!mpp_buffer_sync_begin(whole));
    unsigned r=i;
    for(int y=0;y<H*3/2;y++) for(int x=0;x<W;x++) {
        r=r*1664525u+1013904223u;
        int pattern=(x+i*36)/17*11+y/19*23+((x^y^i)&4)*17+(y>=H?((x&1)?74:125):0);
        dst[W*y+x]= i%4==0 ? (y>=H?128:17+i*10) : i%4==2 && y>=406 && y<471 ? r>>24 : (unsigned)pattern;
    }
    snapshot(tmp,dst,0,TOP); CHECK(!mpp_buffer_sync_end(whole));
    int na=ve_frame(a,tmp,W*TOP*3/2,oa,FULL,1), imported=0;
    int nb=ve_frame_dma(b,NULL,FULL,ob,FULL,1,mpp_buffer_get_fd(whole),&imported);
    CHECK(na>0 && nb>0 && imported);
    int n=idr_pair(out,FULL,oa,na,ob,nb);
    CHECK(n>0);
    emit(oa,na); emit(ob,nb); emit(out,n);
 }
 mpp_buffer_put(whole);
 ve_free(a); ve_free(b);
 free(tmp); free(oa); free(ob); free(out);
 return 0;
}
