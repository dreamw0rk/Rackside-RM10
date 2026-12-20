#include <Limelight.h>
#include "../Playback.h"
#include <math.h>
#include <assert.h>
#include <stdio.h>
int main(void) {
    unsigned char map[]={0,1};
    int err;
    OpusEncoder *enc=opus_encoder_create(48000,2,OPUS_APPLICATION_RESTRICTED_LOWDELAY,&err);
    audioCodec=opus_multistream_decoder_create(48000,2,1,1,map,&err);
    assert(enc && audioCodec && !err);
    opus_int16 x[960],y[960];
    for (int n=0;n<480;n++) {
        x[2*n]=6000*sin(2*M_PI*1000*n/48000);
        x[2*n+1]=5000*sin(2*M_PI*700*n/48000);
    }
    // Cross the former 32-bit counter boundary after a simulated long run.
    atomic_store(&audioRing.written,UINT32_MAX-99u);
    atomic_store(&audioRing.read,UINT32_MAX-99u);
    double power=0;
    for(int i=0;i<100;i++) {
        unsigned char bytes[1536];
        int len=opus_encode(enc,x,480,bytes,sizeof(bytes));
        assert(len>0); RNDecodeAudio((char*)bytes,len);
        RNRead(&audioRing,y,480);
        for(int j=0;j<960;j++)power+=(double)y[j]*y[j];
    }
    assert(power>1e11);
    RNDecodeAudio(NULL,0);
    RNRead(&audioRing,y,480);
    double plcPower=0;
    for(int j=0;j<960;j++) plcPower+=(double)y[j]*y[j];
    assert(plcPower>0);
    RNRead(&audioRing,y,480);
    for(int j=0;j<960;j++)assert(!y[j]);
    for(int n=0;n<4;n++)assert(RNWrite(&audioRing,x,480));
    assert(!RNWrite(&audioRing,x,1));
    for(int n=0;n<4;n++){RNRead(&audioRing,y,480);assert(!memcmp(x,y,sizeof(x)));}
    opus_encoder_destroy(enc); RNEndAudio();
    puts("Stereo Opus 48 kHz, silence, bounded queue, wrap around OK");
}
