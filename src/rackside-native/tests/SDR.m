// SPDX-License-Identifier: GPL-3.0-or-later
// Offscreen HEVC checks. Pipe modes keep every input and output in
// memory, including auxiliary images. No displays or networking.
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#import "RM10Color.h"
#import "../Chroma444.h"
#include "../Annex.h"
#include "../Upscale.h"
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

// The historical guided420 control only exists in the source probe.
static id<MTLLibrary> controlLibrary;
static void renderRegion(id<MTLDevice> device,id<MTLLibrary> lib,CVPixelBufferRef pic,
                   CVPixelBufferRef side,const uint8_t *mask,NSString *path,
                   NSString *edgeProbe,uint32_t flags,MTLRegion roi) {
    size_t w=CVPixelBufferGetWidth(pic),h=CVPixelBufferGetHeight(pic);
    BOOL rgb=side && CVPixelBufferGetHeight(side)==h;
    NSString *name=edgeProbe ?: (rgb ? @"composite444" : side ? @"composite422" : @"convert709");
    // Each test process has exactly one device, library pair and target format.
    static NSMutableDictionary<NSString *,id<MTLRenderPipelineState>> *pipelines;
    if (!pipelines) pipelines=[NSMutableDictionary dictionary];
    id<MTLRenderPipelineState> pipeline=pipelines[name];
    if (!pipeline) {
        if ([name isEqual:@"guided420"]) lib=controlLibrary;
        MTLRenderPipelineDescriptor *p=[MTLRenderPipelineDescriptor new];
        p.vertexFunction=[lib newFunctionWithName:@"plane"];
        p.fragmentFunction=[lib newFunctionWithName:name];
        p.colorAttachments[0].pixelFormat=MTLPixelFormatBGRA8Unorm;
        NSError *err=nil;
        pipeline=[device newRenderPipelineStateWithDescriptor:p error:&err];
        if (!pipeline) NSLog(@"%@",err);
        assert(pipeline);
        pipelines[name]=pipeline;
    }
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
    static id<MTLCommandQueue> queue;
    if (!queue) queue=[device newCommandQueue];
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
    if (flags) {
        [enc setFragmentBytes:&flags length:sizeof(flags) atIndex:1];
    }
    [enc drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
    [enc endEncoding];
    [cmd commit];
    [cmd waitUntilCompleted];
    assert(cmd.status==MTLCommandBufferStatusCompleted);
    NSUInteger rowBytes=roi.size.width*4;
    NSMutableData *pixels=[NSMutableData dataWithLength:rowBytes*roi.size.height];
    [output getBytes:pixels.mutableBytes bytesPerRow:rowBytes fromRegion:roi mipmapLevel:0];
    if (path) {
        assert([pixels writeToFile:path atomically:YES]);
    } else {
        assert(fwrite(pixels.bytes,1,pixels.length,stdout)==pixels.length);
    }
    for (unsigned i=0;i<4;i++) if (refs[i]) CFRelease(refs[i]);
    CFRelease(cache);
}

static void render(id<MTLDevice> device,id<MTLLibrary> lib,CVPixelBufferRef pic,
                   CVPixelBufferRef side,const uint8_t *mask,NSString *path,
                   NSString *edgeProbe,uint32_t flags) {
    MTLRegion roi=MTLRegionMake2D(0,0,CVPixelBufferGetWidth(pic),CVPixelBufferGetHeight(pic));
    renderRegion(device,lib,pic,side,mask,path,edgeProbe,flags,roi);
}

static void compareEdges(id<MTLDevice> device,id<MTLLibrary> lib,CVPixelBufferRef pic,
                         CVPixelBufferRef side,const uint8_t *mask,NSString *base) {
    NSString *effect=!side ? @"text420" : CVPixelBufferGetHeight(pic)==CVPixelBufferGetHeight(side)
        ? @"text444" : @"text422";
    render(device,lib,pic,side,mask,[base stringByAppendingFormat:@".%@.bgra",effect],effect,RNSmoothChromaFlag);
    render(device,lib,pic,side,mask,[base stringByAppendingString:@".glyph.bgra"],effect,RNTextColorFlag);
    if (!side) render(device,lib,pic,NULL,NULL,[base stringByAppendingString:@".guided420.bgra"],@"guided420",0);
    else {
        size_t count=((CVPixelBufferGetWidth(pic)+63)/64)*((CVPixelBufferGetHeight(pic)+31)/32);
        NSData *bits=[NSData dataWithBytes:mask length:(count+7)/8];
        assert([bits writeToFile:[base stringByAppendingString:@".tiles"] atomically:YES]);
    }
}

static NSData *readPacket(void) {
    uint32_t len;
    assert(fread(&len,1,4,stdin)==4);
    len=ntohl(len);
    assert(len>=6 && len<=170000);
    NSMutableData *data=[NSMutableData dataWithLength:len];
    assert(fread(data.mutableBytes,1,len,stdin)==len);
    return data;
}

// Three complete cycles from --bench-chart. Only the public text column
// is read back. This is synchronous quality measurement, not frame pacing.
static void replay(id<MTLDevice> device,id<MTLLibrary> lib,Decoder *decoder) {
    assert(decoder->width==1920 && decoder->height==1080);
    RNChroma444 *bridge=[[RNChroma444 alloc] initWithWide:NO];
    MTLRegion roi=MTLRegionMake2D(576,416,448,288);
    for (unsigned frame=0;frame<1800;frame++) @autoreleasepool {
        uint32_t n;
        assert(fread(&n,1,4,stdin)==4);
        n=ntohl(n);
        int key=fgetc(stdin);
        assert(n>=6 && n<=170000 && (key==0 || key==1) && (frame || key));
        NSMutableData *au=[NSMutableData dataWithLength:n];
        assert(fread(au.mutableBytes,1,n,stdin)==n);
        Nals info;
        assert(inspectAU(au.bytes,n,&info));
        RN444Tag tag=[bridge parse:au.bytes length:n];
        assert((tag.generation!=0)==info.suffix);
        assert(!decode(decoder,au.bytes,(int)n));
        CVPixelBufferRef pic=decoder->pic;
        uint8_t tiles[7*9]={0};
        for (unsigned j=0;j<9;j++) for (unsigned i=0;i<7;i++) {
            unsigned tile=(13+j)*30+9+i;
            tiles[7*j+i]=(tag.mask[tile/8]>>(tile%8))&1;
        }
        assert(fwrite(tiles,1,sizeof(tiles),stdout)==sizeof(tiles));
        renderRegion(device,lib,pic,NULL,NULL,nil,nil,0,roi);
        renderRegion(device,lib,pic,NULL,NULL,nil,@"text420",RNSmoothChromaFlag,roi);
        renderRegion(device,lib,pic,NULL,NULL,nil,@"guided420",0,roi);
        renderRegion(device,lib,pic,NULL,NULL,nil,@"text420",RNTextColorFlag,roi);
        if (tag.generation) {
            CVPixelBufferRef side=NULL;
            for (int i=0;!side && i<200;i++) {
                side=[bridge copyDetail:tag.generation];
                if (!side) [NSThread sleepForTimeInterval:.005];
            }
            assert(side);
            renderRegion(device,lib,pic,side,tag.mask,nil,@"composite444",0,roi);
            renderRegion(device,lib,pic,side,tag.mask,nil,@"text444",RNTextColorFlag,roi);
            CVPixelBufferRelease(side);
        } else {
            renderRegion(device,lib,pic,NULL,NULL,nil,nil,0,roi);
            renderRegion(device,lib,pic,NULL,NULL,nil,@"text420",RNTextColorFlag,roi);
        }
    }
    assert(fgetc(stdin)==EOF);
}

int main(int argc,const char **argv) {
    @autoreleasepool {
        BOOL edges=argc>=5 && !strcmp(argv[argc-1],"--edges");
        if (edges) argc--;
        BOOL pipe422=argc==4 && !strcmp(argv[3],"--pipe422");
        BOOL pipeMode=pipe422 || (argc==4 && !strcmp(argv[3],"--pipe"));
        BOOL rgb=(pipeMode && !pipe422) || (argc==7 && !strcmp(argv[6],"444"));
        assert((argc==4 || argc==6 || rgb) && !(edges && pipeMode));
        int w=atoi(argv[1]),h=atoi(argv[2]);
        assert((w==1920 && h==1080) || (w==2304 && h==1440));
        Decoder *decoder=calloc(1,sizeof(Decoder));
        assert(decoder);
        decoder->width=w; decoder->height=h;
        BOOL scroll=argc==4 && !strcmp(argv[3],"--scroll");
        id<MTLDevice> device=MTLCreateSystemDefaultDevice();
        NSError *err=nil;
        NSString *src=[NSString stringWithContentsOfFile:@"Video.metal" encoding:NSUTF8StringEncoding error:&err];
        if (edges || scroll) {
            NSString *extra=[NSString stringWithContentsOfFile:@"tests/Guided420.metal" encoding:NSUTF8StringEncoding error:&err];
            assert(extra.length);
            src=[src stringByAppendingFormat:@"\n%@",extra];
        }
        id<MTLLibrary> lib=[device newLibraryWithSource:src options:nil error:&err];
        if (!lib) NSLog(@"%@",err);
        assert(lib);
        controlLibrary=lib;
        // Use the signed bundle for every shipping shader when requested.
        const char *bundle=getenv("PRIZMA_TEST_METALLIB");
        if (bundle && *bundle) {
            lib=[device newLibraryWithURL:[NSURL fileURLWithPath:@(bundle)] error:&err];
            if (!lib) NSLog(@"%@",err);
            assert(lib);
        }
        if (scroll) {
            replay(device,lib,decoder);
            release_decoder(decoder);
            free(decoder);
            return 0;
        }
        NSData *au=pipeMode ? readPacket() : [NSData dataWithContentsOfFile:@(argv[3])];
        Nals n;
        assert(au.length<=2*P && inspectAU(au.bytes,au.length,&n) && !n.suffix);
        int rc=decode(decoder,au.bytes,(int)au.length);
        if (rc) fprintf(stderr,"Hardware decode failed (%d)\n",rc);
        assert(!rc && decoder->pic);
        CVPixelBufferRef pic=decoder->pic;
        CFTypeRef matrix=CVBufferCopyAttachment(pic,kCVImageBufferYCbCrMatrixKey,NULL);
        assert(matrix && CFEqual(matrix,kCVImageBufferYCbCrMatrix_ITU_R_709_2));
        CFRelease(matrix);
        render(device,lib,pic,NULL,NULL,pipeMode ? nil : [@(argv[3]) stringByAppendingString:@".bgra"],nil,0);
        if (edges) compareEdges(device,lib,pic,NULL,NULL,@(argv[3]));
        if (rgb) {
            NSData *au444=pipeMode ? readPacket() : [NSData dataWithContentsOfFile:@(argv[4])];
            NSData *next=pipeMode ? nil : [NSData dataWithContentsOfFile:@(argv[5])];
            assert(au444.length>au.length && !memcmp(au444.bytes,au.bytes,au.length));
            assert(inspectAU(au444.bytes,au444.length,&n) && n.suffix);
            RNChroma444 *bridge=[[RNChroma444 alloc] initWithWide:w==2304];
            assert(![bridge parse:au444.bytes length:au444.length-1].generation);
            RN444Tag start=[bridge parse:au444.bytes length:au444.length];
            RN444Tag refresh=pipeMode ? start : [bridge parse:next.bytes length:next.length];
            assert(start.generation && refresh.generation==start.generation);
            if (pipeMode) {
                assert(start.tiles==(unsigned)((w+63)/64)*((h+31)/32) && fgetc(stdin)==EOF);
            } else {
                assert(start.tiles && refresh.tiles+1==start.tiles);
            }
            assert([bridge parse:au444.bytes length:au444.length].generation==start.generation);
            CVPixelBufferRef side=NULL;
            for (int i=0;!side && i<200;i++) {
                [NSThread sleepForTimeInterval:.005];
                side=[bridge copyDetail:start.generation];
            }
            assert(side && ![bridge copyDetail:start.generation+1]);
            assert(CVPixelBufferGetWidth(side)==(size_t)w && CVPixelBufferGetHeight(side)==(size_t)h);
            render(device,lib,pic,side,refresh.mask,pipeMode ? nil : [@(argv[4]) stringByAppendingString:@".bgra"],nil,0);
            if (edges) compareEdges(device,lib,pic,side,refresh.mask,@(argv[4]));
            CVPixelBufferRelease(side);
        } else if (argc==6 || pipe422) {
            NSData *packet=pipe422 ? readPacket() : [NSData dataWithContentsOfFile:@(argv[4])];
            NSData *refresh=pipe422 ? readPacket() : [NSData dataWithContentsOfFile:@(argv[5])];
            assert(!pipe422 || fgetc(stdin)==EOF);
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
            render(device,lib,pic,side,mask,pipe422 ? nil : [@(argv[4]) stringByAppendingString:@".bgra"],nil,0);
            if (edges) compareEdges(device,lib,pic,side,mask,@(argv[4]));
            CVPixelBufferRelease(prev);
            CVPixelBufferRelease(side);
            assert(![bridge copySelectedDetail:pic number:number+2 generation:token previous:&prev mask:mask]);
            assert(![bridge copySelectedDetail:pic number:number+3 generation:0 previous:&prev mask:mask]);
        }
        release_decoder(decoder);
        free(decoder);
        if (!pipeMode) printf("HEVC hardware decode, 420v, BT.709, %s %dx%d OK\n",rgb ? "convert709 + composite444" : argc==6 ? "convert709 + composite422" : "convert709",w,h);
    }
}
