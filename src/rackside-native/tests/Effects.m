// SPDX-License-Identifier: GPL-3.0-or-later
// Entirely synthetic, no display, session, network or HDMI access.
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#import "Spatial.h"
#include <assert.h>
#include <math.h>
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
    d.vertexFunction=[library newFunctionWithName:@"plane"];
    d.fragmentFunction=[library newFunctionWithName:name];
    d.colorAttachments[0].pixelFormat=MTLPixelFormatBGRA8Unorm;
    NSError *error=nil;
    id<MTLRenderPipelineState> pipeline=[device newRenderPipelineStateWithDescriptor:d error:&error];
    if (error) NSLog(@"%@",error);
    assert(pipeline);
    return pipeline;
}
static int order(const void *a,const void *b) {
    return (*(double *)a>*(double *)b)-(*(double *)a<*(double *)b);
}
static void test(unsigned w,unsigned h,unsigned ow,unsigned oh,NSString *name,unsigned flags,int count) {
    id<MTLTexture> y=texture(w,h,MTLPixelFormatR8Unorm,NO);
    unsigned rows=[name isEqual:@"packed422"]?h:h/2;
    id<MTLTexture> c=texture(w/2,rows,MTLPixelFormatRG8Unorm,NO);
    id<MTLTexture> ay=texture(w,h,MTLPixelFormatR8Unorm,NO);
    id<MTLTexture> ac=texture(w/2,h/2,MTLPixelFormatRG8Unorm,NO);
    id<MTLTexture> output=texture(ow,oh,MTLPixelFormatBGRA8Unorm,YES);
    BOOL spatial=ow>w,detail=[name isEqual:@"text444"] || [name isEqual:@"text422"];
    uint8_t *bytes=malloc(w*h);
    // Equal luma transition in UV at x=8 and a high-contrast edge at x=24.
    // A dark antialiased vertical stroke touches x=40 and a light one x=80.
    for (int k=0;k<h;k++) for (int i=0;i<w;i++) {
        int x=i%128;
        bytes[k*w+i]=x==40 ? 80 : x==41 ? 48 : x==80 ? 180 : x==81 ? 204 :
            x>=24 && x<28 ? 42 : x>=88 ? 16 : 126;
    }
    [y replaceRegion:MTLRegionMake2D(0,0,w,h) mipmapLevel:0 withBytes:bytes bytesPerRow:w];
    memset(bytes,128,w*h);
    for (int k=0;k<rows;k++) for (int i=0;i<w;i+=2)
        bytes[k*w+i]=i%128>=8 && i%128<24?162:128;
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
        if (![name isEqual:@"convert709"]) [enc setFragmentBytes:&flags length:4 atIndex:1];
        [enc drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
        [enc endEncoding];
        if (native) [fx encode:command to:output];
        [command commit]; [command waitUntilCompleted];
        if (command.error) NSLog(@"%@",command.error);
        assert(command.status==MTLCommandBufferStatusCompleted);
        if (n>=0) times[n]=1000*(command.GPUEndTime-command.GPUStartTime);
    }
    qsort(times,count,sizeof(double),order);
    uint8_t pixels[2][256][4]={0};
    [output getBytes:pixels bytesPerRow:sizeof(pixels[0]) fromRegion:MTLRegionMake2D(0,0,MIN(256,ow),2) mipmapLevel:0];
    assert(pixels[0][3][3]==255 && pixels[0][3][0]>90);
    if (!spatial && flags) {
        assert(abs(pixels[0][80][0]-195)<=1 && pixels[0][90][0]==0);
        if (!detail) {
            assert(abs(pixels[0][7][0]-146)<=2 && abs(pixels[0][23][0]-200)<=2);
            assert(abs(pixels[0][40][0]-72)<=1);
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
    printf("%ux%u -> %ux%u %s flags=%u MetalFX=%d n=%d GPU p50=%.3f p95=%.3f ms\n",
        w,h,ow,oh,name.UTF8String,flags,spatial,count,times[count/2],times[(count*95-1)/100]);
    fflush(stdout);
}
int main(void) {
    @autoreleasepool {
        device=MTLCreateSystemDefaultDevice(); queue=[device newCommandQueue];
        NSString *s=[NSString stringWithContentsOfFile:@"Video.metal" encoding:NSUTF8StringEncoding error:NULL];
        NSError *e=nil;
        library=[device newLibraryWithSource:s options:nil error:&e];
        if (e) NSLog(@"%@",e);
        assert(library);
        printf("Device %s\n",device.name.UTF8String);
        test(128,64,128,64,@"packed422",306,4);
        test(128,64,128,64,@"text422",306,4);
        test(128,64,128,64,@"text444",306,4);
        test(2304,1440,2304,1440,@"convert709",0,90);
        test(2304,1440,2304,1440,@"text420",306,90);
        test(2304,1440,2304,1440,@"text422",306,90);
        if ([MTLFXSpatialScalerDescriptor supportsDevice:device]) {
            assert(RNCheckSpatial(device,library));
            test(1920,1080,2880,1620,@"text420",306,90);
            test(2304,1440,3456,2160,@"text422",306,90);
            test(1920,1080,3840,2160,@"text422",306,120);
            test(2560,1440,3840,2160,@"text422",306,120);
        }
    }
}
