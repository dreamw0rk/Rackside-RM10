// SPDX-License-Identifier: GPL-3.0-or-later
#import <QuartzCore/CATransaction.h>
#import <QuartzCore/CADisplayLink.h>
#import "Native.h"
#if !TARGET_OS_IOS
#import "PointerMetal.h"
#import "Loupe.h"
#endif
#if !TARGET_OS_SIMULATOR
#import "Spatial.h"
#endif
#import "Chroma444.h"
#include "Annex.h"
#import "AUBufferPool.h"
#include "FramePacer.h"
#include "DrawableBudget.h"
#include "PresentPredictor.h"
#include <mach/mach_time.h>

// Keep only timestamp history alive in Metal callbacks, never the renderer.
@interface PresentationClock : NSObject {
@public
    RNPresentHistory history;
    mach_timebase_info_data_t timebase;
}
@end
@implementation PresentationClock
@end

static inline uint64_t rnHostUS(void) {
    return (uint64_t)llround(CACurrentMediaTime()*1e6);
}

// Callback state outlives the renderer, with no layer-to-Video retain cycle.
@interface PaceClock : NSObject {
@public
    atomic_uint_fast64_t lastShown;
    unsigned waiting;
    uint64_t latest;
}
@end
@implementation PaceClock
@end
#import "RM10Color.h"

static CVMetalTextureRef texture(CVMetalTextureCacheRef cache,CVPixelBufferRef img,int plane) {
    CVMetalTextureRef tex=NULL;
    CVMetalTextureCacheCreateTextureFromImage(NULL,cache,img,NULL,
        plane ? MTLPixelFormatRG8Unorm : MTLPixelFormatR8Unorm,
        CVPixelBufferGetWidthOfPlane(img,plane),CVPixelBufferGetHeightOfPlane(img,plane),plane,&tex);
    return tex;
}

#import "MetalFrame.h"

#import "DisplayLoop.h"
@interface Video () <CAMetalDisplayLinkDelegate>
@end

// Do not retain the decoder from the run loop.
@interface RateTarget : NSObject
@property unsigned count;
@end
@implementation RateTarget
- (void)tick:(CADisplayLink *)link {
    if (measuring) stamp('H',++_count,nowUS(),(unsigned)lrint(1e6*fmax(0,link.targetTimestamp-link.timestamp)));
}
@end

// Only the small accumulator survives late drawable callbacks. Combining
// the sum and sample count keeps the one-second snapshot consistent.
@interface RNPresentationSamples : NSObject {
@public
    atomic_uint_fast64_t total;
    RNBucket bucket;
    unsigned prior;
    uint64_t last;
}
@end
@implementation RNPresentationSamples
- (instancetype)init {
    if ((self=[super init])) atomic_init(&total,0);
    return self;
}
@end
@implementation Video {
    CAMetalDisplayLink *_link;
    DisplayLoop *_loop;
    dispatch_semaphore_t _slot;
    BOOL _closing;
    CADisplayLink *_rate;
    unsigned _ticks;
    uint64_t _submitBy,_presentAt;
    BOOL _immediate,_offline;
    FramePacer _pacer;
    PresentationClock *_prediction;
    BOOL _reserve;
    RNDrawableBudget _budget;
    atomic_uint _depth;
    PaceClock *_feedback;
    uint64_t _lastSubmitted;
    PaceClock *_paceClock;

    NSMutableArray<id<MTLBuffer>> *_tilePool;
    PlanePair *_prior,*_side;
    id _activity;
    CAMetalLayer *_layer;
    id<MTLCommandQueue> _commands;
    id<MTLRenderPipelineState> _pipeline;
    dispatch_queue_t _render;
    CVMetalTextureCacheRef _cache;
    MetalFrame *_pending;
#if !TARGET_OS_IOS
    void (^_textFrame)(CVPixelBufferRef);
#endif
    BOOL _useGPU;
    id<MTLRenderPipelineState> _composite,_graphics;
    id<MTLComputePipelineState> _compare;
#if !TARGET_OS_SIMULATOR
    RNSpatial *_spatial;
#endif
    id<MTLLibrary> _effectsLibrary;
    atomic_uint _imageFlags;
    atomic_bool _spatialActive;
#if TARGET_OS_IOS
    atomic_int _iosMaxFPS;
    CGSize _lastInput,_lastOutput;
    BOOL _lastFX;
    atomic_uint _mobileFrames,_mobileGaps;
    uint32_t _mobileLast;
    BOOL _mobileSeen;
#else
    id<MTLRenderPipelineState> _effects[3],_lensPipeline;
    atomic_uint_fast64_t _lens;
    BOOL _refreshHints;
    id<MTLComputePipelineState> _pointerProbe;
    id<MTLRenderPipelineState> _pointerCover;
    NSMutableArray<id<MTLBuffer>> *_pointerHits;
#endif
    id<MTLTexture> _benchmark;
    BOOL _scheduled;
    VTDecompressionSessionRef _vt;
    CMVideoFormatDescriptionRef _format;
    RNAUPool *_auPool;
    RM10Color *_color;
    RNChroma444 *_rgb;
    id<MTLRenderPipelineState> _fullColor;
    atomic_int _chroma;
    atomic_bool _badFrame;
    CMVideoDimensions _encoded;
    atomic_uint _displayLimit, _wireFPS;
    atomic_uint_fast64_t _bytes;
    RNPresentationSamples *_samples;
    RNDisplayGate _gate;
}
- (void)setImageFlags:(unsigned)flags { atomic_store(&_imageFlags,flags); }
#if TARGET_OS_IOS
+ (void)checkSpatial:(void (^)(BOOL))completion {
#if TARGET_OS_SIMULATOR
    completion(NO);
#else
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED,0),^{
        @autoreleasepool {
            id<MTLDevice> gpu=MTLCreateSystemDefaultDevice();
            BOOL ok=RNCheckSpatial(gpu,[gpu newDefaultLibrary]);
            dispatch_async(dispatch_get_main_queue(),^{ completion(ok); });
        }
    });
