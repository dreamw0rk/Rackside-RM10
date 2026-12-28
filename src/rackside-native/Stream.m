// SPDX-License-Identifier: GPL-3.0-or-later
#import "Native.h"
#include <arpa/inet.h>
#include <errno.h>
#include <pthread/qos.h>
#include <unistd.h>
#if TARGET_OS_IOS || RN_HDMI_AUDIO
#include "Playback.h"
#endif

#if !TARGET_OS_IOS
#include "VideoIngress.h"
#include "DecodeQueue.h"
static void ingressTime(unsigned n,uint64_t when,unsigned us) {
    stamp('u',n,when,us);
}
// LiStartConnection is serialized. Remember the stage without storing
// the RTSP URL, request, response, or pairing details.
static atomic_bool rtspTimeout;
static void failedStage(int stage, int code) {
    atomic_store(&rtspTimeout,stage==STAGE_RTSP_HANDSHAKE && code==ETIMEDOUT);
}
BOOL PZRTSPTimeout(void) { return atomic_load(&rtspTimeout); }
void PZSetAudioMuted(BOOL muted) {
#if RN_HDMI_AUDIO
    atomic_store(&pzAudioMuted,muted);
#endif
}
BOOL PZAudioActive(void) {
#if RN_HDMI_AUDIO
    return atomic_load(&pzAudioActive);
#else
    return NO;
#endif
}
#endif
bool measuring,indicator;
atomic_bool adaptive=true, stopping;
atomic_uint presented,applied,completed,colored;
static Video *sink; // LiStartConnection only permits one session per process.
static atomic_int failure;
static atomic_bool receiveQoS;

void stamp(char phase,unsigned n,uint64_t t,unsigned value) {
    if (!measuring) return;
    char line[100];
    int len=snprintf(line,sizeof(line),"RM10 %c %u %llu %u\n",phase,n,(unsigned long long)t,value);
    if (len>0 && len<(int)sizeof(line)) (void)write(STDOUT_FILENO,line,len);
}
void setAdaptive(bool on) {
    atomic_store(&adaptive,on);
    stamp('S',0,nowUS(),on);
}
static int setup(int codec,int w,int h,int rate,void *ctx,int flags) {
    if (!(codec==VIDEO_FORMAT_H265 && RNKnownSize(w,h) && RNSupportedWireRate(w,h,rate))) return -1;
    [sink setWireFPS:(unsigned)rate];
    return 0;
}
static int receive(PDECODE_UNIT unit) {
    if (!atomic_exchange_explicit(&receiveQoS,true,memory_order_relaxed))
        pthread_set_qos_class_self_np(QOS_CLASS_USER_INTERACTIVE,0);
#if !TARGET_OS_IOS
    if (measuring && unit->enqueueTimeUs) {
        uint64_t now=LiGetMicroseconds();
        if (now>=unit->enqueueTimeUs && now-unit->enqueueTimeUs<UINT32_MAX)
            stamp('q',unit->frameNumber,nowUS(),(unsigned)(now-unit->enqueueTimeUs));
    }
#endif
    @autoreleasepool { return [sink receive:unit]; }
}
#if !(TARGET_OS_IOS || RN_HDMI_AUDIO)
static int audioSetup(int c,const POPUS_MULTISTREAM_CONFIGURATION opus,void *ctx,int f) { return 0; }
static void discard(char *data,int len) {}
#endif
static void ended(int rc) { atomic_store(&failure,rc); atomic_store(&stopping,true); }
static void starting(int stage) { stamp('T',stage,nowUS(),0); }

