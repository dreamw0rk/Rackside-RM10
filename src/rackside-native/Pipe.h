// SPDX-License-Identifier: GPL-3.0-or-later
// Benchmark-only decode units shared with src/moonlight/test/metal_pipe.h.
// No credentials, controller events or network connection in this mode.
#include <errno.h>
static int readPacket(void *dest,size_t bytes) {
    size_t offset=0;
    while (offset<bytes) {
        ssize_t len=read(STDIN_FILENO,(uint8_t *)dest+offset,bytes-offset);
        if (len<0 && errno==EINTR) continue;
        if (!len && !offset) return 0;
        if (len<=0) return -1;
        offset+=len;
    }
    return 1;
}
static int pipeStream(void) {
    uint32_t cfg[3];
    if (readPacket(cfg,sizeof(cfg))!=1 || cfg[0]!=0x524d3130 || cfg[1]<3 || cfg[1]>90 || cfg[2]>1) return 30;
    uint64_t start=0;
    NSMutableData *data=[NSMutableData new],*entries=[NSMutableData new];
    for (;;) {
        uint32_t h[5];
        int rc=readPacket(h,sizeof(h));
        if (!rc) return start ? 0 : 36;
        if (rc<0 || !h[0] || h[1]>1 || !h[3] || h[3]>8192 || !h[4] || h[4]>8388608) return 32;
        entries.length=h[3]*sizeof(LENTRY);
        data.length=h[4];
        LENTRY *nodes=entries.mutableBytes;
        DECODE_UNIT u={.frameNumber=h[0],.frameType=h[1],.fullLength=h[4],.bufferList=nodes};
        uint32_t off=0;
        for (unsigned i=0;i<h[3];i++) {
            uint32_t e[2];
            if (readPacket(e,sizeof(e))!=1 || e[0]>3 || !e[1] || e[1]>h[4]-off ||
                readPacket((char *)data.mutableBytes+off,e[1])!=1) return 33;
            nodes[i]=(LENTRY){.bufferType=e[0],.length=e[1],.data=(char *)data.mutableBytes+off,
                .next=i+1<h[3]?&nodes[i+1]:NULL};
            off+=e[1];
        }
        if (off!=h[4]) return 34;
        if (!start) { start=nowUS(); setAdaptive(true); }
        double ratio=(nowUS()-start)/(cfg[1]*1e6);
        bool on=!(cfg[2] && ratio>=1./3 && ratio<2./3);
        if (on!=atomic_load(&adaptive)) setAdaptive(on);
        if (receive(&u)!=DR_OK) return 35;
    }
}