#endif
}
#endif
- (BOOL)spatialActive { return atomic_load(&_spatialActive); }
- (instancetype)initWithLayer:(CAMetalLayer *)layer {
    return [self initWithLayer:layer policy:RNAdaptive];
}
- (instancetype)initWithLayer:(CAMetalLayer *)layer policy:(RNDisplayPolicy)policy {
    if (!(self=[super init])) return nil;
    _layer=layer;
    atomic_init(&_displayLimit,RNWireFPS);
    atomic_init(&_wireFPS,RNWireFPS);
    atomic_init(&_chroma,RNChromaAuto);
    atomic_init(&_bytes,0);
    if (!measuring) _samples=[RNPresentationSamples new];
    _auPool=[RNAUPool new];
    id<MTLDevice> gpu=MTLCreateSystemDefaultDevice();
    _layer.device=gpu;
    _layer.framebufferOnly=YES;
    _layer.pixelFormat=MTLPixelFormatBGRA8Unorm;
    _layer.drawableSize=CGSizeMake(W,H);
    _layer.maximumDrawableCount=2;
    const char *variantName=measuring ? getenv("RM10_VARIANT") : NULL;
    NSString *variant=variantName ? [NSString stringWithUTF8String:variantName] : nil;
    const char *cpuOnly=measuring ? getenv("RM10_CPU") : NULL;
    _offline=variant!=nil;
    BOOL wantsSync=variant ? [variant isEqual:@"link_sync"] : policy==RNDisplayLinkSync;
    BOOL wantsLink=wantsSync || (variant ? [variant isEqual:@"link"] : policy==RNDisplayLink);
#if TARGET_OS_IOS
    BOOL syncEnabled=YES;
#else
    const char *sync=measuring ? getenv("RM10_SYNC") : NULL;
    _layer.displaySyncEnabled=wantsSync || (sync && !strcmp(sync,"1"));
    BOOL syncEnabled=_layer.displaySyncEnabled;
#endif
    _layer.allowsNextDrawableTimeout=YES;
    _layer.contentsGravity=kCAGravityResizeAspect;
    _commands=[gpu newCommandQueue];
    NSError *err=nil;
#if TARGET_OS_IOS
    id<MTLLibrary> lib=[gpu newDefaultLibrary];
    if (!lib) return nil;
#else
    id<MTLLibrary> lib=[gpu newDefaultLibrary];
    if (!lib) {
        NSString *path=[NSBundle.mainBundle pathForResource:@"Video" ofType:@"metal"];
        NSString *source=[NSString stringWithContentsOfFile:path encoding:NSUTF8StringEncoding error:&err];
        if (!source.length) return nil;
        lib=[gpu newLibraryWithSource:source options:nil error:&err];
    }
#endif
    MTLRenderPipelineDescriptor *d=[MTLRenderPipelineDescriptor new];
    d.vertexFunction=[lib newFunctionWithName:@"plane"];
    d.fragmentFunction=[lib newFunctionWithName:@"convert709"];
    d.colorAttachments[0].pixelFormat=_layer.pixelFormat;
    atomic_init(&_imageFlags,0);
    atomic_init(&_spatialActive,false);
    if (!measuring) _effectsLibrary=lib;
#if !TARGET_OS_IOS
    atomic_init(&_lens,0);
    if (lib && !measuring) {
        MTLRenderPipelineDescriptor *lens=[d copy];
        lens.vertexFunction=[lib newFunctionWithName:@"lensQuad"];
        lens.fragmentFunction=[lib newFunctionWithName:@"lensColor"];
        if (lens.vertexFunction && lens.fragmentFunction)
            _lensPipeline=[gpu newRenderPipelineStateWithDescriptor:lens error:NULL];
        MTLRenderPipelineDescriptor *effect=[d copy];
        int i=0;
        for (NSString *name in @[@"text420",@"text422",@"text444"]) {
            effect.fragmentFunction=[lib newFunctionWithName:name];
            if (effect.fragmentFunction) _effects[i]=[gpu newRenderPipelineStateWithDescriptor:effect error:NULL];
            i++;
        }
    }
#endif
    if (lib) _pipeline=[gpu newRenderPipelineStateWithDescriptor:d error:&err];
    if (lib) {
        d.fragmentFunction=[lib newFunctionWithName:@"composite444"];
        if (d.fragmentFunction) _fullColor=[gpu newRenderPipelineStateWithDescriptor:d error:&err];
        id<MTLFunction> kernel=[lib newFunctionWithName:@"compare422"];
        if (kernel) _compare=[gpu newComputePipelineStateWithFunction:kernel error:&err];
        d.fragmentFunction=[lib newFunctionWithName:@"composite422"];
        if (d.fragmentFunction) _composite=[gpu newRenderPipelineStateWithDescriptor:d error:&err];
    }
#if !TARGET_OS_IOS
    if (lib && !measuring) {
        id<MTLFunction> probe=[lib newFunctionWithName:@"pointerProbe"];
        d.vertexFunction=[lib newFunctionWithName:@"pointerQuad"];
        d.fragmentFunction=[lib newFunctionWithName:@"pointerCover"];
        if (probe && d.vertexFunction && d.fragmentFunction) {
            _pointerProbe=[gpu newComputePipelineStateWithFunction:probe error:NULL];
            _pointerCover=[gpu newRenderPipelineStateWithDescriptor:d error:NULL];
            _pointerHits=[NSMutableArray array];
            for (unsigned i=0;i<3;i++) {
                id<MTLBuffer> hit=[gpu newBufferWithLength:sizeof(uint32_t) options:MTLResourceStorageModeShared];
                if (hit) [_pointerHits addObject:hit];
            }
        }
    }
#endif
    if (lib && !(measuring && getenv("RM10_COMPUTE"))) {
        MTLRenderPipelineDescriptor *p=[MTLRenderPipelineDescriptor new];
        p.vertexFunction=[lib newFunctionWithName:@"rejectChanged"];
        p.rasterizationEnabled=NO;
        _graphics=[gpu newRenderPipelineStateWithDescriptor:p error:&err];
        // Fall back to the compute comparator or the verified CPU path.
    }
    _useGPU=_composite && (_graphics || _compare.threadExecutionWidth==32) &&
        !(cpuOnly && !strcmp(cpuOnly,"1"));
    if (measuring && err) fprintf(stderr,"Metal: %s\n",err.localizedDescription.UTF8String);
    if (indicator) {
        MTLTextureDescriptor *target=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:
            _layer.pixelFormat width:W height:H mipmapped:NO];
        target.storageMode=MTLStorageModePrivate;
        target.usage=MTLTextureUsageRenderTarget;
        _benchmark=[gpu newTextureWithDescriptor:target];
        if (!_benchmark) return nil;
    }
    stamp('V',0,nowUS(),_useGPU+2*indicator+4*syncEnabled+8*(_useGPU && _graphics!=nil));
    if (!_commands || !_pipeline || CVMetalTextureCacheCreate(NULL,NULL,gpu,NULL,&_cache)) return nil;
    _render=dispatch_queue_create("local.mindw0rk.Prizma.draw",
        dispatch_queue_attr_make_with_qos_class(DISPATCH_QUEUE_SERIAL,QOS_CLASS_USER_INTERACTIVE,0));
    const char *mode = measuring ? getenv("RM10_PACE") : NULL;
    // Drive the panel at its highest useful rate, but submit each decoded
    // picture immediately. A 60 Hz source need not wait for a display tick.
    // Masked test windows cannot measure presentation and need no hint.
    if (!mode) mode=(measuring && !indicator) ? "base" : "both";
    if (wantsLink || !strcmp(mode,"activity") || !strcmp(mode,"both")) {
        _activity=[NSProcessInfo.processInfo beginActivityWithOptions:
            NSActivityUserInitiatedAllowingIdleSystemSleep|NSActivityLatencyCritical
            reason:@"Live KVM"];
    }
    if (!strcmp(mode,"triple")) _layer.maximumDrawableCount=3;
    _immediate=!strcmp(mode,"commit");
    if ([variant isEqual:@"triple"] || [variant isEqual:@"spare"]) _layer.maximumDrawableCount=3;
    _reserve=variant ? [variant isEqual:@"reserve"] : policy==RNReserve;
    atomic_init(&_depth,(unsigned)_layer.maximumDrawableCount);
    if (_reserve) _feedback=[PaceClock new];
    if (wantsLink) mode="metal";
    BOOL linked=!strcmp(mode,"metal");
    if (!linked && (variant ? [variant isEqual:@"adaptive"] : policy==RNAdaptive))
        _paceClock=[PaceClock new];
    if (variant ? [variant isEqual:@"predict"] : policy==RNPredict) {
        _prediction=[PresentationClock new];
        mach_timebase_info(&_prediction->timebase);
    }
    BOOL tuned=variant ? (_prediction || _reserve || wantsLink || _paceClock || [variant isEqual:@"tuned"] ||
                           [variant isEqual:@"fixed"] || [variant isEqual:@"spare"] || [variant isEqual:@"surface"]) : policy!=RNBaseline;
    if (tuned || [variant isEqual:@"pool"]) _tilePool=[NSMutableArray arrayWithCapacity:3];
    if (tuned) { _prior=[PlanePair new]; _side=[PlanePair new]; }
