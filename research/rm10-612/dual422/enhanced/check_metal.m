// SPDX-License-Identifier: GPL-3.0-or-later
// Test the actual pinned shader, using identity YUV coefficients so the output
// byte checks inspect chroma rows directly. No window, network or live frames.
#import "RM10Color.h"
#include "shader.inc"
#include <assert.h>
#include <unistd.h>
#include <simd/simd.h>

int main(void) {
    @autoreleasepool {
        static uint8_t input[DETAIL_LIMIT+1],wire[SEI_LIMIT];
        size_t size=fread(input,1,sizeof(input),stdin);
        assert(size>=6 && size<=DETAIL_LIMIT);
        size_t bytes=detail_sei(wire,sizeof(wire),0x80000001u,input,size);
        RM10Color *bridge=[RM10Color new];
        assert(bridge);
        uint32_t gen=[bridge prepare:wire length:(int)bytes];
        assert(gen==0x80000001u);
        CVPixelBufferRef a=NULL,b=NULL;
        NSDictionary *attrs=@{(id)kCVPixelBufferMetalCompatibilityKey:@YES,
                              (id)kCVPixelBufferIOSurfacePropertiesKey:@{}};
        CVPixelBufferRef *frames[]={&a,&b};
        for (int j=0;j<2;j++) {
            assert(!CVPixelBufferCreate(NULL,W,H,kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange,
                   (__bridge CFDictionaryRef)attrs,frames[j]));
            CVPixelBufferRef pic=*frames[j];
            assert(!CVPixelBufferLockBaseAddress(pic,0));
            for (int i=0;i<2;i++)
                memset(CVPixelBufferGetBaseAddressOfPlane(pic,i),128,CVPixelBufferGetBytesPerRowOfPlane(pic,i)*(H>>i));
            CVPixelBufferUnlockBaseAddress(pic,0);
        }
        assert(![bridge attach:a number:0 generation:gen]);
        uint32_t n;
        for (n=1;n<501;n++) {
            if ([bridge attach:(n%2?b:a) number:n generation:gen]) break;
            usleep(5000);
        }
        assert(n<501);
        CVPixelBufferRef frame=(n%2?b:a);
        id<MTLDevice> gpu=MTLCreateSystemDefaultDevice();
        assert(gpu);
        id<MTLCommandQueue> queue=[gpu newCommandQueue];
        id<MTLCommandBuffer> command=[queue commandBuffer];
        CVMetalTextureCacheRef cache=NULL;
        assert(!CVMetalTextureCacheCreate(NULL,NULL,gpu,NULL,&cache));
        id<MTLTexture> chroma=RM10Texture(frame,cache,command);
        assert(chroma && chroma.width==W/2 && chroma.height==H);
        CVMetalTextureRef y=NULL;
        assert(!CVMetalTextureCacheCreateTextureFromImage(NULL,cache,frame,NULL,
                                                           MTLPixelFormatR8Unorm,W,H,0,&y));
        NSError *error=nil;
        id<MTLLibrary> lib=[gpu newLibraryWithSource:kMetalShaderSource options:nil error:&error];
        if (!lib) NSLog(@"%@",error);
        assert(lib);
        id<MTLComputePipelineState> pipe=[gpu newComputePipelineStateWithFunction:
                                         [lib newFunctionWithName:@"ycbcrToRgb"] error:&error];
        assert(pipe);
        MTLTextureDescriptor *dest=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:
                                    MTLPixelFormatRGBA8Unorm width:W height:H mipmapped:NO];
        dest.usage=MTLTextureUsageShaderWrite;
        dest.storageMode=MTLStorageModeShared;
        id<MTLTexture> out=[gpu newTextureWithDescriptor:dest];
        id<MTLComputeCommandEncoder> compute=[command computeCommandEncoder];
        [compute setComputePipelineState:pipe];
        [compute setTexture:CVMetalTextureGetTexture(y) atIndex:0];
        [compute setTexture:chroma atIndex:1];
        [compute setTexture:out atIndex:2];
        struct {simd_float4 offset,scale; simd_float3x3 matrix;simd_float4 hdr[3];} coeff={0};
        coeff.matrix=matrix_identity_float3x3;
        coeff.scale=(simd_float4){1,1,1,1};
        [compute setBytes:&coeff length:sizeof(coeff) atIndex:0];
        [compute dispatchThreads:MTLSizeMake(W,H,1) threadsPerThreadgroup:MTLSizeMake(16,16,1)];
        [compute endEncoding];
        [command commit];
        [command waitUntilCompleted];
        assert(command.status==MTLCommandBufferStatusCompleted);
        uint8_t rows[4*H];
        [out getBytes:rows bytesPerRow:4 fromRegion:MTLRegionMake2D(0,0,1,H) mipmapLevel:0];
        for (int i=0;i<H;i++) {
            assert(rows[i*4]==128);
            assert(abs(rows[i*4+1]-(i%2?96:160))<=5);
            assert(abs(rows[i*4+2]-(i%2?96:160))<=5);
        }
        assert(![bridge attach:frame number:n+2 generation:gen]);
        assert(!CVBufferHasAttachment(frame,RM10Plane));
        assert(!CVPixelBufferLockBaseAddress(frame,0));
        *(uint8_t *)CVPixelBufferGetBaseAddressOfPlane(frame,0)=1;
        CVPixelBufferUnlockBaseAddress(frame,0);
        assert(![bridge attach:(frame==a?b:a) number:n+3 generation:gen]);
        assert(![bridge attach:a number:n+4 generation:gen+1]);
        unsigned matched=999;
        assert([bridge attach:b number:n+5 generation:gen matched:&matched]);
        assert(matched==Tiles-1);
        CVPixelBufferRef partial=(CVPixelBufferRef)CVBufferCopyAttachment(b,RM10Plane,NULL);
        assert(partial && !CVPixelBufferLockBaseAddress(partial,kCVPixelBufferLock_ReadOnly));
        uint8_t *plane=CVPixelBufferGetBaseAddress(partial);
        assert(plane[0]==128 && plane[W]==128 && plane[TileX]>144 && plane[TileY*W]>144);
        CVPixelBufferUnlockBaseAddress(partial,kCVPixelBufferLock_ReadOnly);
        CVPixelBufferRelease(partial);
        assert(!CVPixelBufferLockBaseAddress(b,0));
        uint8_t *cbcr=CVPixelBufferGetBaseAddressOfPlane(b,1);
        cbcr[CVPixelBufferGetBytesPerRowOfPlane(b,1)*(H/2-1)+W-1]=42;
        CVPixelBufferUnlockBaseAddress(b,0);
        assert([bridge attach:a number:n+6 generation:gen matched:&matched] && matched==Tiles-2);
        assert(![bridge attach:b number:n+8 generation:gen matched:&matched] && matched==0);
        printf("VT to Metal: %zu x %zu UV, first two rows %d %d, all %d rows passed\n",
               (size_t)chroma.width,(size_t)chroma.height,rows[1],rows[5],H);
        uint8_t mask[GRID_BYTES]={0};
        grid_set(mask,1,1); grid_set(mask,2,1);
        bytes=grid_sei(wire,sizeof(wire),gen,NULL,0,mask);
        uint32_t ticket=[bridge prepare:wire length:(int)bytes];
        assert(ticket && ticket!=gen);
        grid_set(mask,2,0);
        bytes=grid_sei(wire,sizeof(wire),gen,NULL,0,mask);
        uint32_t second=[bridge prepare:wire length:(int)bytes];
        assert(second!=ticket);
        assert([bridge attach:a number:n+9 generation:ticket matched:&matched] && matched==2);
        assert([bridge attach:b number:n+10 generation:second matched:&matched] && matched==1);
        assert(![bridge attach:a number:n+12 generation:second matched:&matched]);
        for(int j=0;j<64;j++) assert([bridge prepare:wire length:(int)bytes]);
        assert(![bridge attach:b number:n+13 generation:ticket matched:&matched]);
        CFRelease(y);
        CFRelease(cache);
        CVPixelBufferRelease(a);
        CVPixelBufferRelease(b);
    }
    return 0;
}
