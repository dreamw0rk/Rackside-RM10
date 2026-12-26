// SPDX-License-Identifier: GPL-3.0-or-later
// Offscreen test for synthetic, single-IDR HEVC only. No capture or networking.
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#import "RM10Color.h"
#import "../Chroma444.h"
#include "../Annex.h"
#include <assert.h>

static id<MTLTexture> map(CVMetalTextureCacheRef cache,CVPixelBufferRef pic,size_t plane,
                          CVMetalTextureRef *owner) {
    assert(CVPixelBufferGetPixelFormatType(pic)==kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange);
    CVReturn rc=CVMetalTextureCacheCreateTextureFromImage(NULL,cache,pic,NULL,
        plane ? MTLPixelFormatRG8Unorm : MTLPixelFormatR8Unorm,
        CVPixelBufferGetWidthOfPlane(pic,plane),CVPixelBufferGetHeightOfPlane(pic,plane),plane,owner);
    assert(!rc && *owner);
    return CVMetalTextureGetTexture(*owner);
}

static void render(id<MTLDevice> device,id<MTLLibrary> lib,CVPixelBufferRef pic,
                   CVPixelBufferRef side,const uint8_t *mask,NSString *path) {
    size_t w=CVPixelBufferGetWidth(pic),h=CVPixelBufferGetHeight(pic);
    MTLRenderPipelineDescriptor *p=[MTLRenderPipelineDescriptor new];
    p.vertexFunction=[lib newFunctionWithName:@"plane"];
    BOOL rgb=side && CVPixelBufferGetHeight(side)==h;
    p.fragmentFunction=[lib newFunctionWithName:rgb ? @"composite444" : side ? @"composite422" : @"convert709"];
    p.colorAttachments[0].pixelFormat=MTLPixelFormatBGRA8Unorm;
    NSError *err=nil;
    id<MTLRenderPipelineState> pipeline=[device newRenderPipelineStateWithDescriptor:p error:&err];
    if (!pipeline) NSLog(@"%@",err);
    assert(pipeline);
    CVMetalTextureCacheRef cache=NULL;
    assert(!CVMetalTextureCacheCreate(NULL,NULL,device,NULL,&cache));
    MTLTextureDescriptor *target=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm
        width:w height:h mipmapped:NO];
    target.storageMode=MTLStorageModeShared;
    target.usage=MTLTextureUsageRenderTarget;
    id<MTLTexture> output=[device newTextureWithDescriptor:target];
    MTLRenderPassDescriptor *pass=[MTLRenderPassDescriptor renderPassDescriptor];
    pass.colorAttachments[0].texture=output;
    pass.colorAttachments[0].loadAction=MTLLoadActionDontCare;
    pass.colorAttachments[0].storeAction=MTLStoreActionStore;
    id<MTLCommandQueue> queue=[device newCommandQueue];
    id<MTLCommandBuffer> cmd=[queue commandBuffer];
    id<MTLRenderCommandEncoder> enc=[cmd renderCommandEncoderWithDescriptor:pass];
    [enc setRenderPipelineState:pipeline];
    CVMetalTextureRef refs[4]={0};
    for (unsigned i=0;i<(side ? 4u : 2u);i++)
        [enc setFragmentTexture:map(cache,i<2 ? pic : side,i%2,&refs[i]) atIndex:i];
    if (rgb) {
        assert(mask && CVPixelBufferGetWidth(side)==w);
        [enc setFragmentBytes:mask length:RN444MaskBytes atIndex:0];
    } else if (side) {
        size_t count=((w+63)/64)*((h+31)/32);
        uint8_t valid[RM10MaxTiles]={0};
        assert(count<=sizeof(valid) && mask);
        for (unsigned i=0;i<count;i++) valid[i]=grid_has(mask,i);
        [enc setFragmentBytes:valid length:count atIndex:0];
    }
    [enc drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
    [enc endEncoding];
    [cmd commit];
    [cmd waitUntilCompleted];
    assert(cmd.status==MTLCommandBufferStatusCompleted);
    NSMutableData *pixels=[NSMutableData dataWithLength:w*h*4];
    [output getBytes:pixels.mutableBytes bytesPerRow:w*4 fromRegion:MTLRegionMake2D(0,0,w,h) mipmapLevel:0];
    assert([pixels writeToFile:path atomically:YES]);
    for (unsigned i=0;i<4;i++) if (refs[i]) CFRelease(refs[i]);
    CFRelease(cache);
}

