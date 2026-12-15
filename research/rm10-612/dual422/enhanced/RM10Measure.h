// SPDX-License-Identifier: GPL-3.0-or-later
// Paired test mode of this same binary. No input, discovery, media recording or
// UI automation. Ephemeral launch credentials arrive on an anonymous pipe.
#import "VideoDecoderRenderer.h"
#import <QuartzCore/QuartzCore.h>
#include <arpa/inet.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <stdatomic.h>
#include <unistd.h>

static VideoDecoderRenderer *rm10Renderer;
static StreamConfiguration *rm10Config;
static atomic_bool rm10Ended=false;

static int rm10Setup(int codec,int w,int h,int rate,void *ctx,int flags) {
    if (w!=2304 || h!=1440 || rate!=60 || codec!=VIDEO_FORMAT_H265) return -1;
    rm10Renderer.directSubmission=YES;
    [rm10Renderer setupWithVideoFormat:codec frameRate:rate upscalingMode:0 streamConfig:rm10Config];
    return 0;
}
static void rm10Start(void) { [rm10Renderer start]; }
static void rm10Stop(void) { [rm10Renderer stop]; }
static void rm10Terminated(int code) { atomic_store(&rm10Ended,true); }
static int rm10Receive(PDECODE_UNIT unit) {
    @autoreleasepool {
        RM10Stamp('R',unit->frameNumber,RM10Now(),unit->fullLength);
        return [rm10Renderer submitDecodeUnit:unit];
    }
}
static int rm10Audio(int cfg, const POPUS_MULTISTREAM_CONFIGURATION opus, void *ctx,int flags) { return 0; }
static void rm10Discard(char *data,int len) {}
static void rm10Stage(int stage) { RM10Stamp('T',stage,RM10Now(),0); }
static void rm10Message(const char *fmt,...) {
    static const char *events[]={"RTSP OPTIONS","RTSP DESCRIBE","RTSP SETUP streamid=audio",
        "RTSP SETUP streamid=video","RTSP SETUP streamid=mic","RTSP SETUP streamid=control",
        "RTSP ANNOUNCE","RTSP PLAY","RTSP request timed out","Audio port","Video port",
        "Control port","Control stream","Video stream","connection to RTSP"};
    for (unsigned i=0;i<sizeof(events)/sizeof(events[0]);i++)
        if (strstr(fmt,events[i])) { RM10Stamp('L',i+1,RM10Now(),0);break; }
}
// Local deterministic sample. No sockets and no access to user media.
static int rm10Sample(NSArray *parts) {
    if (![parts isKindOfClass:NSArray.class] || parts.count!=4) return 24;
    LENTRY nodes[4]={0};
    const int kinds[4]={BUFFER_TYPE_VPS,BUFFER_TYPE_SPS,BUFFER_TYPE_PPS,BUFFER_TYPE_PICDATA};
    NSMutableArray * __attribute__((objc_precise_lifetime)) chunks=[NSMutableArray new];
    DECODE_UNIT unit={.frameType=FRAME_TYPE_IDR,.bufferList=nodes};
    for (int i=0;i<4;i++) {
        if (![parts[i] isKindOfClass:NSString.class]) return 24;
        NSData *data=[[NSData alloc] initWithBase64EncodedString:parts[i] options:0];
        if (data.length<6 || data.length>524288) return 24;
        [chunks addObject:data];
        nodes[i].data=(char *)data.bytes;
        nodes[i].length=(int)data.length;
        nodes[i].bufferType=kinds[i];
        nodes[i].next=i==3 ? NULL : &nodes[i+1];
        unit.fullLength+=nodes[i].length;
    }
    if (rm10Setup(VIDEO_FORMAT_H265,2304,1440,60,NULL,0)) return 25;
    rm10Start();
    dispatch_sync(dispatch_get_main_queue(),^{
        if (!NSApp.mainMenu) NSApp.mainMenu=[[NSMenu alloc] initWithTitle:@"Test"];
        RM10InstallMenu();
    });
    for(int n=1;n<=180;n++) {
        if (n==1) RM10SetEnabled(YES);
        if (n==61 || n==121) {
            dispatch_sync(dispatch_get_main_queue(),^{
                NSMenu *menu=[NSApp.mainMenu itemWithTitle:@"RM10"].submenu;
                if (!menu) {
                    for (NSMenuItem *root in NSApp.mainMenu.itemArray)
                        if ([root.title hasPrefix:@"RM10"]) { menu=root.submenu; break; }
                }
                if ([menu.itemArray.firstObject.title isEqualToString:@"Adaptive 4:2:2"])
                    [menu performActionForItemAtIndex:0];
            });
            if (RM10Enabled()!=(n==121)) { rm10Stop();return 27; }
        }
        unit.frameNumber=n;
        unit.enqueueTimeMs=unit.receiveTimeMs=LiGetMillis();
        unit.presentationTimeMs=n*1000/60;
        if (rm10Receive(&unit)!=DR_OK) { rm10Stop();return 26; }
        usleep(16700);
    }
    (void)chunks.count;
    rm10Stop();
    return 0;
}

