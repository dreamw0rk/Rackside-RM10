// SPDX-License-Identifier: GPL-3.0-or-later
// Synthetic equal-rate loops only. Feed actual VT output to the Enhanced
// pre-Metal bridge. Report numerical squared errors without saving pixels.
#include "../dual422/vt422.h"
#import "../dual422/enhanced/RM10Color.h"
#include <assert.h>
#include <unistd.h>
#include <stdio.h>
#include <math.h>
static uint8_t panel[1200*780*2],packet[2*P];
static double err[3][4];
static unsigned long long counts[3][4];
static void score(int idx,CVPixelBufferRef pic) {
    CVPixelBufferRef uv=(CVPixelBufferRef)CVBufferCopyAttachment(pic,RM10Plane,NULL);
    assert(!CVPixelBufferLockBaseAddress(pic,kCVPixelBufferLock_ReadOnly));
    if(uv) assert(!CVPixelBufferLockBaseAddress(uv,kCVPixelBufferLock_ReadOnly));
    for(int y=0;y<780;y++) {
        if(y>=352 && y<390 && idx<120) continue;
        int group=idx>=145?2:(y>=390);
        int r=y>=390?390+(y-390+3*(idx<120?idx:119))%390:y;
        uint8_t *sy=panel+1200*r,*sc=sy+1200*780;
        uint8_t *dy=(uint8_t *)CVPixelBufferGetBaseAddressOfPlane(pic,0)+(320+y)*CVPixelBufferGetBytesPerRowOfPlane(pic,0)+320;
        uint8_t *dc=uv?(uint8_t *)CVPixelBufferGetBaseAddress(uv)+(320+y)*CVPixelBufferGetBytesPerRow(uv)+320:
            (uint8_t *)CVPixelBufferGetBaseAddressOfPlane(pic,1)+(320+y)/2*CVPixelBufferGetBytesPerRowOfPlane(pic,1)+320;
        for(int x=0;x<1200;x++) {
            int metric=x<448?2:(x>=888?3:0);
            if(!metric && (x>=744 || (abs(sc[x&~1]-128)<=22 && abs(sc[x|1]-128)<=22))) continue;
            int d=dy[x]-sy[x];
            err[group][metric]+=d*d;
            counts[group][metric]++;
            if(!metric) {
                d=dc[x]-sc[x];
                err[group][1]+=d*d;
                counts[group][1]++;
            }
        }
    }
    if(uv) {
        CVPixelBufferUnlockBaseAddress(uv,kCVPixelBufferLock_ReadOnly);
        CVPixelBufferRelease(uv);
    }
    CVPixelBufferUnlockBaseAddress(pic,kCVPixelBufferLock_ReadOnly);
}
int main(int argc,char **argv) {
    @autoreleasepool {
        assert(argc==2 && fread(panel,1,sizeof(panel),stdin)==sizeof(panel));
        FILE *f=fopen(argv[1],"rb");
        assert(f);
        RM10Color *c=[RM10Color new];
        assert(c);
        uint64_t start=decoder_us();
        unsigned mixed=0;
        for(int i=0;i<180;i++) @autoreleasepool {
            uint32_t size,key;
            assert(fread(&size,4,1,f)==1 && fread(&key,4,1,f)==1 && size<=sizeof(packet));
            assert(fread(packet,1,size,f)==size);
            int64_t left=(int64_t)(start+i*1000000LL/60)-(int64_t)decoder_us();
            if(left>0) usleep((unsigned)left);
            uint32_t gen=[c prepare:packet length:(int)size];
            assert(!decode(&primary,packet,(int)size));
            unsigned good=0;
            [c attach:primary.pic number:i+1 generation:gen matched:&good];
            if(i>=20 && i<120 && good>0 && good<Tiles) mixed++;
            if((i>=20 && i<120) || i>=145) score(i,primary.pic);
        }
        assert(fgetc(f)==EOF);
        fclose(f);
        release_decoder(&primary);
        printf("{\"partial\":%u",mixed);
        const char *keys[]={"fixed","scroll","settled"};
        for(int i=0;i<3;i++) {
            printf(",\"%s\":[",keys[i]);
            for(int m=0;m<4;m++)
                printf("%s%.6f",m?",":"",sqrt(err[i][m]/counts[i][m]));
            printf("]");
        }
        puts("}");
    }
}
