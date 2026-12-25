// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <TargetConditionals.h>
#include <AudioToolbox/AudioToolbox.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#if TARGET_OS_IOS
#import <AVFoundation/AVFoundation.h>
#else
#include <opus/opus_multistream.h>
#endif

// SPSC in stereo frames. The Opus callback never waits for the output device.
// 15 ms are submitted to AudioQueue and the ring holds at most another 40 ms.
enum { RNSlice=240, RNAudioCapacity=1920 };
typedef struct {
    atomic_uint_fast64_t read, written;
    atomic_uint_fast32_t underruns;
    int16_t pcm[RNAudioCapacity*2];
} RNAudioRing;
typedef struct {
    int32_t avgFillQ8;     // Q8 smoothed pre-write occupancy in stereo frames
    uint32_t lastUnderruns;
    unsigned cooldown;
    bool primed;           // true once async playback occupancy >= 240 or underrun observed
    uint64_t dropped;
    uint64_t inserted;
    uint64_t overruns;
} RNAudioDrift;
static RNAudioRing audioRing;
static RNAudioDrift audioDrift;
static AudioQueueRef audioOutput;
static bool audioRequested;
#if TARGET_OS_IOS
static AudioConverterRef audioConverter;
static bool audioSessionActive;
#else
static OpusMSDecoder *audioCodec;
static atomic_bool pzAudioActive,pzAudioMuted;
static inline void PZApplyMute(int16_t *data,unsigned frames) {
    if (atomic_load_explicit(&pzAudioMuted,memory_order_relaxed)) memset(data,0,frames*4);
}
#endif
static inline bool RNWrite(RNAudioRing *r,const int16_t *samples,unsigned frames) {
    uint_fast64_t w=atomic_load_explicit(&r->written,memory_order_relaxed);
    unsigned available=(unsigned)(w-atomic_load_explicit(&r->read,memory_order_acquire));
    if (frames>RNAudioCapacity || available>RNAudioCapacity-frames) return false;
    for(unsigned i=0;i<frames;i++)
        memcpy(&r->pcm[2*((w+i)%RNAudioCapacity)],&samples[2*i],4);
    atomic_store_explicit(&r->written,w+frames,memory_order_release);
    return true;
}
static inline void RNRead(RNAudioRing *r,int16_t *out,unsigned frames) {
    uint_fast64_t pos=atomic_load_explicit(&r->read,memory_order_relaxed);
    unsigned n=(unsigned)(atomic_load_explicit(&r->written,memory_order_acquire)-pos);
    if (n>frames) n=frames;
    else if (n<frames) atomic_fetch_add_explicit(&r->underruns,1,memory_order_relaxed);
    for(unsigned i=0;i<n;i++)
        memcpy(&out[2*i],&r->pcm[2*((pos+i)%RNAudioCapacity)],4);
    memset(out+2*n,0,4*(frames-n));
    atomic_store_explicit(&r->read,pos+n,memory_order_release);
}
static inline int32_t RNSampleAbs(int32_t x) { return x<0 ? -x : x; }
static inline unsigned RNFindSplice(const int16_t *samples,unsigned frames) {
    unsigned best=1;
    int32_t bestScore=INT32_MAX;
    for (unsigned i=1;i+1<frames;i++) {
        int32_t l=samples[2*i], rv=samples[2*i+1];
        int32_t pl=samples[2*(i-1)], prv=samples[2*(i-1)+1];
        int32_t score=RNSampleAbs(l-pl)+RNSampleAbs(rv-prv)+(RNSampleAbs(l)+RNSampleAbs(rv))/4;
        if (score<bestScore) { bestScore=score; best=i; }
    }
    return best;
}
static inline bool RNWritePaced(RNAudioRing *r,RNAudioDrift *d,const int16_t *samples,unsigned frames) {
    uint_fast64_t w=atomic_load_explicit(&r->written,memory_order_relaxed);
    unsigned available=(unsigned)(w-atomic_load_explicit(&r->read,memory_order_acquire));
    uint32_t und=atomic_load_explicit(&r->underruns,memory_order_relaxed);
    if (!d->primed && available>=240) {
        d->primed=true;
        d->avgFillQ8=(int32_t)(available<<8);
    }
    if (und!=d->lastUnderruns) {
        d->lastUnderruns=und;
        d->primed=true;
        if (!d->avgFillQ8) d->avgFillQ8=(int32_t)(available<<8);
    } else if (d->primed) {
        d->avgFillQ8+=((int32_t)(available<<8)-d->avgFillQ8)>>5;
    }
    int adj=0;
    if (d->primed && frames>=4 && frames<RNAudioCapacity) {
        int32_t avg=d->avgFillQ8>>8;
        if (avg>1152) {
            if (avg>1440) adj=-1;
            else if (!d->cooldown) { adj=-1; d->cooldown=3; }
            else d->cooldown--;
        } else if (avg<192) {
            if (avg<96) adj=1;
            else if (!d->cooldown) { adj=1; d->cooldown=3; }
            else d->cooldown--;
        } else if (d->cooldown>0) {
            d->cooldown--;
        }
    }
    bool ok;
    if (adj!=0 && frames<=960) {
        int16_t scratch[2*961];
        unsigned best=RNFindSplice(samples,frames);
        if (adj<0) {
            memcpy(scratch,samples,4*best);
            scratch[2*best]=(int16_t)(((int32_t)samples[2*best]+samples[2*(best+1)])/2);
            scratch[2*best+1]=(int16_t)(((int32_t)samples[2*best+1]+samples[2*(best+1)+1])/2);
            memcpy(scratch+2*(best+1),samples+2*(best+2),4*(frames-best-2));
            ok=RNWrite(r,scratch,frames-1);
            if (ok) d->dropped++;
        } else {
            memcpy(scratch,samples,4*best);
            scratch[2*best]=(int16_t)(((int32_t)samples[2*(best-1)]+samples[2*best])/2);
            scratch[2*best+1]=(int16_t)(((int32_t)samples[2*(best-1)+1]+samples[2*best+1])/2);
            memcpy(scratch+2*(best+1),samples+2*best,4*(frames-best));
            ok=RNWrite(r,scratch,frames+1);
            if (ok) d->inserted++;
        }
    } else {
        ok=RNWrite(r,samples,frames);
    }
    if (!ok) d->overruns++;
    return ok;
}
static void RNFill(void *context,AudioQueueRef output,AudioQueueBufferRef b) {
    (void)context;
    RNRead(&audioRing,b->mAudioData,RNSlice);
#if !TARGET_OS_IOS
    // Keep consuming the ring during mute so unmuting never replays stale PCM.
    PZApplyMute(b->mAudioData,RNSlice);
#endif
    b->mAudioDataByteSize=4*RNSlice;
    AudioQueueEnqueueBuffer(output,b,0,NULL);
}
static void RNEndAudio(void) {
#if !TARGET_OS_IOS
    atomic_store(&pzAudioActive,false);
#endif
    if (audioOutput) { AudioQueueDispose(audioOutput,true); audioOutput=NULL; }
#if TARGET_OS_IOS
    if (audioConverter) { AudioConverterDispose(audioConverter); audioConverter=NULL; }
    if (audioSessionActive) {
        audioSessionActive=false;
        [AVAudioSession.sharedInstance setActive:NO
            withOptions:AVAudioSessionSetActiveOptionNotifyOthersOnDeactivation error:nil];
    }
#else
    if (audioCodec) { opus_multistream_decoder_destroy(audioCodec); audioCodec=NULL; }
#endif
}
#if TARGET_OS_IOS
enum { kRNEndOfPacket = 0x524E4550 };
typedef struct {
    const void *ptr;
    UInt32 len;
    AudioStreamPacketDescription desc;
    int used;
} RNOpusPacketCtx;
static OSStatus RNProvideOpus(AudioConverterRef conv,UInt32 *ioPackets,AudioBufferList *ioData,
                              AudioStreamPacketDescription **outDesc,void *inUserData) {
    (void)conv;
    RNOpusPacketCtx *c=(RNOpusPacketCtx *)inUserData;
    if (c->used) { *ioPackets=0; return kRNEndOfPacket; }
    c->used=1;
    ioData->mNumberBuffers=1;
    ioData->mBuffers[0].mNumberChannels=2;
    ioData->mBuffers[0].mDataByteSize=c->len;
    ioData->mBuffers[0].mData=(void *)c->ptr;
    c->desc.mStartOffset=0;
    c->desc.mVariableFramesInPacket=0;
    c->desc.mDataByteSize=c->len;
    if (outDesc) *outDesc=&c->desc;
    *ioPackets=1;
    return noErr;
}
static void RNResumeAudioQueue(void) {
    if (audioOutput) {
        [AVAudioSession.sharedInstance setActive:YES error:nil];
        AudioQueueStart(audioOutput,NULL);
    }
}
static int RNAudioSetup(int config,const POPUS_MULTISTREAM_CONFIGURATION op,void *context,int flags) {
    (void)config;(void)context;(void)flags;
    if (!audioRequested || !op || op->sampleRate!=48000 || op->channelCount!=2 ||
        op->streams!=1 || op->coupledStreams!=1) return 0;
    AVAudioSession *session=AVAudioSession.sharedInstance;
    if ([session setCategory:AVAudioSessionCategoryPlayback
                 withOptions:AVAudioSessionCategoryOptionMixWithOthers error:nil]) {
        [session setPreferredSampleRate:48000 error:nil];
        [session setPreferredIOBufferDuration:0.005 error:nil];
        audioSessionActive=[session setActive:YES error:nil];
    }
    AudioStreamBasicDescription in={.mSampleRate=48000,.mFormatID=kAudioFormatOpus,
        .mChannelsPerFrame=2,.mFramesPerPacket=0};
    AudioStreamBasicDescription out={.mSampleRate=48000,.mFormatID=kAudioFormatLinearPCM,
        .mFormatFlags=kAudioFormatFlagIsSignedInteger|kAudioFormatFlagIsPacked,
        .mBitsPerChannel=16,.mChannelsPerFrame=2,.mFramesPerPacket=1,.mBytesPerFrame=4,.mBytesPerPacket=4};
    atomic_store(&audioRing.written,0);atomic_store(&audioRing.read,0);
    atomic_store(&audioRing.underruns,0);audioDrift=(RNAudioDrift){0};
    if (AudioConverterNew(&in,&out,&audioConverter) || !audioConverter ||
        AudioQueueNewOutput(&out,RNFill,NULL,NULL,NULL,0,&audioOutput)) {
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
    if (!audioConverter) return;
    int16_t data[2*960]={0};
    bool plc=(!packet || size<=0);
    static const unsigned char empty=0;
    RNOpusPacketCtx ctx={.ptr=plc ? (const void *)&empty : (const void *)packet,
                         .len=plc ? 0 : (UInt32)size,.used=0};
    AudioBufferList abl={.mNumberBuffers=1,
        .mBuffers={{.mNumberChannels=2,.mDataByteSize=sizeof(data),.mData=data}}};
    UInt32 outFrames=960;
    OSStatus st=AudioConverterFillComplexBuffer(audioConverter,RNProvideOpus,&ctx,&outFrames,&abl,NULL);
    if ((st==noErr || st==kRNEndOfPacket) && outFrames>0) {
        RNWritePaced(&audioRing,&audioDrift,data,outFrames);
    } else if (plc) {
        memset(data,0,4*RNSlice);
        RNWritePaced(&audioRing,&audioDrift,data,RNSlice);
    }
}
#else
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
    atomic_store(&audioRing.underruns,0);audioDrift=(RNAudioDrift){0};
    if (!audioCodec || error || AudioQueueNewOutput(&fmt,RNFill,NULL,NULL,NULL,0,&audioOutput)) {
        RNEndAudio();return 0;
    }
    for (int i=0;i<3;i++) {
        AudioQueueBufferRef b;
        if (AudioQueueAllocateBuffer(audioOutput,RNSlice*4,&b)) { RNEndAudio();return 0; }
        RNFill(NULL,audioOutput,b);
    }
    if (AudioQueueStart(audioOutput,NULL)) RNEndAudio();
    else atomic_store(&pzAudioActive,true);
    return 0; // No output device must never block KVM.
}
static void RNDecodeAudio(char *packet,int size) {
    if (!audioCodec) return;
    int16_t data[2*960];
    int n=(!packet || size<=0)
        ? opus_multistream_decode(audioCodec,NULL,0,data,480,0)
        : opus_multistream_decode(audioCodec,(const unsigned char *)packet,size,data,960,0);
    if (n>0) RNWritePaced(&audioRing,&audioDrift,data,(unsigned)n);
}
#endif
