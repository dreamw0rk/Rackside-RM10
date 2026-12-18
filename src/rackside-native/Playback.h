// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <AudioToolbox/AudioToolbox.h>
#include <opus/opus_multistream.h>
#include <stdatomic.h>
#include <string.h>

// SPSC in stereo frames. The Opus callback never waits for the output device.
// 15 ms are submitted to AudioQueue and the ring holds at most another 40 ms.
enum { RNSlice=240, RNAudioCapacity=1920 };
typedef struct {
    atomic_uint_fast64_t read, written;
    opus_int16 pcm[RNAudioCapacity*2];
} RNAudioRing;
static RNAudioRing audioRing;
static AudioQueueRef audioOutput;
static OpusMSDecoder *audioCodec;
static bool audioRequested;
static inline bool RNWrite(RNAudioRing *r,const opus_int16 *samples,unsigned frames) {
    uint_fast64_t w=atomic_load_explicit(&r->written,memory_order_relaxed);
    unsigned available=w-atomic_load_explicit(&r->read,memory_order_acquire);
    if (frames>RNAudioCapacity || available>RNAudioCapacity-frames) return false;
    for(unsigned i=0;i<frames;i++)
        memcpy(&r->pcm[2*((w+i)%RNAudioCapacity)],&samples[2*i],4);
    atomic_store_explicit(&r->written,w+frames,memory_order_release);
    return true;
}
static inline void RNRead(RNAudioRing *r,opus_int16 *out,unsigned frames) {
    uint_fast64_t pos=atomic_load_explicit(&r->read,memory_order_relaxed);
    unsigned n=atomic_load_explicit(&r->written,memory_order_acquire)-pos;
    if (n>frames) n=frames;
    for(unsigned i=0;i<n;i++)
        memcpy(&out[2*i],&r->pcm[2*((pos+i)%RNAudioCapacity)],4);
    memset(out+2*n,0,4*(frames-n));
    atomic_store_explicit(&r->read,pos+n,memory_order_release);
}
static void RNFill(void *context,AudioQueueRef output,AudioQueueBufferRef b) {
    (void)context;
    RNRead(&audioRing,b->mAudioData,RNSlice);
    b->mAudioDataByteSize=4*RNSlice;
    AudioQueueEnqueueBuffer(output,b,0,NULL);
}
static void RNEndAudio(void) {
    if (audioOutput) { AudioQueueDispose(audioOutput,true); audioOutput=NULL; }
    if (audioCodec) { opus_multistream_decoder_destroy(audioCodec); audioCodec=NULL; }
}
static int RNAudioSetup(int config,const POPUS_MULTISTREAM_CONFIGURATION op,void *context,int flags) {
    (void)config;(void)context;(void)flags;
    if (!audioRequested || !op || op->sampleRate!=48000 || op->channelCount!=2 ||
        !((op->streams==1 && op->coupledStreams==1) || (op->streams==2 && !op->coupledStreams))) return 0;
    int error=0;
    audioCodec=opus_multistream_decoder_create(48000,2,op->streams,op->coupledStreams,op->mapping,&error);
    AudioStreamBasicDescription fmt={.mSampleRate=48000,.mFormatID=kAudioFormatLinearPCM,
        .mFormatFlags=kAudioFormatFlagIsSignedInteger|kAudioFormatFlagIsPacked,
        .mBitsPerChannel=16,.mChannelsPerFrame=2,.mFramesPerPacket=1,.mBytesPerFrame=4,.mBytesPerPacket=4};
    atomic_store(&audioRing.written,0);atomic_store(&audioRing.read,0);
    if (!audioCodec || error || AudioQueueNewOutput(&fmt,RNFill,NULL,NULL,NULL,0,&audioOutput)) {
        RNEndAudio();return 0;
    }
    for (int i=0;i<3;i++) {
        AudioQueueBufferRef b;
        if (AudioQueueAllocateBuffer(audioOutput,RNSlice*4,&b)) { RNEndAudio();return 0; }
        RNFill(NULL,audioOutput,b);
    }
    if (AudioQueueStart(audioOutput,NULL)) RNEndAudio();
    return 0; // No output device must never block KVM.
}
static void RNDecodeAudio(char *packet,int size) {
    if (!audioCodec || !packet || size<=0) return;
    opus_int16 data[2*960];
    int n=opus_multistream_decode(audioCodec,(const unsigned char *)packet,size,data,960,0);
    if (n>0) RNWrite(&audioRing,data,(unsigned)n);
}
