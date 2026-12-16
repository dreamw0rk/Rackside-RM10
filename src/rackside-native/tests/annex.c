// SPDX-License-Identifier: GPL-3.0-or-later
#include "../Annex.h"
#include <assert.h>
#include <stdio.h>

int main(void) {
    Nals a;
    assert(!inspectAU(NULL,0,&a));
    uint8_t shortNal[]={0,0,0,1,0x26,1,0x80,0,0,1,0x50};
    assert(!inspectAU(shortNal,sizeof(shortNal),&a));
    uint8_t buf[8192],expected[8192];
    for (unsigned test=0;test<1024;test++) {
        size_t n=0,out=0;
        bool compact=true;
        for (int k=0;k<9;k++) {
            unsigned type=(unsigned[]){32,33,34,1,1,(test&512)?39:1,1,1,40}[k];
            size_t prefix=(test&(1u<<k)) ? 3:4;
            memset(buf+n,0,prefix);
            n+=prefix;
            buf[n-1]=1;
            size_t len=4+test%104;
            buf[n]=type<<1; buf[n+1]=1;
            memset(buf+n+2,k+5,len-2);
            if (type<32) {
                compact&=prefix==4;
                uint32_t be=htonl((uint32_t)len);
                memcpy(expected+out,&be,4); out+=4;
                memcpy(expected+out,buf+n,len); out+=len;
            }
            if (type==39) compact=false;
            n+=len;
        }
        size_t fill=test%1152;
        memset(buf+n,0,fill);
        n+=fill;
        assert(inspectAU(buf,n,&a));
        assert(a.compact==compact && a.length==out && a.suffix);
        for (int k=0;k<3;k++) assert(a.ps[k] && a.ps[k][0]==(32+k)*2);
        uint8_t *vcl=packAU(buf,n,&a);
        assert(vcl && !memcmp(vcl+a.offset,expected,out));
        if (vcl!=buf) free(vcl);
    }
    puts("1024 mixed Annex B / multi-slice conversions OK");
}