#if TARGET_OS_IOS
    // iOS follows the target screen. Keep submission independent of the handset refresh.
    float minimum=60, preferred=60;
    atomic_init(&_iosMaxFPS,0);
    (void)linked;
    if (!measuring) [self refreshDisplayHz:UIScreen.mainScreen.maximumFramesPerSecond];
#else
    NSView *view=[layer.delegate isKindOfClass:NSView.class] ? (NSView *)layer.delegate : nil;
    NSScreen *screen=view.window.screen ?: NSScreen.mainScreen;
    _refreshHints=!measuring && (!strcmp(mode,"hint") || !strcmp(mode,"both"));
    float hz=MIN(240,screen.maximumFramesPerSecond ?: 60);
    // Request the highest useful rate during a live session, without waiting
    // for display callbacks. A variable floor is a benchmark-only control.
    BOOL flexible=[variant isEqual:@"tuned"];
    float minimum=flexible ? MIN(80.0f,hz) : hz;
    float preferred=hz;
#if RN_OFFLINE_BENCH
    extern unsigned rnBenchRate(void);
    if (rnBenchRate()) minimum=preferred=MIN(hz,(float)rnBenchRate());
#endif
    CAFrameRateRange range=CAFrameRateRangeMake(minimum,preferred,preferred);
    if (linked) {
        _link=[[CAMetalDisplayLink alloc] initWithMetalLayer:layer];
        if (!_link) return nil;
        _link.preferredFrameLatency=1;
        _link.preferredFrameRateRange=range;
        _link.delegate=self;
        _loop=[DisplayLoop new];
        [_loop start:_link];
    } else if (hz>60 && (!strcmp(mode,"hint") || !strcmp(mode,"both"))) {
        RateTarget *target=[RateTarget new];
        _rate=view ? [view displayLinkWithTarget:target selector:@selector(tick:)] :
            [screen displayLinkWithTarget:target selector:@selector(tick:)];
        _rate.preferredFrameRateRange=range;
        [_rate addToRunLoop:NSRunLoop.mainRunLoop forMode:NSRunLoopCommonModes];
    }
