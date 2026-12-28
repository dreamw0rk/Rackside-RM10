// SPDX-License-Identifier: GPL-3.0-or-later
// Start with a full HDMI picture. The expected image is calculated from
// independent CPU fixtures. Check every pixel of the final render, not
// just the GPU classifier or the number of generated fragments.
static void putPointer(uint8_t *dst,RNPoint tip,unsigned kind) {
    if (kind==RNContourArrow) { drawSoftMarker(dst,tip,0);return; }
    if (kind==RNArrow) {
        for(int r=0;r<19;r++) for(int c=0;arrow[r][c];c++)
            if (arrow[r][c]!=' ') dst[(tip.y+r)*W+tip.x+c]=arrow[r][c]=='#'?16:235;
        return;
    }
    if (kind==RNBeam || kind==RNCross) {
        for(int r=-7;r<=7;r++)for(int c=-7;c<=7;c++) {
            bool ink=kind==RNBeam ? c==0 || (abs(c)<=3 && abs(r)==7) : c==0 || r==0;
            if(ink)dst[(tip.y+r)*W+tip.x+c]=16;
        }
    }
}
static void singlePointerCases(id<MTLDevice> gpu,id<MTLCommandQueue> queue,id<MTLLibrary> lib) {
    id<MTLComputePipelineState> probe=[gpu newComputePipelineStateWithFunction:
        [lib newFunctionWithName:@"pointerProbe"] error:NULL];
    id<MTLComputePipelineState> alt=[gpu newComputePipelineStateWithFunction:
        [lib newFunctionWithName:@"findLocalArrow"] error:NULL];
    id<MTLComputePipelineState> planner=[gpu newComputePipelineStateWithFunction:
        [lib newFunctionWithName:@"planPointer"] error:NULL];
    MTLRenderPipelineDescriptor *d=[MTLRenderPipelineDescriptor new];
    d.colorAttachments[0].pixelFormat=MTLPixelFormatBGRA8Unorm;
    d.vertexFunction=[lib newFunctionWithName:@"plane"];
    d.fragmentFunction=[lib newFunctionWithName:@"convert709"];
    id<MTLRenderPipelineState> video=[gpu newRenderPipelineStateWithDescriptor:d error:NULL];
    d.vertexFunction=[lib newFunctionWithName:@"singlePointerQuad"];
    d.fragmentFunction=[lib newFunctionWithName:@"singlePointerColor"];
    id<MTLRenderPipelineState> draw=[gpu newRenderPipelineStateWithDescriptor:d error:NULL];
    assert(probe && alt && planner && video && draw);
    id<MTLTexture> before=texture(gpu,MTLPixelFormatR8Unorm,1);
    id<MTLTexture> uv=texture(gpu,MTLPixelFormatRG8Unorm,2);
    id<MTLTexture> image=texture(gpu,MTLPixelFormatBGRA8Unorm,1);
    id<MTLBuffer> hit=[gpu newBufferWithLength:RNHitBufferSize options:MTLResourceStorageModeShared];
    unsigned moved=0,unchanged=0;
    for (unsigned kind=RNArrow;kind<=RNContourArrow;kind++) {
        RNArrowHistory h={0};
        for(unsigned test=0;test<25;test++) @autoreleasepool {
            RNPoint src=test==0?(RNPoint){25,25}:(RNPoint){55,29};
            RNPoint dest={88,35};
            bool expect=test>=2 && test<=9;
            switch(test) {
                case 3: dest=(RNPoint){src.x+5,src.y}; break;
                case 4: dest=(RNPoint){src.x-5,src.y}; break;
                case 5: dest=(RNPoint){src.x,src.y+7}; break;
                case 6: dest=(RNPoint){src.x,src.y-7}; break;
                case 7: dest=(RNPoint){src.x-11,src.y+8}; break;
                case 8: dest=(RNPoint){src.x+13,src.y-7}; break;
                case 9: dest=(RNPoint){20,41};break;
                case 10: dest=src;break;
                case 11: dest=(RNPoint){src.x+3,src.y-4};break;
                case 12: dest=(RNPoint){W-1,H-1};break;
                case 13: dest=(RNPoint){0,0};break;
            }
            uint64_t now=1000000+8333*test;
            RNPointerBatch batch={.cover=test!=14,.fast=kind==RNContourArrow,
                .reference=h.sample,.priorKind=h.kind,.signature=RNArrowSignature(&h,now)};
            if (test==15) batch.signature=0;
            if (test==16) batch.priorKind=kind==RNBeam ? RNCross : RNBeam;
            if (test==17) batch.signature=2|(3<<8);
            if (test==18) batch.signature=RNArrowSignature(&h,h.received+RNArrowLifeUS+1);
            memset(luma,128,sizeof luma);
            memset(color,128,sizeof color);
            // Stable off-target text-like strokes must remain untouched.
            for(int i=2;i<29;i+=3) for(int j=0;j<5;j++) luma[(88+j)*W+i]=20;
            if (test!=19) putPointer(luma,src,kind);
            if (test==20) luma[dest.y*W+dest.x]=16; // unexpected destination content
            if (test==21) luma[(src.y+1)*W+src.x+(kind==RNBeam?4:9)]=32;
            if (test==22) memset(color,215,sizeof color);
            RNPoint others={17,26};
            RNPoint points[]={dest,src,others};
            if(test==23) putPointer(luma,others,kind);
            if(test==24) putPointer(luma,others,kind==RNContourArrow ? RNArrow : RNBeam);
            if (test==24 && kind!=RNContourArrow) batch.fast=true;
            [before replaceRegion:MTLRegionMake2D(0,0,W,H) mipmapLevel:0 withBytes:luma bytesPerRow:W];
            [uv replaceRegion:MTLRegionMake2D(0,0,W/2,H/2) mipmapLevel:0 withBytes:color bytesPerRow:W];
            id<MTLCommandBuffer> cmd=[queue commandBuffer];
            batch.enabled=true;
            RNPointerProbes jobs=RNProbeFrame(cmd,probe,alt,nil,before,uv,nil,points,3,hit,&batch);
            assert(jobs.started && !jobs.compared);
            BOOL extra=jobs.flex;
            BOOL planned=RNPlanPointer(cmd,planner,before,uv,points,3,hit,&batch,extra);
            MTLRenderPassDescriptor *pass=[MTLRenderPassDescriptor renderPassDescriptor];
            pass.colorAttachments[0].texture=image;
            pass.colorAttachments[0].loadAction=MTLLoadActionDontCare;
            pass.colorAttachments[0].storeAction=MTLStoreActionStore;
            id<MTLRenderCommandEncoder> enc=[cmd renderCommandEncoderWithDescriptor:pass];
            [enc setRenderPipelineState:video];
            [enc setFragmentTexture:before atIndex:0];[enc setFragmentTexture:uv atIndex:1];
            [enc drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
            if (planned) RNDrawPointer(enc,draw,before,uv,hit,NO);
            [enc endEncoding];[cmd commit];[cmd waitUntilCompleted];
            assert(cmd.status==MTLCommandBufferStatusCompleted);
            RNPointerPlan plan=planned?*RNPlan(hit):(RNPointerPlan){0};
            if(test<3) RNObservePointer(&h,plan.sample,(RNPointerKind)plan.kind,now);
            if ((plan.move!=0)!=expect) {
                fprintf(stderr,"plan: kind %u test %u actual %u winner %u/%u shift %d,%d expected %d\n",kind,test,
                    plan.kind,plan.index,plan.move,plan.dx,plan.dy,expect);
                abort();
            }
            if (expect) {
                assert(plan.dx==dest.x-src.x && plan.dy==dest.y-src.y);
                moved++;
            } else unchanged++;
            [image getBytes:output bytesPerRow:W*4 fromRegion:MTLRegionMake2D(0,0,W,H) mipmapLevel:0];
            uint8_t expected[W*H];memcpy(expected,luma,sizeof expected);
            if (expect) {
                for (int r=0;r<85;r++) memset(expected+r*W,128,W);
                putPointer(expected,dest,kind);
            }
            for(int r=0;r<H;r++)for(int c=0;c<W;c++){
                int offset=r*W+c;
                uint8_t *rgb=output+offset*4;
                double base=(expected[offset]-16)/219.;
                double chroma=(color[(r/2)*W+(c&~1)]-128)/224.;
                double bgr[]={base+1.8556*chroma,base-(.187324+.468124)*chroma,base+1.5748*chroma};
                for (int k=0;k<3;k++) {
                    int target=(int)round(fmin(1.,fmax(0.,bgr[k]))*255.);
                    if (abs((int)rgb[k]-target)>1 || rgb[3]!=255) {
                        fprintf(stderr,"pixel: kind %u test %u xy %d,%d expected %d found %u,%u,%u alpha %u\n",
                            kind,test,c,r,target,rgb[0],rgb[1],rgb[2],rgb[3]);
                        abort();
                    }
                }
            }
        }
    }
    printf("Single pointer: %u shifts and %u untouched frames, including overlap, ties, edges and form changes OK\n",
        moved,unchanged);
}
