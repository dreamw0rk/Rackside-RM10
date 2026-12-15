// SPDX-License-Identifier: GPL-3.0-or-later
// Local video-only benchmark. The paired measurement client owns the session.
// No network, HID or credentials in this mode. All data arrives from stdin.
#include <errno.h>
static int rm10Read(void *out,size_t n) {
    size_t pos=0;
    while(pos<n) {
        ssize_t r=read(STDIN_FILENO,(char *)out+pos,n-pos);
        if (r<0 && errno==EINTR) continue;
        if (r==0 && !pos) return 0;
        if (r<=0) return -1;
        pos+=(size_t)r;
    }
    return 1;
}
static int rm10Pipe(void) {
    uint32_t config[3];
    if (rm10Read(config,sizeof(config))!=1 || config[0]!=0x524d3130 ||
        config[1]<3 || config[1]>90 || config[2]>1) return 30;
    if (rm10Setup(VIDEO_FORMAT_H265,2304,1440,60,NULL,0)) return 31;
    rm10Start();
    uint64_t first=0;
    int status=0;
    NSMutableData *data=[NSMutableData new];
    NSMutableData *list=[NSMutableData new];
    for (;;) {
        uint32_t h[5];
        int rc=rm10Read(h,sizeof(h));
        if (!rc) break;
        if (rc!=1 || !h[0] || h[1]>1 || !h[3] || h[3]>8192 || !h[4] || h[4]>8388608) {
            status=32;
            break;
        }
        [list setLength:h[3]*sizeof(LENTRY)];
        [data setLength:h[4]];
        LENTRY *nodes=list.mutableBytes;
        DECODE_UNIT d={.frameNumber=h[0],.frameType=h[1],.presentationTimeMs=h[2],
            .fullLength=h[4],.bufferList=nodes};
        uint32_t off=0;
        for(uint32_t i=0;i<h[3];i++) {
            uint32_t entry[2];
            if (rm10Read(entry,sizeof(entry))!=1 || entry[0]>3 || !entry[1] || entry[1]>h[4]-off ||
                rm10Read((uint8_t *)data.mutableBytes+off,entry[1])!=1) { status=33;break; }
            nodes[i]=(LENTRY){.bufferType=entry[0],.length=entry[1],
                .data=(char *)data.mutableBytes+off,.next=i+1<h[3]?&nodes[i+1]:NULL};
            off+=entry[1];
        }
        if (status || off!=h[4]) { status=34;break; }
        uint64_t t=RM10Now();
        if (!first) { first=t;RM10SetEnabled(YES); }
        double f=(double)(t-first)/(config[1]*1000000.0);
        BOOL on=!(config[2] && f>=1./3 && f<2./3);
        if (on!=RM10Enabled()) RM10SetEnabled(on);
        d.enqueueTimeMs=d.receiveTimeMs=LiGetMillis();
        if (rm10Receive(&d)!=DR_OK) { status=35;break; }
    }
    usleep(100000);
    rm10Stop();
    return status ?: (first?0:36);
}