#endif
    if (_offline) stamp('Y',0,nowUS(),_link?(unsigned)_link.preferredFrameLatency:0);
    if (_offline) stamp('Z',0,nowUS(),_paceClock!=nil);
    if (measuring && variant) stamp('F',0,nowUS(),(unsigned)minimum*1000+(unsigned)preferred);
    if (measuring && variant) stamp('O',0,nowUS(),(unsigned)_layer.maximumDrawableCount |
        ((_tilePool!=nil)<<4) | ((_prior!=nil)<<5) | (_layer.opaque<<6) | (syncEnabled<<7));
    _color=[RM10Color new];
    return _color ? self : nil;
}
- (void)setChroma:(RNChroma)mode { atomic_store(&_chroma,RNChromaPref(mode)); }
- (void)setDisplayFPS:(unsigned)fps {
    atomic_store(&_displayLimit,RNDisplayFPS(fps));
#if TARGET_OS_IOS
    NSInteger hz=atomic_load(&_iosMaxFPS);
    if (hz>0) [self refreshDisplayHz:hz];
#endif
}
- (void)setWireFPS:(unsigned)fps {
    unsigned rate=fps==120 ? 120u : RNWireFPS;
    atomic_store(&_wireFPS,rate);
    if (_render) dispatch_async(_render,^{ self->_pacer.frameUS=rate==120 ? 8333u : RNFrameUS; });
}
- (void)takeBucket:(RNBucket *)out {
    if (!_samples) { *out=(RNBucket){0}; return; }
    @synchronized(_samples) {
        *out=_samples->bucket;
        _samples->bucket=(RNBucket){0};
    }
}
#if TARGET_OS_IOS
- (void)refreshDisplayHz:(NSInteger)maxFPS {
#if !TARGET_OS_SIMULATOR
    if (measuring || maxFPS<=0) return;
    atomic_store(&_iosMaxFPS,(int)maxFPS);
    BOOL wantHint=maxFPS>60 && atomic_load(&_displayLimit)>30;
    float hz=MIN(120.0f,(float)maxFPS);
    __weak Video *weak=self;
    void (^apply)(void)=^{
        Video *s=weak;
        if (!s) return;
        [s->_rate invalidate];
        s->_rate=nil;
        if (wantHint) {
            s->_rate=[CADisplayLink displayLinkWithTarget:[RateTarget new] selector:@selector(tick:)];
            s->_rate.preferredFrameRateRange=CAFrameRateRangeMake(hz,hz,hz);
            [s->_rate addToRunLoop:NSRunLoop.mainRunLoop forMode:NSRunLoopCommonModes];
        }
    };
    if (NSThread.isMainThread) apply();
    else dispatch_async(dispatch_get_main_queue(),apply);
#else
    (void)maxFPS;
#endif
}
- (void)takeMobileFrames:(unsigned *)frames gaps:(unsigned *)gaps bytes:(uint64_t *)bytes {
    if (frames) *frames=atomic_exchange(&_mobileFrames,0);
    if (gaps) *gaps=atomic_exchange(&_mobileGaps,0);
    if (bytes) *bytes=[self takeBytes];
}
#endif
- (double)takePresentationMS {
    uint64_t value=_samples ? atomic_exchange(&_samples->total,0) : 0;
    uint64_t count=value&0xffffff;
    return count ? (value>>24)/(1000.0*count) : 0;
}
#if !TARGET_OS_IOS
- (void)refreshDisplay:(NSScreen *)screen {
    if (measuring || !screen) return;
    float hz=MIN(240,screen.maximumFramesPerSecond ?: 60);
    CAFrameRateRange range=CAFrameRateRangeMake(hz,hz,hz);
    if (_link) {
        [_loop updateRate:range link:_link];
    } else if (_refreshHints) {
        [_rate invalidate];
        _rate=nil;
        if (hz>60) {
            _rate=[screen displayLinkWithTarget:[RateTarget new] selector:@selector(tick:)];
            _rate.preferredFrameRateRange=range;
            [_rate addToRunLoop:NSRunLoop.mainRunLoop forMode:NSRunLoopCommonModes];
        }
    }
}
#endif
- (uint64_t)takeBytes { return atomic_exchange(&_bytes,0); }
- (void)resetDecoder {
    if (_vt) {
        VTDecompressionSessionWaitForAsynchronousFrames(_vt);
        VTDecompressionSessionInvalidate(_vt);
        CFRelease(_vt);
        _vt=NULL;
    }
    if (_format) { CFRelease(_format); _format=NULL; }
}
- (void)finish {
    [self resetDecoder];
    if (_loop) {
        @synchronized (self) {
            _closing=YES;
            _pending=nil;
            if (_slot) dispatch_semaphore_signal(_slot);
            _slot=nil;
        }
        [_loop stop];
    } else dispatch_sync(_render, ^{});
}
- (void)dealloc {
    [self resetDecoder];
    // Completion and teardown can be on a Metal callback thread.
    CADisplayLink *rate=_rate;
    [_loop stop];
    if (rate) dispatch_async(dispatch_get_main_queue(),^{
        [rate invalidate];
    });
    if (_activity) [NSProcessInfo.processInfo endActivity:_activity];
    if (_cache) CFRelease(_cache);
}
- (BOOL)configure:(const uint8_t **)ps lengths:(size_t *)sizes {
    CMVideoFormatDescriptionRef fmt=NULL;
    if (!ps[0] || !ps[1] || !ps[2] ||
        CMVideoFormatDescriptionCreateFromHEVCParameterSets(NULL,3,ps,sizes,4,NULL,&fmt)) return NO;
    CMVideoDimensions dim=CMVideoFormatDescriptionGetDimensions(fmt);
    if (!RNKnownSize(dim.width,dim.height) || (_offline && (dim.width!=W || dim.height!=H))) { CFRelease(fmt); return NO; }
    if (_vt && CFEqual(_format,fmt)) { CFRelease(fmt); return YES; }
    [self resetDecoder];
    _format=fmt;
    if (_encoded.width!=dim.width || _encoded.height!=dim.height) {
        _color=[[RM10Color alloc] initWithWidth:dim.width height:dim.height];
        _rgb=nil;
        _encoded=dim;
        if (measuring && !_offline) stamp('L',0,nowUS(),(unsigned)(dim.width<<16 | dim.height));
        _gate=(RNDisplayGate){0};
        CGSize size=CGSizeMake(dim.width,dim.height);
        void (^change)(CGSize)=self.sizeChanged;
        if (change) dispatch_async(dispatch_get_main_queue(),^{ change(size); });
        else if (!_offline) dispatch_async(dispatch_get_main_queue(),^{ self->_layer.drawableSize=size; });
    }
    NSDictionary *spec=@{(id)kVTVideoDecoderSpecification_RequireHardwareAcceleratedVideoDecoder:@YES};
    NSDictionary *out=@{(id)kCVPixelBufferPixelFormatTypeKey:@(kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange),
                        (id)kCVPixelBufferMetalCompatibilityKey:@YES,
                        (id)kCVPixelBufferIOSurfacePropertiesKey:@{}};
    if (VTDecompressionSessionCreate(NULL,fmt,(__bridge CFDictionaryRef)spec,
        (__bridge CFDictionaryRef)out,NULL,&_vt)) { [self resetDecoder]; return NO; }
    VTSessionSetProperty(_vt,kVTDecompressionPropertyKey_RealTime,kCFBooleanTrue);
    return YES;
}

