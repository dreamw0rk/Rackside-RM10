// SPDX-License-Identifier: GPL-3.0-or-later
// Synthetic 320x192 NV12 only. Verify final pixels from the bundled
// Metal library in an offscreen render. No UI, input or socket APIs.
#import <Foundation/Foundation.h>
#import "PointerMetal.h"
#include <assert.h>
#include <stdio.h>

enum { W=320,H=192,Frames=1250 };
static uint8_t yData[H][W],uvData[H/2][W];
static uint8_t pixels[2][H][W][4];
static id<MTLTexture> texture(id<MTLDevice> gpu,MTLPixelFormat format,int divider,MTLTextureUsage use) {
    MTLTextureDescriptor *d=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:format
        width:W/divider height:H/divider mipmapped:NO];
    d.storageMode=MTLStorageModeShared;
    d.usage=use;
    return [gpu newTextureWithDescriptor:d];
}
static id<MTLRenderPipelineState> render(id<MTLDevice> gpu,id<MTLLibrary> lib,NSString *vertex,NSString *fragment) {
    MTLRenderPipelineDescriptor *d=[MTLRenderPipelineDescriptor new];
    d.vertexFunction=[lib newFunctionWithName:vertex];
    d.fragmentFunction=[lib newFunctionWithName:fragment];
    d.colorAttachments[0].pixelFormat=MTLPixelFormatBGRA8Unorm;
    return [gpu newRenderPipelineStateWithDescriptor:d error:NULL];
}
static id<MTLComputePipelineState> kernel(id<MTLDevice> gpu,id<MTLLibrary> lib,NSString *name) {
    return [gpu newComputePipelineStateWithFunction:[lib newFunctionWithName:name] error:NULL];
}
#include "CursorSweep.inc"
#include "CursorGuards.inc"
#include "CursorParity.inc"
int main(int argc,char **argv) {
    @autoreleasepool {
        if (argc==4 && !strcmp(argv[1],"--compare")) return compareKernels(argv[2],argv[3]);
        if (argc==2 && !strcmp(argv[1],"--emit-sweep")) { writeSweep();return 0; }
        if (argc!=2 && argc!=3) return 2;
        const char *mode=argc==3 ? argv[2] : "";
        bool encodedText=!strcmp(mode,"--encoded-text");
        bool encoded=encodedText || !strcmp(mode,"--encoded");
        bool sweep=encoded || !strcmp(mode,"--sweep");
        bool text=encodedText || !strcmp(mode,"--text");
        bool guards=!strcmp(mode,"--guards");
        if (argc==3 && !sweep && !text && !guards) return 2;
        id<MTLDevice> gpu=MTLCreateSystemDefaultDevice();
        id<MTLCommandQueue> queue=[gpu newCommandQueue];
        id<MTLLibrary> lib=[gpu newLibraryWithURL:[NSURL fileURLWithPath:@(argv[1])] error:NULL];
        id<MTLRenderPipelineState> base=render(gpu,lib,@"plane",text?@"text420":@"convert709");
        id<MTLRenderPipelineState> ink=render(gpu,lib,@"singlePointerQuad",@"singlePointerColor");
        id<MTLComputePipelineState> strict=kernel(gpu,lib,@"pointerProbe");
        id<MTLComputePipelineState> flexible=kernel(gpu,lib,@"findLocalArrow");
        id<MTLComputePipelineState> resolve=kernel(gpu,lib,@"planPointer");
        assert(lib && queue && base && ink && strict && flexible && resolve);
        id<MTLTexture> y=texture(gpu,MTLPixelFormatR8Unorm,1,MTLTextureUsageShaderRead);
        id<MTLTexture> uv=texture(gpu,MTLPixelFormatRG8Unorm,2,MTLTextureUsageShaderRead);
        id<MTLTexture> target[2];
        for(int j=0;j<2;j++)target[j]=texture(gpu,MTLPixelFormatBGRA8Unorm,1,MTLTextureUsageRenderTarget);
        id<MTLBuffer> hit=[gpu newBufferWithLength:RNHitBufferSize options:MTLResourceStorageModeShared];
        unsigned moved=0,unchanged=0,ambiguous=0,eligible=0;
        unsigned slow=0,offset=0,copied=0;
        int worstRemnant=0;
        RNArrowHistory h={0};
        int total=guards ? GuardFrames : sweep ? Sweeps : Frames;
        for(int f=0;f<total;f++) @autoreleasepool {
            if (!(f%(sweep?Steps:25))) h=(RNArrowHistory){0};
            int x=(f%25)%2?124:208;
            RNPoint points[Trail]={{332-x,58},{x,58}};
            unsigned count=sweep ? Trail : guards ? Lag+1 : 2;
            uint64_t now=1000000ull+8333ull*f;
            bool expected=false;
            if (guards) expected=guardFrame(f,points,&h,now);
            else if (sweep) sweepFrame(f,points);
            if (encoded || (!guards && !sweep)) {
                assert(fread(yData,1,sizeof yData,stdin)==sizeof yData);
                assert(fread(uvData,1,sizeof uvData,stdin)==sizeof uvData);
            }
            RNPointerBatch batch={.cover=true,.fast=true,.priorKind=h.kind,
                .reference=h.sample,.signature=RNArrowSignature(&h,now)};
            [y replaceRegion:MTLRegionMake2D(0,0,W,H) mipmapLevel:0 withBytes:yData bytesPerRow:W];
            [uv replaceRegion:MTLRegionMake2D(0,0,W/2,H/2) mipmapLevel:0 withBytes:uvData bytesPerRow:W];
            id<MTLCommandBuffer> cmd=[queue commandBuffer];
            batch.enabled=true;
            RNPointerProbes jobs=RNProbeFrame(cmd,strict,flexible,nil,y,uv,nil,points,count,hit,&batch);
            assert(jobs.started && jobs.flex && !jobs.compared);
            assert(RNPlanPointer(cmd,resolve,y,uv,points,count,hit,&batch,YES));
            for(int j=0;j<2;j++) {
                MTLRenderPassDescriptor *pass=[MTLRenderPassDescriptor renderPassDescriptor];
                pass.colorAttachments[0].texture=target[j];
                pass.colorAttachments[0].loadAction=MTLLoadActionDontCare;
                pass.colorAttachments[0].storeAction=MTLStoreActionStore;
                id<MTLRenderCommandEncoder> enc=[cmd renderCommandEncoderWithDescriptor:pass];
                [enc setRenderPipelineState:base];
                unsigned options=1024|50;
                if (text) [enc setFragmentBytes:&options length:sizeof(options) atIndex:1];
                [enc setFragmentTexture:y atIndex:0];[enc setFragmentTexture:uv atIndex:1];
                [enc drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
                if (j) RNDrawPointer(enc,ink,y,uv,hit,text);
                [enc endEncoding];
            }
            [cmd commit];[cmd waitUntilCompleted];assert(cmd.status==MTLCommandBufferStatusCompleted);
            for(int j=0;j<2;j++) [target[j] getBytes:pixels[j] bytesPerRow:W*4 fromRegion:MTLRegionMake2D(0,0,W,H) mipmapLevel:0];
            RNPointerPlan p=*RNPlan(hit);
            if(p.kind) eligible++;
            RNObservePointer(&h,p.sample,(RNPointerKind)p.kind,now);
            if (guards) {
                if (expected!=(p.move!=0)) {
                    fprintf(stderr,"guard case=%d kind=%u moved=%u expected=%u\n",f,p.kind,p.move,expected);
                    ambiguous++;
                    continue;
                }
                sweepCheck(f>=GuardFrames/2,points,p);
                if (p.move) moved++;else unchanged++;
                continue;
            }
            if (sweep) {
                assert(!p.move || f%Steps>=2);
                if (encoded) copied+=encodedCheck(f>=Sweeps/2,points,p,text,&worstRemnant);
                else sweepCheck(f>=Sweeps/2,points,p);
                if (p.move) moved++;else unchanged++;
                if (p.move && (f/Steps/Lanes)%Speeds==0) slow++;
                if (p.move && (points[Lag].x+p.dx!=points[0].x || points[Lag].y+p.dy!=points[0].y)) offset++;
                continue;
            }
            if (!p.move) {
                assert(memcmp(pixels[0],pixels[1],sizeof pixels[0])==0);
                unchanged++;
                continue;
            }
            assert(p.index==1 && p.dx==points[0].x-x && p.dy==0 && f%25>=2);
            // Both clips have one original cursor on an otherwise
            // uniform field. A visible contrast patch may only remain
            // at the requested destination, including after compression.
            unsigned srcInk=0,dstInk=0;
            int bg=pixels[0][p.refY][p.refX][1];
            for(int row=0;row<H;row++)for(int col=0;col<W;col++) {
                bool from=col>=x-5 && col<x+35 && row>=53 && row<105;
                bool to=col>=points[0].x-5 && col<points[0].x+35 && row>=53 && row<105;
                int original=pixels[0][row][col][1],final=pixels[1][row][col][1];
                if (from) {
                    if (abs(original-bg)>44) srcInk++;
                    if (abs(final-bg)>worstRemnant) worstRemnant=abs(final-bg);
                    if (abs(final-bg)>6) ambiguous++;
                } else if (to) {
                    int source=pixels[0][row][col-p.dx][1];
                    if (abs(source-bg)>44) {
                        assert(abs(final-source)<=(text?9:1));
                        dstInk++;
                    }
                } else assert(!memcmp(pixels[0][row][col],pixels[1][row][col],4));
            }
            assert(srcInk>10 && srcInk==dstInk);
            moved++;
        }
        if (guards) {
            printf("guards=%d relocated=%u unchanged=%u failed=%u\n",GuardFrames,moved,unchanged,ambiguous);
            return ambiguous ? 1 : 0;
        }
        if (sweep) {
            printf("sweep=%d relocated=%u unchanged=%u slow=%u offset=%u\n",Sweeps,moved,unchanged,slow,offset);
            if (encoded) {
                assert(getc(stdin)==EOF);
                printf("verified_pixels=%u max_residue=%d\n",copied,worstRemnant);
                return moved>=1500 && slow>=200 && !offset && worstRemnant<=6 ? 0 : 1;
            }
            return moved>=1700 && slow>=250 && !offset ? 0 : 1;
        }
        assert(getc(stdin)==EOF && moved+unchanged==Frames);
        printf("frames=%u candidates=%u relocated=%u unchanged=%u residue_pixels=%u max_residue=%d\n",
            Frames,eligible,moved,unchanged,ambiguous,worstRemnant);
        return moved && !ambiguous && worstRemnant<=3 ? 0 : 1;
    }
}