#include "Pipe.h"
static int sample(NSArray *parts) {
    if (![parts isKindOfClass:NSArray.class] || parts.count!=4) return 24;
    NSMutableArray * __attribute__((objc_precise_lifetime)) refs=[NSMutableArray new];
    LENTRY nodes[4]={0};
    int types[]={BUFFER_TYPE_VPS,BUFFER_TYPE_SPS,BUFFER_TYPE_PPS,BUFFER_TYPE_PICDATA};
    DECODE_UNIT u={.frameType=FRAME_TYPE_IDR,.bufferList=nodes};
    for (int i=0;i<4;i++) {
        if (![parts[i] isKindOfClass:NSString.class]) return 24;
        NSData *part=[[NSData alloc] initWithBase64EncodedString:parts[i] options:0];
        if (part.length<6 || part.length>524288) return 24;
        [refs addObject:part];
        nodes[i].bufferType=types[i];
        nodes[i].data=(char *)part.bytes;
        nodes[i].length=(int)part.length;
        nodes[i].next=i<3 ? &nodes[i+1] : NULL;
        u.fullLength+=nodes[i].length;
    }
    for (int i=1;i<=180;i++) {
        if (i==1 || i==61 || i==121) setAdaptive(i!=61);
        u.frameNumber=i;
        if (receive(&u)!=DR_OK) return 26;
        usleep(16700);
    }
    return 0;
}
static int connectToHost(NSDictionary *p, void (^connected)(void),void (^disconnecting)(void)) {
    for (NSString *key in @[@"key",@"url",@"host",@"version",@"gfe"])
        if (![p[key] isKindOfClass:NSString.class]) return 21;
    NSData *key=[[NSData alloc] initWithBase64EncodedString:p[@"key"] options:0];
    int seconds=[p[@"seconds"] intValue];
#ifdef PRIZMA_RGB_SOAK
    const int measurementLimit=700;
#else
    const int measurementLimit=90;
#endif
    if (key.length!=16 || ![p[@"url"] hasPrefix:@"rtsp"] || (measuring && (seconds<3 || seconds>measurementLimit)))
        return 21;
    STREAM_CONFIGURATION c;
    SERVER_INFORMATION s;
    CONNECTION_LISTENER_CALLBACKS cb;
    DECODER_RENDERER_CALLBACKS video;
    AUDIO_RENDERER_CALLBACKS audio;
    LiInitializeServerInformation(&s);
    LiInitializeStreamConfiguration(&c);
    LiInitializeConnectionCallbacks(&cb);
    LiInitializeVideoCallbacks(&video);
    LiInitializeAudioCallbacks(&audio);
    s.address=[p[@"host"] UTF8String];
    s.serverInfoAppVersion=[p[@"version"] UTF8String];
    s.serverInfoGfeVersion=[p[@"gfe"] UTF8String];
    s.rtspSessionUrl=[p[@"url"] UTF8String];
    s.serverCodecModeSupport=[p[@"modes"] intValue];
    c.width=p[@"width"] ? [p[@"width"] intValue] : 2304;
    c.height=p[@"height"] ? [p[@"height"] intValue] : 1440;
    if (!RNKnownSize(c.width,c.height)) return 21;
    unsigned reqFPS=p[@"fps"] ? [p[@"fps"] unsignedIntValue] : RNWireFPS;
    unsigned wireFPS=RNWireFPSFor(CGSizeMake(c.width,c.height),reqFPS);
    c.fps=(int)wireFPS;
    c.bitrate=1000*RNMbps([p[@"mbps"] integerValue]);
    c.packetSize=[p[@"vpn"] boolValue] ? 1024 : 1200; c.supportedVideoFormats=VIDEO_FORMAT_H265;
    c.streamingRemotely=STREAM_CFG_LOCAL;
    c.audioConfiguration=AUDIO_CONFIGURATION_STEREO;
    c.encryptionFlags=ENCFLG_ALL;
    c.clientRefreshRateX100=(int)(100*wireFPS);
    c.colorSpace=COLORSPACE_REC_709;
    memcpy(c.remoteInputAesKey,key.bytes,16);
    uint32_t kid=htonl([p[@"kid"] unsignedIntValue]);
    memcpy(c.remoteInputAesIv,&kid,4);
    cb.connectionTerminated=ended;
    cb.stageStarting=starting;
#if !TARGET_OS_IOS
    cb.stageFailed=failedStage;
#endif
    video.setup=setup;
    video.submitDecodeUnit=receive;
    video.capabilities=CAPABILITY_REFERENCE_FRAME_INVALIDATION_HEVC;
#if TARGET_OS_IOS
    video.capabilities|=CAPABILITY_DIRECT_SUBMIT;
#else
    // Let Moonlight's bounded decoder thread own VideoToolbox setup.
    // Never stall the RTP reader while creating the first decode session.
    RNSetIngressObserver(measuring ? ingressTime : NULL);
    RNConfigureDecoderBurst(c.fps==120 && [sink usesBurstQueue]);
#ifdef PRIZMA_RGB_SOAK
    if (measuring && getenv("PRIZMA_TEST_DIRECT")) video.capabilities|=CAPABILITY_DIRECT_SUBMIT;
#endif
#endif
#if TARGET_OS_IOS || RN_HDMI_AUDIO
    audioRequested=!measuring && [p[@"audio"] boolValue];
    audio.init=RNAudioSetup;
    audio.decodeAndPlaySample=RNDecodeAudio;
    audio.cleanup=RNEndAudio;
#else
    audio.init=audioSetup;
    audio.decodeAndPlaySample=discard;
#endif
    if (measuring) setAdaptive(true);
    if (atomic_load(&stopping)) return 0;
    atomic_store(&receiveQoS,false);
    int rc=LiStartConnection(&s,&c,&cb,&video,&audio,NULL,0,NULL,0);
    if (rc) { stamp('E',0,nowUS(),rc); return 22; }
    if (connected) dispatch_sync(dispatch_get_main_queue(),connected);
    uint64_t start=nowUS();
    while (!atomic_load(&stopping)) {
        if (measuring) {
            double elapsed=(nowUS()-start)/1e6;
            if (elapsed>=seconds) break;
            bool on=!([p[@"toggle"] boolValue] && elapsed>=seconds/3.0 && elapsed<2*seconds/3.0);
            if (on!=atomic_load(&adaptive)) setAdaptive(on);
        }
        usleep(measuring?5000:25000);
    }
    if (disconnecting) dispatch_sync(dispatch_get_main_queue(),disconnecting);
    LiStopConnection();
#if !TARGET_OS_IOS
    if (measuring) {
        RNQueueCounts report=RNTakeQueueCounts();
        stamp('j',0,nowUS(),report.admitted);
        stamp('j',1,nowUS(),report.refused);
    }
#endif
    return atomic_load(&failure) ? 28 : 0;
}
int play(Video *video,NSDictionary *params,void (^connected)(void),void (^disconnecting)(void)) {
    atomic_store(&failure,0);
#if !TARGET_OS_IOS
    atomic_store(&rtspTimeout,false);
#endif
    sink=video;
    int rc=measuring && params[@"pipe"] ? pipeStream() : measuring && params[@"sample"] ? sample(params[@"sample"]) :
        connectToHost(params,connected,disconnecting);
    [video finish];
    sink=nil;
    return rc;
}
#if TARGET_OS_IOS
void RNResumeAudioOutput(void) {
    RNResumeAudioQueue();
}
#endif