// The receive queue only replaces one pending surface. Acquire the drawable
// before taking that surface so a blocked nextDrawable does not age it.
- (void)metalDisplayLink:(CAMetalDisplayLink *)link needsUpdate:(CAMetalDisplayLinkUpdate *)update {
    uint64_t tick=nowUS();
    double ref=CACurrentMediaTime();
    if (measuring) stamp('H',++_ticks,tick,0);
    id<CAMetalDrawable> drawable=update.drawable;
    if (!drawable) return;
    const double deadline=update.targetTimestamp;
    // A callback often precedes the next decode by only a few ms. Allow
    // that picture to use this refresh, leaving time for encoding commands.
    double budget=fmin(0.016,deadline-ref-0.001);
    dispatch_semaphore_t ready=nil;
    @synchronized (self) {
        if (_closing) return;
        if (!_pending && budget>0) _slot=ready=dispatch_semaphore_create(0);
    }
    if (ready) dispatch_semaphore_wait(ready,dispatch_time(DISPATCH_TIME_NOW,(int64_t)(budget*1e9)));
    MetalFrame *frame;
    @synchronized (self) {
        _slot=nil;
        if (_closing || !_pending || deadline-CACurrentMediaTime()<0.00035) return;
        frame=_pending;
        _pending=nil;
    }
    if (_offline) {
        _submitBy=tick+llround((deadline-ref)*1e6);
        _presentAt=tick+llround((update.targetPresentationTimestamp-ref)*1e6);
        stamp('A',frame->number,nowUS(),_ticks);
    }
    [self draw:frame drawable:drawable];
}
#if !TARGET_OS_IOS
- (BOOL)hasLoupe { return _lensPipeline!=nil; }
- (void)setLoupePoint:(CGPoint)uv displayedSize:(CGSize)size {
    atomic_store_explicit(&_lens,PZLensPosition(uv,size),memory_order_relaxed);
}
- (void)requestTextFrame:(void (^)(CVPixelBufferRef))handler {
    @synchronized (self) { _textFrame=[handler copy]; }
}
#endif
- (void)enqueue:(MetalFrame *)next {
    @synchronized (self) {
        if (_closing) return;
#if !TARGET_OS_IOS
        if (_textFrame) {
            void (^handler)(CVPixelBufferRef)=_textFrame;
            _textFrame=nil;
            CVPixelBufferRef image=CVPixelBufferRetain(next->image);
            dispatch_async(dispatch_get_main_queue(),^{
                handler(image);
                CVPixelBufferRelease(image);
            });
        }
#endif
        _pending=next;
        if (_link) {
            if (_slot) dispatch_semaphore_signal(_slot);
            _slot=nil;
            return;
        }
        if (_scheduled) return;
        _scheduled=YES;
    }
    dispatch_async(_render,^{
        for (;;) @autoreleasepool {
#if RN_OFFLINE_BENCH
            unsigned testNumber;
#endif
            @synchronized (self) {
                if (!self->_pending) { self->_scheduled=NO; return; }
#if RN_OFFLINE_BENCH
                testNumber=self->_pending->number;
#endif
            }
#if RN_OFFLINE_BENCH
            extern void rnTestHold(CAMetalLayer *,unsigned);
            rnTestHold(self->_layer,testNumber);
#endif
            BOOL timed=measuring || self->_reserve;
            unsigned depth=timed ? atomic_load(&self->_depth) : 2;
            BOOL pending=self->_reserve && self->_lastSubmitted>atomic_load(&self->_feedback->lastShown);
            uint64_t before=timed?nowUS():0;
            id<CAMetalDrawable> drawable=[self->_layer nextDrawable];
            uint64_t acquired=timed?nowUS():0;
            MetalFrame *frame;
            @synchronized (self) {
                frame=self->_pending;
                self->_pending=nil;
            }
            if (measuring && frame) {
                stamp('A',frame->number,before,0);
                stamp('a',frame->number,acquired,drawable!=nil);
                stamp('d',frame->number,before,(unsigned)self->_layer.maximumDrawableCount|(pending<<4));
            }
            if (drawable && frame) {
                [self draw:frame drawable:drawable];
                if (self->_reserve) {
                    BOOL fast=atomic_load(&self->_wireFPS)==120 && atomic_load(&self->_displayLimit)==120;
                    unsigned limit=rnSelectDrawableLimit(&self->_budget,depth,frame->arrival,acquired-before,
                        atomic_load(&self->_feedback->lastShown),pending,fast);
                    if (measuring) stamp('r',frame->number,nowUS(),limit);
                    if (limit) {
                        // The layer is hosted by AppKit. No main-thread waits on the decoder
                        // or renderer, and no synchronous hop in the opposite direction.
                        dispatch_async(dispatch_get_main_queue(),^{
                            [CATransaction begin];
                            [CATransaction setDisableActions:YES];
                            self->_layer.maximumDrawableCount=limit;
                            [CATransaction commit];
                            atomic_store(&self->_depth,(unsigned)self->_layer.maximumDrawableCount);
                        });
                    }
                }
            }
        }
    });
}
static unsigned matchedTiles(id<MTLBuffer> buffer) {
    const uint8_t *v=buffer.contents;
    unsigned n=0;
    for (unsigned i=0;i<buffer.length;i++) n+=v[i];
    return n;
}
#if !TARGET_OS_SIMULATOR
static BOOL hasMatchedTile(id<MTLBuffer> buffer) {
    return buffer && memchr(buffer.contents,1,buffer.length)!=NULL;
}
#endif
- (void)draw:(MetalFrame *)frame drawable:(id<CAMetalDrawable>)drawable {
    if (_offline) stamp('L',frame->number,nowUS(),
        (unsigned)(drawable.texture.width<<16 | drawable.texture.height));
    id<MTLCommandBuffer> buf=[_commands commandBuffer];
    if (!buf || !mapPlanes(frame,_cache,frame->image,0)) return;
    if (indicator && (_benchmark.width!=CVPixelBufferGetWidth(frame->image) ||
                      _benchmark.height!=CVPixelBufferGetHeight(frame->image))) {
        MTLTextureDescriptor *target=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:
            _layer.pixelFormat width:CVPixelBufferGetWidth(frame->image)
            height:CVPixelBufferGetHeight(frame->image) mipmapped:NO];
        target.storageMode=MTLStorageModePrivate;
        target.usage=MTLTextureUsageRenderTarget;
        _benchmark=[_layer.device newTextureWithDescriptor:target];
        if (!_benchmark) return;
    }
    unsigned n=frame->number;
    // The fixed-grid shader addresses pixel coordinates directly. During a
    // resize only the normalized base shader is safe on mismatched surfaces.
    CGSize size=CGSizeMake(CVPixelBufferGetWidth(frame->image),CVPixelBufferGetHeight(frame->image));
    id<MTLTexture> target=indicator ? _benchmark : drawable.texture;
    BOOL usingFX=NO;
#if !TARGET_OS_SIMULATOR
    unsigned effects=atomic_load(&_imageFlags);
    id<MTLTexture> source=nil;
    if (!(effects&RNSpatialFlag)) _spatial=nil;
    else if (!indicator && !measuring && target.width>size.width && target.height>size.height) {
        if (!_spatial) _spatial=[[RNSpatial alloc] initWithDevice:_layer.device library:_effectsLibrary];
        source=[_spatial prepare:target source:size];
        if (source) target=source;
    }
    usingFX=source && _spatial.active;
#endif
    atomic_store(&_spatialActive,usingFX);
    RNChroma active=atomic_load(&adaptive) && target.width==size.width && target.height==size.height ?
        RNChromaForSize(size,atomic_load(&_chroma)) : RNBase;
    // At 2304x1440 both formats are legal. Never feed an RGB side picture
    // to the 422 comparator or use a 422 mask with the RGB fragment shader.
    BOOL enabled=active==RNAdaptive422 && !frame->chroma444;
    BOOL full=frame->chroma444 && (RNRGB(active) || (active==RNAdaptive422 && atomic_load(&_chroma)==RNChromaAuto)) &&
        _fullColor && frame->detail && frame->matched &&
        CVPixelBufferGetWidth(frame->detail)==target.width && CVPixelBufferGetHeight(frame->detail)==target.height &&
        mapPlanes(frame,_cache,frame->detail,2);
    BOOL gpu=enabled && _useGPU && matchPlanes(frame,_compare,_graphics,buf,_cache,_tilePool,_prior,_side,_offline);
    if (_prior) {
        [_prior save:frame image:(enabled ? frame->image : NULL) at:0];
        if (!enabled) [_side clear];
    }
    if (_offline && gpu) stamp('U',n,nowUS(),frame->maskLease && frame->maskLease->reused);
    id<MTLTexture> legacy=enabled && !_useGPU ? RM10Texture(frame->image,_cache,buf) : nil;
    BOOL candidate=full || gpu || legacy!=nil;