static int rm10Run(NSDictionary *p) {
    NSData *key=[[NSData alloc] initWithBase64EncodedString:p[@"key"] options:0];
    int seconds=[p[@"seconds"] intValue];
    if (key.length!=16 || seconds<3 || seconds>90 || ![p[@"url"] hasPrefix:@"rtsp"]) return 21;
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
    c.width=rm10Config.width; c.height=rm10Config.height; c.fps=60;
    c.bitrate=rm10Config.bitRate; c.packetSize=1200;
    c.supportedVideoFormats=VIDEO_FORMAT_H265;
    c.streamingRemotely=STREAM_CFG_LOCAL;
    c.audioConfiguration=AUDIO_CONFIGURATION_STEREO;
    c.encryptionFlags=ENCFLG_ALL;
    c.clientRefreshRateX100=6000;
    c.colorSpace=COLORSPACE_REC_709;
    memcpy(c.remoteInputAesKey,key.bytes,16);
    uint32_t idnet=htonl([p[@"kid"] unsignedIntValue]);
    memcpy(c.remoteInputAesIv,&idnet,4);
    cb.connectionTerminated=rm10Terminated; cb.stageStarting=rm10Stage; cb.logMessage=rm10Message;
    video.setup=rm10Setup; video.start=rm10Start; video.stop=rm10Stop;
    video.submitDecodeUnit=rm10Receive;
    video.capabilities=CAPABILITY_DIRECT_SUBMIT|CAPABILITY_PRESERVE_HEVC_SEI|CAPABILITY_REFERENCE_FRAME_INVALIDATION_HEVC|
                       CAPABILITY_REFERENCE_FRAME_INVALIDATION_AV1;
    audio.init=rm10Audio; audio.decodeAndPlaySample=rm10Discard;
    BOOL toggle=[p[@"toggle"] boolValue];
    RM10SetEnabled(YES);
    int rc=LiStartConnection(&s,&c,&cb,&video,&audio,NULL,0,NULL,0);
    if (rc) { RM10Stamp('E',0,RM10Now(),(uint32_t)rc); return 22; }
    uint64_t start=RM10Now();
    for (;!atomic_load(&rm10Ended);) {
        double elapsed=(RM10Now()-start)/1000000.0;
        if (elapsed>=seconds) break;
        BOOL on=!(toggle && elapsed>=seconds/3.0 && elapsed<2*seconds/3.0);
        if (on!=RM10Enabled()) RM10SetEnabled(on);
        usleep(5000);
    }
    LiStopConnection();
    return 0;
}
#import "RM10Pipe.h"
static int RM10Measure(BOOL pipeMode) {
    @autoreleasepool {
        struct rlimit noCore={0,0};
        if (setrlimit(RLIMIT_CORE,&noCore) || isatty(STDIN_FILENO)) return 19;
        struct stat st;
        if (pipeMode && (fstat(STDIN_FILENO,&st) || !S_ISFIFO(st.st_mode))) return 30;
        NSData *packet=pipeMode ? [@"{}" dataUsingEncoding:NSUTF8StringEncoding] : [NSFileHandle.fileHandleWithStandardInput readDataToEndOfFile];
        if (!packet.length || packet.length>1048576) return 20;
        NSDictionary *params=[NSJSONSerialization JSONObjectWithData:packet options:0 error:nil];
        if (![params isKindOfClass:NSDictionary.class]) return 20;
        rm10Testing=YES;
        [NSApplication sharedApplication];
        [NSApp setActivationPolicy:NSApplicationActivationPolicyAccessory];
        [NSApp finishLaunching];
        CGFloat scale=NSScreen.mainScreen.backingScaleFactor ?: 2;
        NSRect rect=NSMakeRect(0,0,2304/scale,1440/scale);
        NSPanel *window=[[NSPanel alloc] initWithContentRect:NSMakeRect(0,0,3,3)
            styleMask:NSWindowStyleMaskNonactivatingPanel|NSWindowStyleMaskBorderless
            backing:NSBackingStoreBuffered defer:NO];
        window.ignoresMouseEvents=YES;
        window.hidesOnDeactivate=NO;
        window.restorable=NO;
        window.hasShadow=NO;
        window.releasedWhenClosed=NO;
        window.backgroundColor=NSColor.clearColor;
        window.opaque=NO;
        NSView *screen=[[NSView alloc] initWithFrame:rect];
        screen.wantsLayer=YES;
        [window.contentView addSubview:screen];
        // Keep the drawable composited. Only a masked 3pt corner is onscreen.
        // The backing view stays at the full negotiated resolution.
        NSView *mask=[[NSView alloc] initWithFrame:rect];
        mask.wantsLayer=YES;
        mask.layer.backgroundColor=[NSColor colorWithWhite:0.10 alpha:1.0].CGColor;
        [window.contentView addSubview:mask];
        [window setFrameOrigin:NSScreen.mainScreen.frame.origin];
        window.level=NSFloatingWindowLevel;
        [window orderFrontRegardless];
        rm10Config=[StreamConfiguration new];
        rm10Config.appName=@"RM10 HDMI";
        RM10Configure(rm10Config);
        rm10Renderer=[[VideoDecoderRenderer alloc] initWithView:screen];
        dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED,0),^{
            @autoreleasepool {
                int rc=pipeMode ? rm10Pipe() : params[@"sample"] ? rm10Sample(params[@"sample"]) : rm10Run(params);
                usleep(160000);
                dispatch_async(dispatch_get_main_queue(),^{
                    [window orderOut:nil];
                    exit(rc);
                });
            }
        });
        [NSApp run];
        return 23;
    }
}
