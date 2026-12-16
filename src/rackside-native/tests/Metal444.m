// SPDX-License-Identifier: GPL-3.0-or-later
// Readback only in this standalone test with artificial pixels.
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#include <assert.h>
#include "../../../research/rm10-612/dual444/planes.h"
enum { W=FW4 };

static id<MTLTexture> plane(id<MTLDevice> device,int channels,int height,uint8_t *bytes) {
    MTLTextureDescriptor *desc=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:
        channels==1 ? MTLPixelFormatR8Unorm : MTLPixelFormatRG8Unorm
        width:W/channels height:height mipmapped:NO];
    desc.storageMode=MTLStorageModeShared;
    desc.usage=MTLTextureUsageShaderRead;
    id<MTLTexture> texture=[device newTextureWithDescriptor:desc];
    assert(texture);
    [texture replaceRegion:MTLRegionMake2D(0,0,W/channels,height) mipmapLevel:0
                 withBytes:bytes bytesPerRow:W];
    return texture;
}
static uint32_t seed=29341;
static uint8_t byte(void) {
    seed=1664525*seed+1013904223;
    return seed>>24;
}
int main(void) {
    @autoreleasepool {
        id<MTLDevice> device=MTLCreateSystemDefaultDevice();
        id<MTLCommandQueue> queue=[device newCommandQueue];
        NSString *source=[NSString stringWithContentsOfFile:@"Video.metal" encoding:NSUTF8StringEncoding error:NULL];
        source=[source stringByAppendingString:
            @"\nkernel void materialize(texture2d<float,access::read> uv [[texture(0)]],"
             "texture2d<float,access::read> ay [[texture(1)]],texture2d<float,access::read> ac [[texture(2)]],"
             "constant uchar *mask [[buffer(0)]],device uchar2 *result [[buffer(1)]],"
             "uint2 p [[thread_position_in_grid]]) {"
             "result[p.y*ay.get_width()+p.x]=uchar2(round(restore444(p,uv,ay,ac,mask)*255.f)); }"];
        NSError *err=nil;
        id<MTLLibrary> lib=[device newLibraryWithSource:source options:nil error:&err];
        if (!lib) NSLog(@"%@",err);
        assert(lib);
        id<MTLComputePipelineState> restore=[device newComputePipelineStateWithFunction:
            [lib newFunctionWithName:@"materialize"] error:&err];
        assert(restore);
        static uint8_t c[FP4/2],ay[FP4],ac[FP4/2],cpu[2*FP4],mask[NM4];
        id<MTLBuffer> result=[device newBufferWithLength:2*FP4 options:MTLResourceStorageModeShared];
        for (int trial=0;trial<6;trial++) @autoreleasepool {
            for (unsigned i=0;i<FP4/2;i++) { c[i]=byte(); ac[i]=byte(); }
            for (unsigned i=0;i<FP4;i++) ay[i]=byte();
            for (unsigned i=0;i<NM4;i++) mask[i]=trial==0?0:trial==1?255:byte();
            mask[NM4-1]&=0x0f;
            if (trial==2) { memset(mask,0,NM4); mask[NM4-1]=8; }
            join4(c,W,ay,W,ac,W,cpu,2*W,mask);
            id<MTLCommandBuffer> buf=[queue commandBuffer];
            id<MTLComputeCommandEncoder> enc=[buf computeCommandEncoder];
            [enc setComputePipelineState:restore];
            [enc setTexture:plane(device,2,FH4/2,c) atIndex:0];
            [enc setTexture:plane(device,1,FH4,ay) atIndex:1];
            [enc setTexture:plane(device,2,FH4/2,ac) atIndex:2];
            [enc setBytes:mask length:NM4 atIndex:0];
            [enc setBuffer:result offset:0 atIndex:1];
            [enc dispatchThreads:MTLSizeMake(W,FH4,1) threadsPerThreadgroup:MTLSizeMake(16,16,1)];
            [enc endEncoding]; [buf commit]; [buf waitUntilCompleted];
            assert(buf.status==MTLCommandBufferStatusCompleted);
            assert(!memcmp(result.contents,cpu,2*FP4));
        }
        printf("4:4:4 Metal restoration matched NEON for %d chroma bytes\n",12*FP4);
    }
}