#if !TARGET_OS_IOS
    RNPoint points[RNPointerCapacity];
    uint64_t epoch=0;
    Screen *screen=self.pointerScreen;
    unsigned count=screen && _pointerProbe && _pointerCover ?
        [screen pointerTargets:points size:size epoch:&epoch] : 0;
    id<MTLBuffer> hit=nil;
    if (count) {
        NSMutableArray *pool=_pointerHits;
        @synchronized(pool) {
            hit=pool.lastObject;
            if (hit) [pool removeLastObject];
        }
        if (hit) {
            RNProbePointer(buf,_pointerProbe,[frame plane:0],[frame plane:1],points,count,hit);
            __weak Screen *view=screen;
            [buf addCompletedHandler:^(id<MTLCommandBuffer> completed) {
                RNPointerKind found=completed.status==MTLCommandBufferStatusCompleted ?
                    RNPointerResult(*(const uint32_t *)hit.contents,count) : RNRemotePointer;
                @synchronized(pool) { [pool addObject:hit]; }
                dispatch_async(dispatch_get_main_queue(),^{ [view pointerMatch:found epoch:epoch]; });
            }];
        }
    }
#endif
    MTLRenderPassDescriptor *pass=[MTLRenderPassDescriptor renderPassDescriptor];
    pass.colorAttachments[0].texture=target;
    pass.colorAttachments[0].loadAction=MTLLoadActionDontCare;
    pass.colorAttachments[0].storeAction=MTLStoreActionStore;
    id<MTLRenderCommandEncoder> enc=[buf renderCommandEncoderWithDescriptor:pass];
    id<MTLRenderPipelineState> pipeline=full?_fullColor:(gpu?_composite:_pipeline);
#if !TARGET_OS_IOS
    if ((effects&511) && target.width==size.width && target.height==size.height) {
        id<MTLRenderPipelineState> effect=_effects[full?2:gpu?1:0];
        if (effect) {
            pipeline=effect;
            [enc setFragmentBytes:&effects length:sizeof(effects) atIndex:1];
        }
    }
