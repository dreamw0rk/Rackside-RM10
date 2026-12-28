// SPDX-License-Identifier: GPL-3.0-or-later
// Only generated pixels. No HID, actual mouse location or captured window.
static void localArrowCases(id<MTLDevice> gpu,id<MTLCommandQueue> queue,id<MTLLibrary> lib) {
    id<MTLComputePipelineState> probe=[gpu newComputePipelineStateWithFunction:
        [lib newFunctionWithName:@"findLocalArrow"] error:NULL];
    MTLRenderPipelineDescriptor *d=[MTLRenderPipelineDescriptor new];
    d.vertexFunction=[lib newFunctionWithName:@"singlePointerQuad"];
    d.fragmentFunction=[lib newFunctionWithName:@"singlePointerColor"];
    d.colorAttachments[0].pixelFormat=MTLPixelFormatBGRA8Unorm;
    id<MTLRenderPipelineState> cover=[gpu newRenderPipelineStateWithDescriptor:d error:NULL];
    id<MTLComputePipelineState> planner=[gpu newComputePipelineStateWithFunction:
        [lib newFunctionWithName:@"planPointer"] error:NULL];
    assert(probe && cover && planner);
    id<MTLTexture> y=texture(gpu,MTLPixelFormatR8Unorm,1);
    id<MTLTexture> uv=texture(gpu,MTLPixelFormatRG8Unorm,2);
    id<MTLBuffer> hit=[gpu newBufferWithLength:RNHitBufferSize options:MTLResourceStorageModeShared];
    for(int zoom=1;zoom<=2;zoom++) {
        id<MTLTexture> target=texture(gpu,MTLPixelFormatBGRA8Unorm,zoom==1);
        RNArrowHistory h={0};
        for (unsigned scenario=0;scenario<17;scenario++) @autoreleasepool {
            uint64_t now=500000+8333*scenario;
            RNPoint first={26,31},second={79,33};
            RNPoint pos=scenario<2?first:second;
            RNPoint points[]={{1,1},pos,{W-1,H-1}};
            if (scenario==4 || scenario==15) points[0]=first;
            memset(luma,128,sizeof luma);memset(color,128,sizeof color);
            if (scenario!=11 && scenario!=12) drawSoftMarker(luma,pos,0);
            if (scenario==16) {
                points[1]=first;
                drawSoftMarker(luma,first,0);
            }
            if (scenario==2) drawSoftMarker(luma,first,0); // Another identical static icon.
            if (scenario==5) luma[(pos.y+2)*W+pos.x+16]=20;
            if (scenario==6) memset(color,245,sizeof color);
            if (scenario==7) memset(luma+(pos.y+15)*W,128,W*7);
            if (scenario==8) for(int i=0;i<14;i++)luma[(pos.y+i)*W+pos.x+20]=24;
            if (scenario==9) for(int i=0;i<W*H;i++)luma[i]=(i*31)%220+16;
            if (scenario==10) for(int i=0;i<W*H;i++)luma[i]=128;
            if (scenario==11) drawSoftMarker(luma,pos,1);
            if (scenario==12) drawSoftMarker(luma,pos,2);
            [y replaceRegion:MTLRegionMake2D(0,0,W,H) mipmapLevel:0 withBytes:luma bytesPerRow:W];
            [uv replaceRegion:MTLRegionMake2D(0,0,W/2,H/2) mipmapLevel:0 withBytes:color bytesPerRow:W];
            RNPointerBatch batch={.fast=scenario!=13,.cover=scenario!=14,.signature=RNArrowSignature(&h,now),
                .reference=h.sample,.priorKind=h.kind};
            id<MTLCommandBuffer> cmd=[queue commandBuffer];
            *(RNPointerHit*)hit.contents=RNEmptyPointerHit();
            if (scenario==15) ((RNPointerHit*)hit.contents)->visual=0;
            id<MTLComputeCommandEncoder> probes=[cmd computeCommandEncoder];
            BOOL probeRan=RNProbeLocalArrow(probes,probe,y,uv,points,3,hit,&batch);
            [probes endEncoding];
            if (scenario==13 || scenario==14) { assert(!probeRan);continue; }
            assert(probeRan);
            assert(RNPlanPointer(cmd,planner,y,uv,points,3,hit,&batch,YES));
            MTLRenderPassDescriptor *pass=[MTLRenderPassDescriptor renderPassDescriptor];
            pass.colorAttachments[0].texture=target;
            pass.colorAttachments[0].loadAction=MTLLoadActionClear;
            pass.colorAttachments[0].clearColor=MTLClearColorMake(1,0,0,1);
            pass.colorAttachments[0].storeAction=MTLStoreActionStore;
            id<MTLRenderCommandEncoder> enc=[cmd renderCommandEncoderWithDescriptor:pass];
            RNDrawPointer(enc,cover,y,uv,hit,NO);
            [enc endEncoding];[cmd commit];[cmd waitUntilCompleted];
            assert(cmd.status==MTLCommandBufferStatusCompleted);
            const RNArrowResult *a=RNArrowOutput(hit);
            if (scenario==0 || scenario==1 || scenario==3 || scenario==4 || scenario==15) {
                assert(a->winner!=UINT32_MAX && (a->winner&31)==1);
                RNObservePointer(&h,a->candidates[1].sample,RNContourArrow,now);
            } else assert(a->winner==UINT32_MAX);
            if (scenario<=2) assert(!h.trusted);
            if (scenario>=3) assert(h.trusted);
            [target getBytes:output bytesPerRow:W*zoom*4 fromRegion:MTLRegionMake2D(0,0,W*zoom,H*zoom) mipmapLevel:0];
            for(int r=0;r<H*zoom;r++)for(int c=0;c<W*zoom;c++){
                uint8_t *px=output+(r*W*zoom+c)*4;
                bool touched=!(px[2]==255 && !px[0] && !px[1]);
                int x=c/zoom,y=r/zoom;
                int px2=x+second.x-first.x,py2=y+second.y-first.y;
                bool changed=luma[y*W+x]!=128 || (px2<W && py2<H && luma[py2*W+px2]!=128);
                assert(touched==(scenario==4 && changed));
            }
        }
        assert(!RNArrowSignature(&h,h.received+RNArrowLifeUS+1));
        RNObservePointer(&h,(RNArrowLocation){40,30,17,23},RNContourArrow,h.received+RNArrowLifeUS+1);
        assert(!h.trusted);
    }
    puts("Local arrow: 34 cases, two-position proof, static icons, timeout, text, strict priority and pixel contour OK");
}