int main(int argc,const char **argv) {
    @autoreleasepool {
        BOOL rgb=argc==7 && !strcmp(argv[6],"444");
        assert(argc==4 || argc==6 || rgb);
        int w=atoi(argv[1]),h=atoi(argv[2]);
        assert((w==1920 && h==1080) || (w==2304 && h==1440));
        NSData *au=[NSData dataWithContentsOfFile:@(argv[3])];
        Nals n;
        assert(au.length<=2*P && inspectAU(au.bytes,au.length,&n) && !n.suffix);
        Decoder *decoder=calloc(1,sizeof(Decoder));
        assert(decoder);
        decoder->width=w; decoder->height=h;
        int rc=decode(decoder,au.bytes,(int)au.length);
        if (rc) fprintf(stderr,"Hardware decode failed (%d)\n",rc);
        assert(!rc && decoder->pic);
        CVPixelBufferRef pic=decoder->pic;
        CFTypeRef matrix=CVBufferCopyAttachment(pic,kCVImageBufferYCbCrMatrixKey,NULL);
        assert(matrix && CFEqual(matrix,kCVImageBufferYCbCrMatrix_ITU_R_709_2));
        CFRelease(matrix);
        id<MTLDevice> device=MTLCreateSystemDefaultDevice();
        NSError *err=nil;
        NSString *src=[NSString stringWithContentsOfFile:@"Video.metal" encoding:NSUTF8StringEncoding error:&err];
        id<MTLLibrary> lib=[device newLibraryWithSource:src options:nil error:&err];
        if (!lib) NSLog(@"%@",err);
        assert(lib);
        render(device,lib,pic,NULL,NULL,[@(argv[3]) stringByAppendingString:@".bgra"]);
        if (rgb) {
            NSData *au444=[NSData dataWithContentsOfFile:@(argv[4])];
            NSData *next=[NSData dataWithContentsOfFile:@(argv[5])];
            assert(au444.length>au.length && !memcmp(au444.bytes,au.bytes,au.length));
            assert(inspectAU(au444.bytes,au444.length,&n) && n.suffix);
            RNChroma444 *bridge=[[RNChroma444 alloc] initWithWide:w==2304];
            assert(![bridge parse:au444.bytes length:au444.length-1].generation);
            RN444Tag start=[bridge parse:au444.bytes length:au444.length];
            RN444Tag refresh=[bridge parse:next.bytes length:next.length];
            assert(start.generation && refresh.generation==start.generation);
            assert(start.tiles && refresh.tiles+1==start.tiles);
            assert([bridge parse:au444.bytes length:au444.length].generation==start.generation);
            CVPixelBufferRef side=NULL;
            for (int i=0;!side && i<200;i++) {
                [NSThread sleepForTimeInterval:.005];
                side=[bridge copyDetail:start.generation];
            }
            assert(side && ![bridge copyDetail:start.generation+1]);
            assert(CVPixelBufferGetWidth(side)==(size_t)w && CVPixelBufferGetHeight(side)==(size_t)h);
            render(device,lib,pic,side,refresh.mask,[@(argv[4]) stringByAppendingString:@".bgra"]);
            CVPixelBufferRelease(side);
        } else if (argc==6) {
            NSData *packet=[NSData dataWithContentsOfFile:@(argv[4])];
            NSData *refresh=[NSData dataWithContentsOfFile:@(argv[5])];
            assert(packet.length>au.length && !memcmp(packet.bytes,au.bytes,au.length));
            assert(inspectAU(packet.bytes,packet.length,&n) && n.suffix);
            RM10Color *bridge=[[RM10Color alloc] initWithWidth:w height:h];
            assert([bridge prepare:packet.bytes length:(int)packet.length-1]==0);
            uint32_t token=[bridge prepare:packet.bytes length:(int)packet.length];
            assert(token);
            uint8_t mask[RM10MaxMask]={0};
            CVPixelBufferRef prev=NULL,side=NULL;
            assert(![bridge copySelectedDetail:pic number:0 generation:token previous:&prev mask:mask]);
            // Only this test waits. Production skips a late layer.
            uint32_t number=0;
            for (int i=0;!side && i<200;i++) {
                [NSThread sleepForTimeInterval:.005];
                token=[bridge prepare:refresh.bytes length:(int)refresh.length];
                assert(token);
                side=[bridge copySelectedDetail:pic number:++number generation:token previous:&prev mask:mask];
            }
            assert(side && prev && CVPixelBufferGetWidth(side)==(size_t)w && CVPixelBufferGetHeight(side)==(size_t)h/3);
            render(device,lib,pic,side,mask,[@(argv[4]) stringByAppendingString:@".bgra"]);
            CVPixelBufferRelease(prev);
            CVPixelBufferRelease(side);
            assert(![bridge copySelectedDetail:pic number:number+2 generation:token previous:&prev mask:mask]);
            assert(![bridge copySelectedDetail:pic number:number+3 generation:0 previous:&prev mask:mask]);
        }
        release_decoder(decoder);
        free(decoder);
        printf("HEVC hardware decode, 420v, BT.709, %s %dx%d OK\n",rgb ? "convert709 + composite444" : argc==6 ? "convert709 + composite422" : "convert709",w,h);
    }
}
