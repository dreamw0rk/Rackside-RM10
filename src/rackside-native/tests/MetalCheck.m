// SPDX-License-Identifier: GPL-3.0-or-later
// Readback only in this standalone test with artificial pixels.
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#include <assert.h>
#ifdef RM10_WIDTH
#define RM10_MAIN_GEOMETRY
enum { W=RM10_WIDTH, H=RM10_HEIGHT };
#endif
#include "residual.h"
#include "extension.h"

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
             "device uchar *valid [[buffer(0)]],device uchar2 *result [[buffer(1)]],"
             "uint2 tid [[thread_position_in_grid]]) {"
             "result[tid.y*uv.get_width()+tid.x]=uchar2(round(restore422(uint2(2*tid.x,tid.y),uv,ay,ac,valid)*255.f)); }"];
        NSError *err=nil;
        id<MTLLibrary> lib=[device newLibraryWithSource:source options:nil error:&err];
        if (!lib) NSLog(@"%@",err);
        assert(lib);
        id<MTLComputePipelineState> compare=[device newComputePipelineStateWithFunction:
            [lib newFunctionWithName:@"compare422"] error:&err];
        id<MTLComputePipelineState> restore=[device newComputePipelineStateWithFunction:
            [lib newFunctionWithName:@"materialize"] error:&err];
        MTLRenderPipelineDescriptor *g=[MTLRenderPipelineDescriptor new];
        g.vertexFunction=[lib newFunctionWithName:@"rejectChanged"];
        g.rasterizationEnabled=NO;
        id<MTLRenderPipelineState> graphics=[device newRenderPipelineStateWithDescriptor:g error:&err];
        assert(compare.threadExecutionWidth==32 && restore && graphics);
        static uint8_t y[P],c[P/2],lastY[P],lastC[P/2],ay[W*AH],ac[W*AH/2],cpu[P];
        id<MTLBuffer> result=[device newBufferWithLength:P options:MTLResourceStorageModeShared];
        id<MTLBuffer> valid=[device newBufferWithLength:((GRID_COUNT+3)&~3u) options:MTLResourceStorageModeShared];
        for (int vertex=0;vertex<2;vertex++) {
          seed=29341;
          for (int trial=0;trial<6;trial++) @autoreleasepool {
            for (unsigned i=0;i<P;i++) y[i]=byte();
            for (unsigned i=0;i<P/2;i++) c[i]=byte();
            for (unsigned i=0;i<W*AH;i++) ay[i]=byte();
            for (unsigned i=0;i<W*AH/2;i++) ac[i]=byte();
            memcpy(lastY,y,P); memcpy(lastC,c,P/2);
            uint8_t grid[GRID_BYTES]={0},expected[GRID_COUNT]={0};
            for (int i=0;i<GRID_COUNT;i++) {
                int row=i/GRID_COLS, col=i%GRID_COLS;
                BOOL ok=trial==0 || (trial>1 && (i+trial)%5!=0);
                grid_set(grid,i,ok);
                if (trial==2 && i%3==1) {
                    lastY[MIN(row*32+31,H-1)*W+MIN(col*64+63,W-1)]^=1; ok=NO;
                }
                if (trial==3 && i%3==2) {
                    lastC[MIN(row*16+15,H/2-1)*W+MIN(col*64+63,W-1)]^=1; ok=NO;
                }
                if (trial>=4 && i%3!=0) {
                    lastY[(row*32+byte()%MIN(32,H-row*32))*W+col*64+byte()%MIN(64,W-col*64)]^=1; ok=NO;
                }
                expected[i]=ok;
            }
            join_uv(c,W,ay,W,ac,W,cpu);
            for (int j=0;j<H;j++) for (int i=0;i<W;i++)
                if (!expected[(j/32)*GRID_COLS+i/64]) cpu[j*W+i]=c[j/2*W+i];
            id<MTLCommandBuffer> buf=[queue commandBuffer];
            id<MTLTexture> uv=plane(device,2,H/2,c);
            id<MTLComputeCommandEncoder> enc;
            if (vertex) {
                MTLRenderPassDescriptor *d=[MTLRenderPassDescriptor renderPassDescriptor];
                d.renderTargetWidth=1; d.renderTargetHeight=1; d.defaultRasterSampleCount=1;
                id<MTLRenderCommandEncoder> pass=[buf renderCommandEncoderWithDescriptor:d];
                [pass setRenderPipelineState:graphics];
                [pass setVertexTexture:plane(device,1,H,y) atIndex:0];
                [pass setVertexTexture:uv atIndex:1];
                [pass setVertexTexture:plane(device,1,H,lastY) atIndex:2];
                [pass setVertexTexture:plane(device,2,H/2,lastC) atIndex:3];
                [pass setVertexBytes:grid length:GRID_BYTES atIndex:0];
                for(int k=0;k<GRID_COUNT;k++) ((uint8_t *)valid.contents)[k]=grid_has(grid,k);
                [pass setVertexBuffer:valid offset:0 atIndex:1];
                [pass drawPrimitives:MTLPrimitiveTypePoint vertexStart:0 vertexCount:GRID_COUNT*32];
                [pass endEncoding];
            } else {
            enc=[buf computeCommandEncoder];
            [enc setComputePipelineState:compare];
            [enc setTexture:plane(device,1,H,y) atIndex:0];
            [enc setTexture:uv atIndex:1];
            [enc setTexture:plane(device,1,H,lastY) atIndex:2];
            [enc setTexture:plane(device,2,H/2,lastC) atIndex:3];
            [enc setBytes:grid length:GRID_BYTES atIndex:0];
            [enc setBuffer:valid offset:0 atIndex:1];
            [enc dispatchThreadgroups:MTLSizeMake(GRID_COUNT,1,1) threadsPerThreadgroup:MTLSizeMake(32,1,1)];
            [enc endEncoding];
            }
            enc=[buf computeCommandEncoder];
            [enc setComputePipelineState:restore];
            [enc setTexture:uv atIndex:0];
            [enc setTexture:plane(device,1,AH,ay) atIndex:1];
            [enc setTexture:plane(device,2,AH/2,ac) atIndex:2];
            [enc setBuffer:valid offset:0 atIndex:0];
            [enc setBuffer:result offset:0 atIndex:1];
            [enc dispatchThreads:MTLSizeMake(W/2,H,1) threadsPerThreadgroup:MTLSizeMake(16,16,1)];
            [enc endEncoding]; [buf commit]; [buf waitUntilCompleted];
            assert(buf.status==MTLCommandBufferStatusCompleted);
            assert(!memcmp(valid.contents,expected,GRID_COUNT));
            assert(!memcmp(result.contents,cpu,P));
        }
        }
        printf("Each comparator: %d tile decisions and %d UV bytes match NEON\n",6*GRID_COUNT,6*P);
    }
    return 0;
}
