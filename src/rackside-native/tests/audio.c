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
    // 1. 0 ppm steady with ±2 ms jitter (10,000 × 10 ms packets)
    {
        int16_t drain[2*576];
        atomic_store(&audioRing.written,0);
        atomic_store(&audioRing.read,0);
        atomic_store(&audioRing.underruns,0);
        audioDrift=(RNAudioDrift){0};
        assert(RNWrite(&audioRing,x,480));
        for (int i=0;i<10000;i++) {
            assert(RNWritePaced(&audioRing,&audioDrift,x,480));
            unsigned take=(i%2==0) ? 576u : 384u; // ±96 frames (±2 ms)
            RNRead(&audioRing,drain,take);
        }
        assert(audioDrift.dropped==0 && audioDrift.inserted==0);
        assert(audioDrift.overruns==0 && atomic_load(&audioRing.underruns)==0);
    }
    // 2. +100 ppm fast producer (120,000 × 10 ms packets = 20 simulated min)
    // Consumer drains 1 fewer frame every 21 steps (~480/21/480... wait: 1/21 per 480 = 1/10080 ≈ 99.2 ppm)
    {
        int16_t drain[2*480];
        unsigned maxPreFill=0, maxPostFill=0;
        atomic_store(&audioRing.written,0);
        atomic_store(&audioRing.read,0);
        atomic_store(&audioRing.underruns,0);
        audioDrift=(RNAudioDrift){0};
        assert(RNWrite(&audioRing,x,480));
        for (int i=0;i<120000;i++) {
            unsigned pre=(unsigned)(atomic_load(&audioRing.written)-atomic_load(&audioRing.read));
            if (pre>maxPreFill) maxPreFill=pre;
            assert(RNWritePaced(&audioRing,&audioDrift,x,480));
            unsigned post=(unsigned)(atomic_load(&audioRing.written)-atomic_load(&audioRing.read));
            if (post>maxPostFill) maxPostFill=post;
            unsigned take=(i%21==0) ? 479u : 480u;
            RNRead(&audioRing,drain,take);
        }
        assert(audioDrift.overruns==0 && atomic_load(&audioRing.underruns)==0);
        assert(audioDrift.dropped>4000 && audioDrift.dropped<7000);
        assert(maxPreFill<1300 && maxPostFill<RNAudioCapacity);
    }
    // 3. -100 ppm slow producer (120,000 × 10 ms packets = 20 simulated min)
    {
        int16_t drain[2*481];
        unsigned minFill=RNAudioCapacity;
        atomic_store(&audioRing.written,0);
        atomic_store(&audioRing.read,0);
        atomic_store(&audioRing.underruns,0);
        audioDrift=(RNAudioDrift){0};
        assert(RNWrite(&audioRing,x,480));
        for (int i=0;i<120000;i++) {
            assert(RNWritePaced(&audioRing,&audioDrift,x,480));
            unsigned take=(i%21==0) ? 481u : 480u;
            RNRead(&audioRing,drain,take);
            unsigned fill=(unsigned)(atomic_load(&audioRing.written)-atomic_load(&audioRing.read));
            if (fill<minFill) minFill=fill;
        }
        assert(audioDrift.overruns==0 && atomic_load(&audioRing.underruns)==0);
        assert(audioDrift.inserted>4000 && audioDrift.inserted<7000);
        assert(minFill>96);
    }
    int16_t samples[2*RNSlice];
    for (unsigned i=0;i<2*RNSlice;i++) samples[i]=(int16_t)(1+i);
    atomic_store(&pzAudioMuted,false);
    PZApplyMute(samples,RNSlice);
    assert(samples[0]==1 && samples[2*RNSlice-1]==2*RNSlice);
    atomic_store(&pzAudioMuted,true);
    PZApplyMute(samples,RNSlice);
    for (unsigned i=0;i<2*RNSlice;i++) assert(samples[i]==0);
    atomic_store(&pzAudioMuted,false);
    samples[0]=108;
    PZApplyMute(samples,RNSlice);
    assert(samples[0]==108);
    puts("Local mute, both channels and immediate unmute OK");
    opus_encoder_destroy(enc); RNEndAudio();
    puts("Stereo Opus 48 kHz, silence, bounded queue, wrap around, drift control OK");
}