#endif
    [enc setRenderPipelineState:pipeline];
    [enc setFragmentTexture:[frame plane:0] atIndex:0];
    [enc setFragmentTexture:legacy ?: [frame plane:1] atIndex:1];
    if (gpu || full) {
        [enc setFragmentTexture:[frame plane:2] atIndex:2];
        [enc setFragmentTexture:[frame plane:3] atIndex:3];
        if (full) [enc setFragmentBytes:frame->mask length:RN444MaskBytes atIndex:0];
        else [enc setFragmentBuffer:frame->valid offset:0 atIndex:0];
    }
    [enc drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
#if !TARGET_OS_IOS
    if (hit) RNCoverPointer(enc,_pointerCover,[frame plane:0],[frame plane:1],points,count,hit);
    uint64_t lens=_lensPipeline ? atomic_load_explicit(&_lens,memory_order_relaxed) : 0;
    if (lens && !source) PZDrawLoupe(enc,_lensPipeline,[frame plane:0],[frame plane:1],lens);
#endif
    [enc endEncoding];
#if !TARGET_OS_SIMULATOR
    if (source) [_spatial encode:buf to:drawable.texture];
#if !TARGET_OS_IOS
    if (source && lens) {
        pass.colorAttachments[0].texture=drawable.texture;
        pass.colorAttachments[0].loadAction=MTLLoadActionLoad;
        id<MTLRenderCommandEncoder> overlay=[buf renderCommandEncoderWithDescriptor:pass];
        PZDrawLoupe(overlay,_lensPipeline,[frame plane:0],[frame plane:1],lens);
        [overlay endEncoding];
    }
#endif
#endif
#if TARGET_OS_IOS
    CGSize output=CGSizeMake(drawable.texture.width,drawable.texture.height);
    if (_lastFX!=usingFX || !CGSizeEqualToSize(_lastInput,size) || !CGSizeEqualToSize(_lastOutput,output)) {
        _lastFX=usingFX; _lastInput=size; _lastOutput=output;
        void (^changed)(CGSize,CGSize,BOOL)=self.outputChanged;
        __weak Video *weakOwner=self;
        if (changed) [buf addCompletedHandler:^(id<MTLCommandBuffer> b) {
            if (b.status==MTLCommandBufferStatusCompleted)
                dispatch_async(dispatch_get_main_queue(),^{ changed(size,output,usingFX); });
            else {
                // Retry reporting after a failed first frame. Direct touch
                // remains gated until the matching grid has reached the GPU.
                Video *owner=weakOwner;
                if (owner) dispatch_async(owner->_render,^{ owner->_lastInput=CGSizeZero; });
            }
        }];
    }
#endif
    if (indicator) {
        // No part of the HDMI texture is ever sampled into the indicator.
        MTLRenderPassDescriptor *clear=[MTLRenderPassDescriptor renderPassDescriptor];
        clear.colorAttachments[0].texture=drawable.texture;
        clear.colorAttachments[0].loadAction=MTLLoadActionClear;
        clear.colorAttachments[0].storeAction=MTLStoreActionStore;
        clear.colorAttachments[0].clearColor=MTLClearColorMake(0.07,0.28+(n%4)*0.002,0.33,1);
        [[buf renderCommandEncoderWithDescriptor:clear] endEncoding];
    }
    uint64_t queued=nowUS();
    stamp('Q',n,queued,candidate);
    RNPresentationSamples *samples=_samples;
    BOOL offline=_offline;
    [buf addCompletedHandler:^(id<MTLCommandBuffer> b){
        if (b.status!=MTLCommandBufferStatusCompleted) return;
        unsigned good=gpu?matchedTiles(frame->valid):((full || legacy)?frame->matched:0);
        if (measuring) {
            double delta=b.GPUEndTime>0 ? (b.GPUEndTime-CACurrentMediaTime())*1e6 : 0;
            uint64_t t=(uint64_t)(nowUS()+delta);
            if (b.GPUStartTime>0 && b.GPUEndTime>=b.GPUStartTime)
                stamp('K',n,t-(uint64_t)lrint(1e6*(b.GPUEndTime-b.GPUStartTime)),0);
            stamp('B',n,t,good);
            stamp('G',n,t,good>0);
#if RN_OFFLINE_BENCH
            // Use the same host-time epoch as NSScreen. Keep the original
            // timestamps on the receive clock for backwards-compatible totals.
            if (offline && b.GPUEndTime>0) stamp('g',n,llround(1e6*b.GPUEndTime),0);
#endif
        } else {
            if (samples && b.GPUEndTime>0 && b.GPUStartTime>0) {
                double offset=(double)nowUS()-CACurrentMediaTime()*1e6;
                uint64_t end=(uint64_t)(b.GPUEndTime*1e6+offset);
                @synchronized(samples) {
                    RNPush(&samples->bucket.stages[RNQueue],queued,(uint64_t)(b.GPUStartTime*1e6+offset));
                    RNPush(&samples->bucket.stages[RNGPU],(uint64_t)(b.GPUStartTime*1e6+offset),end);
                    RNPush(&samples->bucket.stages[RNClient],frame->arrival,end);
                }
            }
            atomic_fetch_add(&completed,1);
            if (good) atomic_fetch_add(&colored,1);
        }
    }];
    uint64_t arrival=frame->arrival;
    PaceClock *clock=_paceClock;
    PaceClock *feedback=clock ?: _feedback;
    if (_reserve) _lastSubmitted=arrival;
    TileMask *lease=gpu?frame->maskLease:nil;
    id<MTLBuffer> tiles=gpu?frame->valid:nil;
    PresentationClock *prediction=_prediction;
    RNPresentPlan timing={0};
    if (prediction) {
        @synchronized(prediction) {
            timing=rnPlanPresent(&prediction->history,rnHostUS());
        }
#if RN_OFFLINE_BENCH
        if (offline) {
            stamp('j',n,timing.now,timing.rescue);
            stamp('f',n,timing.forecast,0);
            stamp('t',n,timing.call,0);
            stamp('i',n,timing.previous,0);
        }
#endif
    }
#if TARGET_OS_SIMULATOR
    // Simulator drawables have no presentation timestamps. GPU completion
    // still owns frame resources, so do not invent a display timestamp.
    (void)feedback; (void)lease; (void)tiles; (void)samples; (void)offline;
#else
    [drawable addPresentedHandler:^(id<MTLDrawable> shown) {
        if (prediction) {
            uint64_t when=shown.presentedTime>0 ? llround(1e6*shown.presentedTime) : 0;
            @synchronized(prediction) { rnPresented(&prediction->history,timing,when); }
        }
        if (feedback && shown.presentedTime>0) {
            uint_fast64_t last=atomic_load(&feedback->lastShown);
            while (last<arrival && !atomic_compare_exchange_weak(&feedback->lastShown,&last,arrival)) {}
        }
        if (offline) stamp('p',n,nowUS(),shown.presentedTime>0);
        if (offline && shown.presentedTime<=0) stamp('z',n,nowUS(),0);
        if (shown.presentedTime>0) {
            double delta=(shown.presentedTime-CACurrentMediaTime())*1e6;
            // The lease prevents reuse until this callback and GPU completion.
            BOOL enhanced=tiles ? hasMatchedTile(lease ? lease->buffer : tiles) : candidate;
            uint64_t when=(uint64_t)(nowUS()+delta);
            stamp('P',n,when,enhanced);
            if (samples) @synchronized(samples) {
                // Presentation callbacks may outlive a connection. Keep both
                // counts on the same per-video snapshot as its timestamps.
                ++samples->bucket.shown;
                if (enhanced) ++samples->bucket.detailed;
                RNPush(&samples->bucket.stages[RNShown],arrival,when);
            }
            if (samples && when>=arrival)
                atomic_fetch_add_explicit(&samples->total,((when-arrival)<<24)|1,memory_order_relaxed);
#if RN_OFFLINE_BENCH
            if (offline) stamp('v',n,llround(1e6*shown.presentedTime),0);
#endif
            atomic_fetch_add(&presented,1);
            if (enhanced) atomic_fetch_add(&applied,1);
        }
    }];
#endif
    unsigned plan=0;
    if (clock) {
        uint64_t start=nowUS();
        plan=decidePace(&_pacer,n,arrival,start,atomic_load(&clock->lastShown));
        // Do not overtake a previously deferred drawable if its completion
        // callback is still pending. This is bounded by the two drawable slots.
        @synchronized(clock) {
            if (clock->waiting && !(plan&RNAfterGPU)) plan|=RNOrdered|RNAfterGPU;
            if (plan&RNAfterGPU) clock->waiting++;
        }
        if (_offline) {
            stamp('J',n,start,plan);
            stamp('E',n,nowUS(),_pacer.jitter);
        }
    }
    if (plan&RNAfterGPU) {
        // Resolve presentation on completion, without sleeping the receive or
        // render queue. A failed command always releases its ordering guard.
        [buf addCompletedHandler:^(id<MTLCommandBuffer> b) {
            @synchronized(clock) {
                if (b.status==MTLCommandBufferStatusCompleted && arrival>clock->latest) {
                    clock->latest=arrival;
                    [drawable present];
                }
                clock->waiting--;
            }
        }];
        [buf commit];
    } else if (timing.call) {
        // Commit immediately. Only the serial render queue waits, never
        // VideoToolbox, the main thread, or Metal's own callback threads.
        // Do not allow a younger present to overtake this drawable.
        [buf commit];
        [buf waitUntilScheduled];
        if (buf.status==MTLCommandBufferStatusError) return;
        uint64_t ticks=mach_absolute_time(), now=rnHostUS();
        if (now<timing.call) {
            mach_timebase_info_data_t tb=prediction->timebase;
            mach_wait_until(ticks+(timing.call-now)*1000*tb.denom/tb.numer);
        }
#if RN_OFFLINE_BENCH
        uint64_t called=offline ? rnHostUS() : 0;
#endif
        [drawable present];
#if RN_OFFLINE_BENCH
        if (offline) stamp('y',n,called,0);
#endif
    } else if (_immediate || _link) {
        // A link drawable already belongs to a specific display update.
        // Commit first, then call present directly before targetTimestamp.
        [buf commit];
        [drawable present];
        if (_offline && _link) {
            stamp('T',n,_submitBy,0);
            stamp('N',n,_presentAt,0);
            stamp('S',n,nowUS(),0);
        }
    } else {
        [buf presentDrawable:drawable];
        [buf commit];
    }
}
- (int)receive:(PDECODE_UNIT)unit {
    const int n=unit->fullLength;
    const unsigned idn=unit->frameNumber;
    uint64_t arrived=nowUS();
    stamp('R',idn,arrived,n);
    if (n<6 || n>8388608) return DR_NEED_IDR;
    if (atomic_exchange(&_badFrame,false)) {
        [self resetDecoder];
        if (unit->frameType!=FRAME_TYPE_IDR) return DR_NEED_IDR;
    }
    RNAUBuffer *auBuf=[_auPool acquire:(size_t)n];
    if (!auBuf) return DR_NEED_IDR;
    uint8_t *au=auBuf->bytes;
    int done=0;
    for (PLENTRY b=unit->bufferList;b;b=b->next) {
        if (!b->data || b->length<=0 || b->length>n-done) { [_auPool recycle:auBuf]; return DR_NEED_IDR; }
        memcpy(au+done,b->data,b->length);
        done+=b->length;
    }
    Nals a;
    if (done!=n || !inspectAU(au,n,&a)) { [_auPool recycle:auBuf]; return DR_NEED_IDR; }
    if (((a.ps[0] || a.ps[1] || a.ps[2]) && ![self configure:a.ps lengths:a.sizes]) || !_vt) {
        [_auPool recycle:auBuf]; return DR_NEED_IDR;
    }
    if (!measuring) atomic_fetch_add(&_bytes,(unsigned)n);
    if (_samples) @synchronized(_samples) {
        RNBucket *b=&_samples->bucket;
        b->arrived++;
        uint64_t stallUS=atomic_load(&_wireFPS)==120 ? 15000u : 25000u;
        if (_samples->last && arrived>_samples->last+stallUS) b->stalls++;
        unsigned delta=idn-_samples->prior;
        if (_samples->last && delta>1 && delta<10000) b->gaps+=delta-1;
        _samples->prior=idn; _samples->last=arrived;
        if (unit->frameHostProcessingLatency)
            RNPush(&b->stages[RNHost],0,100ull*unit->frameHostProcessingLatency);
        if (unit->receiveTimeUs)
            RNPush(&b->stages[RNAssembly],unit->receiveTimeUs,unit->enqueueTimeUs);
    }
#if !TARGET_OS_IOS
    if (measuring && unit->frameHostProcessingLatency)
        stamp('X',idn,arrived,100u*unit->frameHostProcessingLatency);
    if (measuring && unit->receiveTimeUs && unit->enqueueTimeUs>=unit->receiveTimeUs)
        stamp('Y',idn,arrived,(unsigned)(unit->enqueueTimeUs-unit->receiveTimeUs));
#else
    if (!measuring) {
        atomic_fetch_add(&_mobileFrames,1);
        unsigned delta=idn-_mobileLast;
        if (_mobileSeen && delta>1 && delta<10000) atomic_fetch_add(&_mobileGaps,delta-1);
        _mobileLast=idn;
        _mobileSeen=YES;
    }
#endif
    CMVideoDimensions dim=_encoded;
    bool wide=dim.width==W && dim.height==H;
    bool grid=grid_version(dim.width,dim.height)!=0;
    RNChroma mode=atomic_load(&adaptive) ? RNChromaForSize(CGSizeMake(dim.width,dim.height),atomic_load(&_chroma)) : RNBase;
    RN444Tag tag={0};
    if ((RNRGB(mode) || ((wide || (dim.width==1920 && dim.height==1080)) && mode==RNAdaptive422 && atomic_load(&_chroma)==RNChromaAuto)) && a.suffix && _fullColor) {
        if (!_rgb) _rgb=[[RNChroma444 alloc] initWithWide:wide];
        tag=[_rgb parse:au length:n];
    }
    bool enabled=mode==RNAdaptive422 || tag.generation;
    const uint32_t gen=grid && mode==RNAdaptive422 && !tag.generation && a.suffix ? [_color prepare:au length:n] : tag.generation;
    if (measuring) stamp('M',idn,nowUS(),a.suffix+2*!!gen+4*a.compact+8*enabled);
    unsigned limit=atomic_load(&_displayLimit);
    unsigned wire=atomic_load(&_wireFPS);
    bool render=dim.width==3440 ? RNRenderUltra(&_gate,limit,idn) : RNShouldRenderWire(&_gate,wire,limit,idn);
    RNAUBuffer *vclBuf=nil;
    size_t blockLen=0;
    if (a.compact) {
        if (!packAU(au,n,&a)) { [_auPool recycle:auBuf]; return DR_NEED_IDR; }
        vclBuf=auBuf;
        blockLen=(size_t)n;
    } else {
        vclBuf=[_auPool acquire:a.length];
        if (!vclBuf || !packAUBuffer(au,n,&a,vclBuf->bytes)) {
            if (vclBuf) [_auPool recycle:vclBuf];
            [_auPool recycle:auBuf];
            return DR_NEED_IDR;
        }
        [_auPool recycle:auBuf];
        blockLen=a.length;
    }
    size_t used=a.length;
    CMBlockBufferRef block=rnCreateBlockBuffer(vclBuf,blockLen,a.offset,used);
    if (!block) return DR_NEED_IDR;
    CMSampleBufferRef sample=NULL;
    OSStatus err=CMSampleBufferCreateReady(NULL,block,_format,1,0,NULL,1,&used,&sample);
    CFRelease(block);
    if (err) return DR_NEED_IDR;
    uint64_t decodeStart=nowUS();
    err=VTDecompressionSessionDecodeFrameWithOutputHandler(_vt,sample,
        kVTDecodeFrame_EnableAsynchronousDecompression,NULL,
        ^(OSStatus status,VTDecodeInfoFlags f,CVImageBufferRef image,CMTime pts,CMTime duration) {
            @autoreleasepool {
                if (status || !image) { atomic_store(&self->_badFrame,true); return; }
                if (!nv12Surface(image,dim)) { atomic_store(&self->_badFrame,true); return; }
                if (self->_samples) @synchronized(self->_samples) {
                    RNPush(&self->_samples->bucket.stages[RNDecode],decodeStart,nowUS());
                }
                MetalFrame *frame=[MetalFrame new];
                frame->image=CVPixelBufferRetain(image);
                frame->number=idn;
                frame->arrival=arrived;
                frame->generation=atomic_load(&adaptive)?gen:0;
                frame->chroma444=tag.generation!=0 || RNRGB(mode);
                if (frame->chroma444 && tag.generation && render && frame->generation) {
                    frame->detail=[self->_rgb copyDetail:tag.generation];
                    if (frame->detail) {
                        frame->matched=tag.tiles;
                        memcpy(frame->mask,tag.mask,sizeof(tag.mask));
                    }
                } else if (!frame->chroma444 && grid && self->_useGPU) {
                    frame->detail=[self->_color copySelectedDetail:image number:idn
                        generation:frame->generation previous:&frame->previous mask:frame->mask];
                } else if (!frame->chroma444 && wide) {
                    [self->_color attach:image number:idn generation:frame->generation matched:&frame->matched];
                }
                // D indicates decoder readiness. B and G report exact coverage
                // after the GPU comparison, without a wait on this thread.
                stamp('D',idn,nowUS(),(gen?2:0)+(frame->detail!=NULL || frame->matched!=0));
                if (render) [self enqueue:frame];
            }
        });
    CFRelease(sample);
    if (err) { [self resetDecoder]; return DR_NEED_IDR; }
    return DR_OK;
}
@end
