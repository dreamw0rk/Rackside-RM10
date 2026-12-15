// SPDX-License-Identifier: GPL-3.0-or-later
// Measure the recorded chart with the same hardware decode/attachment as the app.
// Ignore the original RGB test's 20 disturbed lines, last row and motion patch.
#import "RM10Color.h"
#include <assert.h>
#include <stdio.h>
#include <math.h>
#include <unistd.h>
static uint8_t rgb[3*FP4],au[2*FP4+SEI_LIMIT];
static Decoder main_track;
static void score(CVPixelBufferRef p){
    CVPixelBufferRef uv=(CVPixelBufferRef)CVBufferCopyAttachment(p,RM10Plane,NULL);
    assert(uv);
    assert(!CVPixelBufferLockBaseAddress(p,kCVPixelBufferLock_ReadOnly));
    assert(!CVPixelBufferLockBaseAddress(uv,kCVPixelBufferLock_ReadOnly));
    double base[3]={0},enh[3]={0},count[3]={0};
    for(int y=20;y<1079;y++){
        int k=y<86?0:(y>=994?1:2);
        const uint8_t *ref=(uint8_t*)CVPixelBufferGetBaseAddressOfPlane(p,1)+(y/2)*CVPixelBufferGetBytesPerRowOfPlane(p,1);
        const uint8_t *full=(uint8_t*)CVPixelBufferGetBaseAddress(uv)+y*CVPixelBufferGetBytesPerRow(uv);
        for(int x=0;x<FW4;x++){
            if(y==416 && x>=960 && x<1024)continue;
            int i=3*(y*FW4+x),r=rgb[i],g=rgb[i+1],b=rgb[i+2];
            for(int c=0;c<2;c++){
                int expected=128+((128+(c?112*r-102*g-10*b:-25*r-87*g+112*b))>>8);
                int d=ref[(x&~1)+c]-expected,e=full[x*2+c]-expected;
                base[k]+=d*d;enh[k]+=e*e;count[k]++;
            }
        }
    }
    for(int k=0;k<3;k++)printf("zone=%d samples=%.0f same_base_uv_rmse=%.4f restored_uv_rmse=%.4f\n",k,count[k],sqrt(base[k]/count[k]),sqrt(enh[k]/count[k]));
    CVPixelBufferUnlockBaseAddress(uv,kCVPixelBufferLock_ReadOnly);
    CVPixelBufferUnlockBaseAddress(p,kCVPixelBufferLock_ReadOnly);
    CVPixelBufferRelease(uv);
}
int main(int argc,char **argv){
    @autoreleasepool{
        assert(argc==3);
        FILE *src=fopen(argv[1],"rb"), *stream=fopen(argv[2],"rb");
        assert(src && stream && !fseek(src,152,SEEK_SET));
        assert(fread(rgb,1,sizeof(rgb)-152,src)==sizeof(rgb)-152);
        fclose(src);
        RM10Color *bridge=[RM10Color new];
        assert(bridge);
        int mixed=0,full=0;
        for(int i=0;i<180;i++)@autoreleasepool{
            uint32_t h[2];
            assert(fread(h,4,2,stream)==2 && h[0]<=sizeof(au));
            assert(fread(au,1,h[0],stream)==h[0]);
            uint32_t token=[bridge prepare:au length:(int)h[0]];
            assert(!decode(&main_track,au,(int)h[0]));
            unsigned count=0;
            [bridge attach:main_track.pic number:i+1 generation:token matched:&count];
            full+=count==NT4;
            mixed+=count>0 && count<NT4;
            if(i==45 || i==171){assert(count>0);printf("frame=%d\n",i);score(main_track.pic);}
            usleep(4000);
        }
        printf("partial=%d full=%d\n",mixed,full);
        assert(fgetc(stream)==EOF);
        fclose(stream);
        release_decoder(&main_track);
    }
}
