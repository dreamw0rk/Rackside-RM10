// SPDX-License-Identifier: GPL-3.0-or-later
// Entirely synthetic, no display, session, network or HDMI access.
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#import "Spatial.h"
#import "Upscale.h"
#import "Loupe.h"
#include <assert.h>
#include <math.h>
static BOOL fastScale;
static id<MTLDevice> device;
static id<MTLCommandQueue> queue;
static id<MTLLibrary> library;
static id<MTLTexture> texture(unsigned w,unsigned h,MTLPixelFormat fmt,BOOL out) {
    MTLTextureDescriptor *d=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:fmt width:w height:h mipmapped:NO];
    d.usage=out ? MTLTextureUsageRenderTarget : MTLTextureUsageShaderRead;
    d.storageMode=MTLStorageModeShared;
    id<MTLTexture> t=[device newTextureWithDescriptor:d];
    assert(t);
    return t;
}
static id<MTLRenderPipelineState> shader(NSString *name) {
    MTLRenderPipelineDescriptor *d=[MTLRenderPipelineDescriptor new];
    d.vertexFunction=[library newFunctionWithName:[name hasPrefix:@"lens"] ? @"lensQuad" : @"plane"];
    d.fragmentFunction=[library newFunctionWithName:name];
    d.colorAttachments[0].pixelFormat=MTLPixelFormatBGRA8Unorm;
    NSError *error=nil;
    id<MTLRenderPipelineState> pipeline=[device newRenderPipelineStateWithDescriptor:d error:&error];
    if (error) NSLog(@"%@",error);
    assert(pipeline);
    return pipeline;
}
// The loupe must reproduce the very same source pixel, including the 422
// plane boundary and revoked tiles. The larger overlay mimics the second
// render pass after MetalFX, without using a drawable or a display.
static void checkLens(NSString *format) {
    enum { W=960, H=600, T=(W/64)*((H+31)/32) };
    BOOL detail=![format isEqual:@"420"],rgb=[format isEqual:@"444"];
    int ah=rgb ? H : H/3;
    uint8_t *bytes=malloc(W*H),valid[T]={0},mask[(T+7)/8]={0};
    uint32_t *pixels=malloc(4*W*H*sizeof(uint32_t)),*original=malloc(W*H*sizeof(uint32_t));
    assert(bytes && pixels && original);
    for (int i=0;i<T;i++) if (i%2) {
        valid[i]=1;
        mask[i/8]|=1u<<(i%8);
    }
    id<MTLTexture> y=texture(W,H,MTLPixelFormatR8Unorm,NO);
    id<MTLTexture> uv=texture(W/2,H/2,MTLPixelFormatRG8Unorm,NO);
    id<MTLTexture> ay=texture(W,ah,MTLPixelFormatR8Unorm,NO);
    id<MTLTexture> ac=texture(W/2,ah/2,MTLPixelFormatRG8Unorm,NO);
    for (int i=0;i<W*H;i++) bytes[i]=32+(i*11+i/W*31)%188;
    [y replaceRegion:MTLRegionMake2D(0,0,W,H) mipmapLevel:0 withBytes:bytes bytesPerRow:W];
    for (int i=0;i<W*H;i++) bytes[i]=113+(i*7+i/W*3)%33;
    [uv replaceRegion:MTLRegionMake2D(0,0,W/2,H/2) mipmapLevel:0 withBytes:bytes bytesPerRow:W];
    [ay replaceRegion:MTLRegionMake2D(0,0,W,ah) mipmapLevel:0 withBytes:bytes bytesPerRow:W];
    [ac replaceRegion:MTLRegionMake2D(0,0,W/2,ah/2) mipmapLevel:0 withBytes:bytes bytesPerRow:W];
    free(bytes);
    id<MTLRenderPipelineState> full=shader([@"text" stringByAppendingString:format]);
    id<MTLRenderPipelineState> lens=shader([@"lens" stringByAppendingString:format]);
    uint64_t packed=PZLensPosition(CGPointMake(.46,2./3),CGSizeMake(W,H));
    PZLens z=PZLensAt(packed);
    unsigned flags=RNTextColorFlag|50;
    for (int scale=0;scale<=2;scale++) @autoreleasepool {
        int w=W*MAX(1,scale),h=H*MAX(1,scale);
        id<MTLTexture> out=texture(w,h,MTLPixelFormatBGRA8Unorm,YES);
        id<MTLCommandBuffer> cmd=[queue commandBuffer];
        MTLRenderPassDescriptor *pass=[MTLRenderPassDescriptor renderPassDescriptor];
        pass.colorAttachments[0].texture=out;
        pass.colorAttachments[0].loadAction=MTLLoadActionClear;
        pass.colorAttachments[0].storeAction=MTLStoreActionStore;
        id<MTLRenderCommandEncoder> enc=[cmd renderCommandEncoderWithDescriptor:pass];
        [enc setRenderPipelineState:full];
        [enc setFragmentTexture:y atIndex:0];
        [enc setFragmentTexture:uv atIndex:1];
        if (detail) {
            [enc setFragmentTexture:ay atIndex:2];
            [enc setFragmentTexture:ac atIndex:3];
            [enc setFragmentBytes:rgb?mask:valid length:rgb?sizeof(mask):sizeof(valid) atIndex:0];
        }
        [enc setFragmentBytes:&flags length:sizeof(flags) atIndex:1];
        if (scale<=1) [enc drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
        if (scale) PZDrawLoupe(enc,lens,y,uv,packed);
        [enc endEncoding];
        [cmd commit]; [cmd waitUntilCompleted];
        assert(cmd.status==MTLCommandBufferStatusCompleted);
        [out getBytes:pixels bytesPerRow:w*4 fromRegion:MTLRegionMake2D(0,0,w,h) mipmapLevel:0];
        if (!scale) { memcpy(original,pixels,W*H*4); continue; }
        unsigned checked=0;
        for (int j=0;j<h;j++) for (int i=0;i<w;i++) {
            float u=((i+.5f)/w-z.rect.x)/z.rect.z,v=((j+.5f)/h-z.rect.y)/z.rect.w;
            if (u<.08f || u>.92f || v<.1f || v>.9f) continue;
            float x=(z.sample.x+u*z.sample.z)*W,srcY=(z.sample.y+v*z.sample.w)*H;
            if (fabsf(x-roundf(x))<.001f || fabsf(srcY-roundf(srcY))<.001f) continue;
            assert(pixels[j*w+i]==original[(int)srcY*W+(int)x]);
            checked++;
        }
        assert(checked>30000u*scale*scale);
        printf("Lens %s target=%dx%d checked=%u source pixels OK\n",format.UTF8String,w,h,checked);
    }
    free(original); free(pixels);
}

// Avoid a stale previous frame when switching from the scaler to the
// interactive path and back. The render target and scaler must be reused.
static void checkMotion(void) {
    unsigned both=RNFastMotionFlag|RNSpatialFlag;
    assert(!RNFastMotion(both,0,100));
    assert(!RNFastMotion(RNFastMotionFlag,100,100) && !RNFastMotion(RNSpatialFlag,100,100));
    assert(!RNFastMotion(both,100,99));
    assert(RNFastMotion(both,100,100) && RNFastMotion(both,100,220099));
    assert(!RNFastMotion(both,100,220100));
    RNSpatial *fx=[[RNSpatial alloc] initWithDevice:device library:library];
    id<MTLTexture> output=texture(1920,1080,MTLPixelFormatBGRA8Unorm,YES);
    id<MTLTexture> native=nil;
    for (int i=0;i<12;i++) @autoreleasepool {
        id<MTLTexture> input=[fx prepare:output source:CGSizeMake(1280,720)];
        assert(input && fx.active && (!native || native==input));
        native=input;
        id<MTLCommandBuffer> cmd=[queue commandBuffer];
        MTLRenderPassDescriptor *pass=[MTLRenderPassDescriptor renderPassDescriptor];
        pass.colorAttachments[0].texture=input;
        pass.colorAttachments[0].loadAction=MTLLoadActionClear;
        pass.colorAttachments[0].storeAction=MTLStoreActionStore;
        double r=(i%3)==0,g=(i%3)==1,b=(i%3)==2;
        pass.colorAttachments[0].clearColor=MTLClearColorMake(r,g,b,1);
        [[cmd renderCommandEncoderWithDescriptor:pass] endEncoding];
        [fx encode:cmd to:output interactive:i%4==1 || i%4==2];
        [cmd commit]; [cmd waitUntilCompleted];
        assert(cmd.status==MTLCommandBufferStatusCompleted);
        unsigned char pixel[4]={0};
        [output getBytes:pixel bytesPerRow:4 fromRegion:MTLRegionMake2D(960,540,1,1) mipmapLevel:0];
        assert(pixel[3]==255 && abs(pixel[0]-(int)b*255)<=1 && abs(pixel[1]-(int)g*255)<=1 &&
               abs(pixel[2]-(int)r*255)<=1);
    }
    puts("Fast motion: deadline, same textures and current source in all 12 frames OK");
}

static int order(const void *a,const void *b) {
    return (*(double *)a>*(double *)b)-(*(double *)a<*(double *)b);
}
static void measure(unsigned w,unsigned h,unsigned ow,unsigned oh,NSString *name,unsigned flags,int count,BOOL dense) {
    id<MTLTexture> y=texture(w,h,MTLPixelFormatR8Unorm,NO);
    unsigned rows=[name isEqual:@"packed422"]?h:h/2;
    id<MTLTexture> c=texture(w/2,rows,MTLPixelFormatRG8Unorm,NO);
    id<MTLTexture> ay=texture(w,h,MTLPixelFormatR8Unorm,NO);
    id<MTLTexture> ac=texture(w/2,h/2,MTLPixelFormatRG8Unorm,NO);
    id<MTLTexture> output=texture(ow,oh,MTLPixelFormatBGRA8Unorm,YES);
    BOOL spatial=ow>w,detail=[name isEqual:@"text444"] || [name isEqual:@"text422"] || [name isEqual:@"composite422"];
    uint8_t *bytes=malloc(w*h);
    // Equal luma transition in UV at x=8 and a high-contrast edge at x=24.
    // A dark antialiased vertical stroke touches x=40 and a light one x=80.
    for (unsigned k=0;k<h;k++) for (unsigned i=0;i<w;i++) {
        int x=i%128;
        // Dense texture exercises the full regression path including
        // mixed blocks. Keep the first two rows for the numeric checks.
        if (dense && k>=4) bytes[k*w+i]=32+((i*71+k*47)%180);
        else bytes[k*w+i]=x==40 ? 80 : x==41 ? 48 : x==80 ? 180 : x==81 ? 204 :
            x>=24 && x<28 ? 42 : x>=88 ? 16 : 126;
    }
    [y replaceRegion:MTLRegionMake2D(0,0,w,h) mipmapLevel:0 withBytes:bytes bytesPerRow:w];
    memset(bytes,128,w*h);
    for (unsigned k=0;k<rows;k++) for (unsigned i=0;i<w;i+=2)
        bytes[k*w+i]=dense && k>=4 ? 88+((i*13+k*7)%80) : i%128>=8 && i%128<24?162:128;
    [c replaceRegion:MTLRegionMake2D(0,0,w/2,rows) mipmapLevel:0 withBytes:bytes bytesPerRow:w];
    memset(bytes,128,w*h);
    [ac replaceRegion:MTLRegionMake2D(0,0,w/2,h/2) mipmapLevel:0 withBytes:bytes bytesPerRow:w];
    if ([name isEqual:@"text444"] || [name isEqual:@"text422"]) memset(bytes,134,16);
    [ay replaceRegion:MTLRegionMake2D(0,0,w,h) mipmapLevel:0 withBytes:bytes bytesPerRow:w];
    free(bytes);
    RNSpatial *fx=[[RNSpatial alloc] initWithDevice:device library:library];
    assert(fx);
    id<MTLRenderPipelineState> pipeline=shader(rows==h ? @"text420" : name);
    double times[128]={0};
    assert(count<=128);
    for (int n=-4;n<count;n++) @autoreleasepool {
        id<MTLCommandBuffer> command=[queue commandBuffer];
        id<MTLTexture> native=[fx prepare:output source:CGSizeMake(w,h)];
        assert(fx.active==spatial && (native!=nil)==spatial);
        MTLRenderPassDescriptor *pass=[MTLRenderPassDescriptor renderPassDescriptor];
        pass.colorAttachments[0].texture=native ?: output;
        pass.colorAttachments[0].loadAction=MTLLoadActionDontCare;
        pass.colorAttachments[0].storeAction=MTLStoreActionStore;
        id<MTLRenderCommandEncoder> enc=[command renderCommandEncoderWithDescriptor:pass];
        [enc setRenderPipelineState:pipeline];
        [enc setFragmentTexture:y atIndex:0]; [enc setFragmentTexture:c atIndex:1];
        if (detail) {
            [enc setFragmentTexture:ay atIndex:2]; [enc setFragmentTexture:ac atIndex:3];
            uint8_t valid[2048]={1}; // only the first 64x32 tile
            if (w>128) memset(valid,1,sizeof valid);
            [enc setFragmentBytes:valid length:sizeof valid atIndex:0];
        }
        if (flags) [enc setFragmentBytes:&flags length:4 atIndex:1];
        [enc drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
        [enc endEncoding];
        if (native) [fx encode:command to:output interactive:fastScale];
        [command commit]; [command waitUntilCompleted];
        if (command.error) NSLog(@"%@",command.error);
        assert(command.status==MTLCommandBufferStatusCompleted);
        if (n>=0) times[n]=1000*(command.GPUEndTime-command.GPUStartTime);
    }
    qsort(times,count,sizeof(double),order);
    uint8_t pixels[2][256][4]={0};
    [output getBytes:pixels bytesPerRow:sizeof(pixels[0]) fromRegion:MTLRegionMake2D(0,0,MIN(256,ow),2) mipmapLevel:0];
    assert(pixels[0][3][3]==255 && pixels[0][3][0]>90);
    if (!spatial && (flags&RNTextColorFlag)) {
        // No hue smearing at a flat-luma edge. Where a 4:2:2 or 4:4:4
        // residual exists, preserve both the location and the phase.
        int blue=!detail ? 128 : [name isEqual:@"text444"] ? 115 : 141;
        assert(abs(pixels[0][7][0]-blue)<=2 && pixels[0][90][0]==0);
        if (flags&255) assert(abs(pixels[0][80][0]-195)<=1);
    } else if (!spatial && flags) {
        if (flags&255) assert(abs(pixels[0][80][0]-195)<=1);
        assert(pixels[0][90][0]==0);
        if (!detail) {
            assert(abs(pixels[0][7][0]-146)<=2 && abs(pixels[0][23][0]-200)<=2);
            if (flags&255) assert(abs(pixels[0][40][0]-72)<=1);
        } else if ([name isEqual:@"text444"]) {
            // Native 4:4:4 detail must survive upsampling without filtering.
            assert(abs(pixels[0][7][0]-115)<=2 && abs(pixels[0][8][0]-213)<=2);
        } else {
            assert(abs(pixels[0][7][0]-159)<=2 && abs(pixels[1][7][0]-133)<=2);
        }
    }
    if (spatial) {
        unsigned black=round(100.*ow/w);
        assert(pixels[0][black][0]<8 && pixels[0][black][3]==255);
    }
    printf("%ux%u -> %ux%u %s flags=%u MetalFX=%d dense=%d n=%d GPU p50=%.3f p95=%.3f ms\n",
        w,h,ow,oh,name.UTF8String,flags,spatial && !fastScale,dense,count,times[count/2],times[(count*95-1)/100]);
    fflush(stdout);
}
static void test(unsigned w,unsigned h,unsigned ow,unsigned oh,NSString *name,unsigned flags,int count) {
    measure(w,h,ow,oh,name,flags,count,NO);
}
int main(int argc,const char **argv) {
    @autoreleasepool {
        device=MTLCreateSystemDefaultDevice(); queue=[device newCommandQueue];
        NSString *s=[NSString stringWithContentsOfFile:@"Video.metal" encoding:NSUTF8StringEncoding error:NULL];
        NSError *e=nil;
        library=argc==2 ? [device newLibraryWithURL:[NSURL fileURLWithPath:@(argv[1])] error:&e] :
            [device newLibraryWithSource:s options:nil error:&e];
        if (e) NSLog(@"%@",e);
        assert(library);
        printf("Device %s\n",device.name.UTF8String);
        for (NSString *format in @[@"420",@"422",@"444"]) checkLens(format);
        test(128,64,128,64,@"packed422",306,4);
        test(128,64,128,64,@"text422",306,4);
        test(128,64,128,64,@"text444",306,4);
        for (NSString *name in @[@"packed422",@"text420",@"text422",@"text444"])
            test(128,64,128,64,name,RNTextColorFlag|50,4);
        NSArray *modes=@[@0,@(RNSmoothChromaFlag),@(RNTextColorFlag)];
        if (getenv("PRIZMA_REVERSE_TEST")) modes=modes.reverseObjectEnumerator.allObjects;
        for (NSString *name in @[@"text420",@"text422"]) {
            for (NSNumber *opt in modes) {
                NSString *shader=opt.unsignedIntValue ? name :
                    ([name isEqual:@"text422"] ? @"composite422" : @"convert709");
                measure(1920,1080,1920,1080,shader,opt.unsignedIntValue,120,YES);
            }
            measure(2304,1440,2304,1440,name,RNTextColorFlag|50,90,YES);
        }
        test(2304,1440,2304,1440,@"convert709",0,90);
        test(2304,1440,2304,1440,@"text420",306,90);
        test(2304,1440,2304,1440,@"text422",306,90);
        if ([MTLFXSpatialScalerDescriptor supportsDevice:device]) {
            assert(RNCheckSpatial(device,library));
            checkMotion();
            for (int i=0;i<4;i++) {
                fastScale=(i==1 || i==2);
                measure(1920,1080,3600,2025,@"text422",RNTextColorFlag|50,120,YES);
            }
            fastScale=NO;
            measure(1920,1080,3840,2160,@"text422",RNTextColorFlag|50,120,YES);
            test(1920,1080,2880,1620,@"text420",306,90);
            test(2304,1440,3456,2160,@"text422",306,90);
            test(1920,1080,3840,2160,@"text422",306,120);
            test(2560,1440,3840,2160,@"text422",306,120);
        }
    }
}
