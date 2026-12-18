// SPDX-License-Identifier: GPL-3.0-or-later
// Standalone readback of synthetic pixels. No control or network libraries.
#import <Foundation/Foundation.h>
#import "../PointerMetal.h"
#include <assert.h>

enum { W=128,H=96,X=33,Y=32 };
static uint8_t luma[W*H],color[W*H/2],output[W*H*4*4];
static const char *arrow[]={
    "#", "##", "#.#", "#..#", "#...#", "#....#",
    "#.....#", "#......#", "#.......#", "#........#",
    "#.........#", "#..........#", "#.....######",
    "#..#..#", "#.# #..#", "##  #..#", "#    #..#",
    "     #..#", "      ##"
};
static id<MTLTexture> texture(id<MTLDevice> device,MTLPixelFormat fmt,int divisor) {
    MTLTextureDescriptor *desc=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:
        fmt width:divisor?W/divisor:2*W height:divisor?H/divisor:2*H mipmapped:NO];
    desc.storageMode=MTLStorageModeShared;
    desc.usage=fmt==MTLPixelFormatBGRA8Unorm?MTLTextureUsageRenderTarget:MTLTextureUsageShaderRead;
    return [device newTextureWithDescriptor:desc];
}
int main(int argc,char **argv) {
    @autoreleasepool {
        id<MTLDevice> gpu=MTLCreateSystemDefaultDevice();
        id<MTLCommandQueue> queue=[gpu newCommandQueue];
        NSString *source=[NSString stringWithContentsOfFile:@"Video.metal" encoding:NSUTF8StringEncoding error:NULL];
        NSError *err=nil;
        id<MTLLibrary> lib=[gpu newLibraryWithSource:source options:nil error:&err];
        if(!lib){NSLog(@"%@",err);return 2;}
        id<MTLComputePipelineState> kernel=[gpu newComputePipelineStateWithFunction:
            [lib newFunctionWithName:@"pointerProbe"] error:&err];
        MTLRenderPipelineDescriptor *d=[MTLRenderPipelineDescriptor new];
        d.vertexFunction=[lib newFunctionWithName:@"pointerQuad"];
        d.fragmentFunction=[lib newFunctionWithName:@"pointerCover"];
        d.colorAttachments[0].pixelFormat=MTLPixelFormatBGRA8Unorm;
        id<MTLRenderPipelineState> cover=[gpu newRenderPipelineStateWithDescriptor:d error:&err];
        assert(kernel && cover);
        id<MTLTexture> y=texture(gpu,MTLPixelFormatR8Unorm,1);
        id<MTLTexture> uv=texture(gpu,MTLPixelFormatRG8Unorm,2);
        id<MTLTexture> image=texture(gpu,MTLPixelFormatBGRA8Unorm,1);
        id<MTLBuffer> hit=[gpu newBufferWithLength:4 options:MTLResourceStorageModeShared];
        id<MTLTexture> normal=image,large=texture(gpu,MTLPixelFormatBGRA8Unorm,0);
        int failed=0;
        for (int zoom=1;zoom<=2;zoom++) for (int test=0;test<38;test++) {
            image=zoom==1?normal:large;
            RNPoint points[]={{W-1,0},{X+1,Y-1}};
            memset(luma,test==2?16:test==3?235:128,sizeof luma);
            memset(color,128,sizeof color);
            int scale=test==4?5:test==5?6:4;
            for(int j=0;j<(19*scale+3)/4;j++)for(int i=0;i<12*scale/4;i++){
                int row=(4*j+2)/scale, col=(4*i+2)/scale;
                if(row>=19)continue;
                const char *s=arrow[row];
                if(col>=strlen(s) || s[col]==' ' || test==6)continue;
                luma[(Y+j)*W+X+i]=((s[col]=='#')^(test==1))?16:235;
            }
            if(test==7) points[1]=(RNPoint){X+19,Y};
            if(test==8) luma[(Y+1)*W+X+10]=16;
            if(test==9) memset(color,230,sizeof color);
            if(test==10) memset(luma+(Y+13)*W,128,W*6);
            if(test==11) for(int i=0;i<20;i++) luma[(Y+i)*W+X+4]=16;
            int shape=test<12||test>=36?0:test<22||test==32||test==33?1:2;
            int pw=12,ph=19;
            if(test>=12){
                scale=test==36?7:test==37?8:4+((test-12)%5);
                int iw=shape==1?7:shape==2?15:12,ih=shape?15:19;
                pw=(iw*scale+3)/4;ph=(ih*scale+3)/4;
                if(shape)points[1]=(RNPoint){X+pw/2+1,Y+ph/2-1};
                int bg=test%2?16:235;
                memset(luma,bg,sizeof luma);
                for(int j=0;j<ph;j++)for(int i=0;i<pw;i++){
                    int r=(j*4+2)/scale,c=(i*4+2)/scale;
                    if (c>=iw || r>=ih) continue;
                    if(shape==0){
                        if(c<strlen(arrow[r]) && arrow[r][c]!=' ')
                            luma[(Y+j)*W+X+i]=arrow[r][c]=='#'?16:235;
                    } else if(shape==1 ? c==3||r==0||r==14 : c==7||r==7)
                        luma[(Y+j)*W+X+i]=251-bg;
                }
                if(test==32||test==34) memset(luma+Y*W+X,bg,pw);
                if(test==33||test==35) luma[(Y-1)*W+X+1]=251-bg;
            } else {pw=12*scale/4; ph=(19*scale+3)/4;}
            if(argc==3 && test==0 && !strcmp(argv[1],"--write-fixture")){
                FILE *f=fopen(argv[2],"wb");
                assert(f && fwrite(luma,1,sizeof luma,f)==sizeof luma);
                fclose(f);
            }
            if(argc==3 && test==0 && !strcmp(argv[1],"--read-fixture")){
                FILE *in=fopen(argv[2],"rb");
                assert(in && fread(luma,1,sizeof luma,in)==sizeof luma);
                fclose(in);
            }
            [y replaceRegion:MTLRegionMake2D(0,0,W,H) mipmapLevel:0 withBytes:luma bytesPerRow:W];
            [uv replaceRegion:MTLRegionMake2D(0,0,W/2,H/2) mipmapLevel:0 withBytes:color bytesPerRow:W];
            id<MTLCommandBuffer> buf=[queue commandBuffer];
            RNProbePointer(buf,kernel,y,uv,points,2,hit);
            MTLRenderPassDescriptor *pass=[MTLRenderPassDescriptor renderPassDescriptor];
            pass.colorAttachments[0].texture=image;
            pass.colorAttachments[0].loadAction=MTLLoadActionClear;
            pass.colorAttachments[0].clearColor=MTLClearColorMake(1,0,0,1);
            pass.colorAttachments[0].storeAction=MTLStoreActionStore;
            id<MTLRenderCommandEncoder> enc=[buf renderCommandEncoderWithDescriptor:pass];
            RNCoverPointer(enc,cover,y,uv,points,2,hit);
            [enc endEncoding];
            [buf commit];[buf waitUntilCompleted];
            assert(buf.status==MTLCommandBufferStatusCompleted);
            uint32_t result=*(uint32_t*)hit.contents;
            [image getBytes:output bytesPerRow:W*zoom*4 fromRegion:MTLRegionMake2D(0,0,W*zoom,H*zoom) mipmapLevel:0];
            unsigned changed=0;
            for(int vj=0;vj<H*zoom;vj++)for(int vi=0;vi<W*zoom;vi++){
                int j=vj/zoom,i=vi/zoom;
                uint8_t *v=output+(vj*W*zoom+vi)*4;
                if(v[2]==255 && !v[0] && !v[1])continue;
                if(i<X || i>=X+pw || j<Y || j>=Y+ph) { fprintf(stderr,"bounds case=%d result=%u zoom=%d pixel=%d,%d dims=%d,%d\n",test,result,zoom,i,j,pw,ph);return 1; }
                assert(i>=X && i<X+pw && j>=Y && j<Y+ph);
                int col=(4*(i-X)+2)/scale,row=(4*(j-Y)+2)/scale;
                if(shape==1) assert(row<15 && col<7 && (col==3||row==0||row==14));
                else if(shape==2) assert(row<15 && col<15 && (col==7||row==7));
                else assert(row<19 && col<strlen(arrow[row]) && arrow[row][col]!=' ');
                assert(abs((int)v[0]-v[1])<=1 && abs((int)v[1]-v[2])<=1);
                changed++;
            }
            bool expected=test<6 || (test>=12 && test<32) || test>=36;
            if((expected && (RNPointerResult(result,2)!=shape+1 || changed<(shape?26:65)*zoom*zoom)) ||
               (!expected && (result!=UINT32_MAX || changed))){
                fprintf(stderr,"case=%d hit=%u changed=%u\n",test,result,changed);failed++;
            }
        }
        if(failed)return 1;
        puts("Pointer Metal: 76 cases, arrow/beam/cross, 5 scales, 1x/2x buffers and rejection OK");
    }
}
