#include "../SessionPolicy.h"
#include <assert.h>
int main(void) {
    RNReconnectState r={0};
    for(unsigned i=0;i<5;i++) {
        assert(RNNextDelay(&r));
        for (int n=0;n<19;n++) assert(!RNSilent(&r,true));
    }
    assert(!RNNextDelay(&r));
    assert(!RNSilent(&r,true));
    assert(RNNextDelay(&r)==1);
    for (int i=0;i<4;i++) assert(!RNSilent(&r,false));
    assert(RNSilent(&r,false));
    RNQuality q={0};
    assert(!RNQualityStep(&q,true,true,false));
    assert(!RNQualityStep(&q,true,true,false));
    assert(RNQualityStep(&q,true,true,false));
    for (int i=0;i<9;i++) assert(RNQualityStep(&q,true,false,true));
    assert(!RNQualityStep(&q,true,false,true));
    RNNetwork net={0};
    for(int i=0;i<3;i++) RNNetworkStep(&net,true,true,false,60);
    assert(RNRecoveryRate(&net,60,true)==50);
    assert(RNRecoveryRate(&net,30,true)==30 && RNRecoveryRate(&net,60,false)==60);
    for(int i=0;i<10;i++) RNNetworkStep(&net,true,false,true,50);
    assert(RNRecoveryRate(&net,60,true)==60);
    for(int i=0;i<3;i++) RNNetworkStep(&net,true,true,false,10);
    assert(RNRecoveryRate(&net,10,true)==10);
    assert(RNCanClose(true,true,false,0));
    assert(!RNCanClose(true,true,true,0) && !RNCanClose(true,true,false,28));
    assert(!RNCanClose(true,false,false,22) && !RNCanClose(false,false,false,0));
    RNMetric m={0};
    RNPush(&m,12,4); RNPush(&m,0,7000000);
    assert(RNPercentile(&m,95)<0);
    for(int i=100;i;i--) RNPush(&m,100,100+i*1000);
    assert(RNPercentile(&m,95)==95 && RNPercentile(&m,50)==50);
    for(int i=0;i<100;i++) RNPush(&m,0,i);
    assert(m.count==128);
}
