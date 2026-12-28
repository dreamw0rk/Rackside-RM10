// SPDX-License-Identifier: GPL-3.0-or-later
#include "../Burst.h"
#include <assert.h>
#include <stdio.h>
#include <inttypes.h>
#include <string.h>
static void checks(void) {
    RNBurst b={0};
    // Steady 120 Hz and single late arrivals never incur a wait.
    for (unsigned i=0;i<1200;i++) {
        uint64_t t=1000000+i*8333;
        RNBurstReceive(&b,true,i,t);
        assert(!RNBurstAllowance(&b,i,t+900));
    }
    uint64_t t=b.previous+25000;
    RNBurstReceive(&b,true,1200,t);
    assert(!RNBurstAllowance(&b,1200,t+100));
    RNBurstReceive(&b,true,1201,t+350);
    RNBurstReceive(&b,true,1202,t+810);
    assert(!RNBurstAllowance(&b,1199,t+1100));
    assert(RNBurstAllowance(&b,1200,t+1100)==1000);
    assert(!RNBurstAllowance(&b,1201,t+1200)); // one budget per cluster
    RNBurstReceive(&b,true,1203,t+30000);
    RNBurstReceive(&b,true,1204,t+30200);
    assert(RNBurstAllowance(&b,1203,t+33000)==200);
    RNBurstReceive(&b,true,1205,t+60000);
    RNBurstReceive(&b,true,1206,t+60600);
    assert(!RNBurstAllowance(&b,1205,t+64000)); // drawable already late
    RNBurstReceive(&b,true,1208,t+90000);
    RNBurstReceive(&b,true,1209,t+90500);
    assert(!RNBurstAllowance(&b,1208,t+91000)); // missing number
    RNBurstReceive(&b,true,1210,t+120000);
    RNBurstReceive(&b,false,1211,t+120500);
    assert(!RNBurstAllowance(&b,1210,t+121000)); // alternate cadence
    RNBurstReceive(&b,true,UINT32_MAX-1,10000);
    RNBurstReceive(&b,true,UINT32_MAX,35000);
    RNBurstReceive(&b,true,0,35500);
    assert(RNBurstAllowance(&b,UINT32_MAX,36000)==1000);
    RNBurstReceive(&b,true,1,400000);
    RNBurstReceive(&b,true,2,400200);
    assert(!RNBurstAllowance(&b,1,401000));
    puts("120 Hz burst: no wait in steady state, one budget, late render, missing ID, wrap, reset, 60 Hz and long disconnect OK");
}
int main(int argc,char **argv) {
    if (argc==1) { checks();return 0; }
    if (argc!=2 || strcmp(argv[1],"--replay")) return 2;
    RNBurst b={0};
    char phase;
    uint32_t n;
    uint64_t t;
    int rc;
    while((rc=scanf(" %c %"SCNu32" %"SCNu64,&phase,&n,&t))==3) {
        if (phase=='R') RNBurstReceive(&b,true,n,t);
        else if (phase=='D') {
            unsigned budget=RNBurstAllowance(&b,n,t);
            if (budget) printf("%u %u %u\n",n,b.newest,budget);
        } else return 2;
    }
    return rc!=EOF;
}
