// SPDX-License-Identifier: GPL-3.0-or-later
// Exercise timing-only motion with stylized, anti-aliased cursor shapes,
// prior/current NV12 luma planes and negative controls. No screen APIs.
static void sizedMarker(uint8_t *dst,int width,int height,RNPoint p,int shape) {
    for(int y=0;y<23;y++) for(int x=0;x<19;x++) {
        bool ink=shape==1 ? (x>=7 && x<=9) || y<2 || y>=21 :
            shape==2 ? (x==9 || x==10 || y==11 || y==12) :
            (y<=16 && x*5<=4*y) || (y>12 && x>=y/3 && x<=y/3+3);
        if (!ink) continue;
        int dx=p.x+x-(shape?9:1),dy=p.y+y-(shape?11:1);
        if (dx<0 || dy<0 || dx>=width || dy>=height) continue;
        dst[dy*width+dx]=(x==0 || y==0 || x*5>4*y-6)?225:32;
    }
}
static void drawSoftMarker(uint8_t *dst,RNPoint p,int shape) { sizedMarker(dst,W,H,p,shape); }

// Eleven recent positions. Some are newer than the actual cursor due
// to transport latency, some are older. Prefer a missing sample to an
// estimate for an adjacent event, especially with dense motion.
static void pathChecks(id<MTLDevice> gpu,id<MTLCommandQueue> queue,id<MTLComputePipelineState> pipeline) {
    enum { side=400 };
    MTLTextureDescriptor *d=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatR8Unorm
        width:side height:side mipmapped:NO];
    d.storageMode=MTLStorageModeShared;
    d.usage=MTLTextureUsageShaderRead;
    id<MTLTexture> before=[gpu newTextureWithDescriptor:d],after=[gpu newTextureWithDescriptor:d];
    id<MTLBuffer> hit=[gpu newBufferWithLength:sizeof(RNPointerHit)+RNPointerCapacity*sizeof(RNMotionScore)
        options:MTLResourceStorageModeShared];
    static uint8_t a[side*side],b[side*side],background[side*side];
    for(int pix=0;pix<side*side;pix++) background[pix]=127+(pix%7);
    unsigned accepted=0,rejected=0;
    for(int shape=0;shape<3;shape++) for(int step=5;step<=30;step+=5)
    for(int drift=-1;drift<=1;drift++) for(int previous=1;previous<=2;previous++)
    for(int i=0;i<8;i++) @autoreleasepool {
        RNPoint track[11];
        uint64_t times[11];
        for(int j=0;j<11;j++){
            track[j]=(RNPoint){side/2+(int)lrint(step*(5-j)*cos(i*M_PI/4)),
                               side/2+(int)lrint(step*(5-j)*sin(i*M_PI/4))};
            times[j]=1000000-8333*j;
        }
        memcpy(a,background,sizeof(a));memcpy(b,background,sizeof(b));
        RNPoint old=track[5+previous],now=track[5];
        old.x+=drift;old.y-=drift;now.x+=drift;now.y-=drift;
        sizedMarker(a,side,side,old,shape);sizedMarker(b,side,side,now,shape);
        [before replaceRegion:MTLRegionMake2D(0,0,side,side) mipmapLevel:0 withBytes:a bytesPerRow:side];
        [after replaceRegion:MTLRegionMake2D(0,0,side,side) mipmapLevel:0 withBytes:b bytesPerRow:side];
        id<MTLCommandBuffer> cmd=[queue commandBuffer];
        id<MTLComputeCommandEncoder> probes=[cmd computeCommandEncoder];
        assert(RNProbeChange(probes,pipeline,after,before,track,11,hit));
        [probes endEncoding];
        [cmd commit];[cmd waitUntilCompleted];
        assert(cmd.status==MTLCommandBufferStatusCompleted);
        const RNMotionScore *scores=(const RNMotionScore *)((const RNPointerHit *)hit.contents+1);
        unsigned winner=RNMovingPoint(scores,times,11);
        if(winner==RNPointerCapacity) rejected++;
        else { assert(winner==5);accepted++; }
    }
    assert(accepted>=500 && accepted+rejected==864);
    printf("864 motion paths: %u correct, %u inconclusive, no adjacent event chosen\n",accepted,rejected);
}
static void changeChecks(id<MTLDevice> gpu,id<MTLCommandQueue> queue,id<MTLLibrary> lib) {
    id<MTLComputePipelineState> pipeline=[gpu newComputePipelineStateWithFunction:[lib newFunctionWithName:@"pointerChanges"] error:NULL];
    assert(pipeline);
    pathChecks(gpu,queue,pipeline);
    id<MTLTexture> before=texture(gpu,MTLPixelFormatR8Unorm,1),after=texture(gpu,MTLPixelFormatR8Unorm,1);
    id<MTLBuffer> buf=[gpu newBufferWithLength:sizeof(RNPointerHit)+RNPointerCapacity*sizeof(RNMotionScore)
        options:MTLResourceStorageModeShared];
    uint8_t a[W*H],b[W*H];
    RNPoint track[]={{96,52},{73,52},{22,24}};
    uint64_t times[]={1000,900,0};
    for (int test=0;test<=11;test++) @autoreleasepool {
        for(int i=0;i<W*H;i++) a[i]=b[i]=(uint8_t)(127+((3*i)%7));
        if (test<3) {
            drawSoftMarker(a,track[2],test);
            drawSoftMarker(b,track[0],test);
        } else if (test==3) {
            drawSoftMarker(a,track[2],0);
            drawSoftMarker(b,track[1],0);
        } else if (test==4) {
            drawSoftMarker(a,track[0],0);
            drawSoftMarker(b,track[2],0); // direction reversed
        } else if (test==5) {
            drawSoftMarker(b,track[0],0); // only an appearance
        } else if (test==6) {
            drawSoftMarker(a,track[2],0); // only disappearance
        } else if (test==7) {
            drawSoftMarker(a,track[0],1);drawSoftMarker(b,track[0],1); // stationary
        } else if (test==8) {
            memset(b,200,sizeof b); // exposure jump
        } else if (test==9) {
            for(int i=0;i<W*H;i++) {
                a[i]=(i/5)%2?32:226;
                b[i]=255-a[i]; // shifted texture
            }
        } else if(test==10) {
            for (int y=0;y<23;y++) { a[(24+y)*W+22]=16; b[(52+y)*W+96]=16; } // caret
        } else {
            drawSoftMarker(a,track[2],0);drawSoftMarker(b,(RNPoint){52,10},0); // unrelated region
        }
        [before replaceRegion:MTLRegionMake2D(0,0,W,H) mipmapLevel:0 withBytes:a bytesPerRow:W];
        [after replaceRegion:MTLRegionMake2D(0,0,W,H) mipmapLevel:0 withBytes:b bytesPerRow:W];
        RNPointerHit *visual=buf.contents;
        *visual=(RNPointerHit){.visual=19,.timingOnly=20};
        id<MTLCommandBuffer> command=[queue commandBuffer];
        id<MTLComputeCommandEncoder> probes=[command computeCommandEncoder];
        assert(RNProbeChange(probes,pipeline,after,before,track,3,buf));
        [probes endEncoding];
        [command commit]; [command waitUntilCompleted];
        assert(command.status==MTLCommandBufferStatusCompleted);
        assert(visual->visual==19 && visual->timingOnly==20);
        RNMotionScore *scores=(RNMotionScore *)(visual+1);
        unsigned winner=RNMovingPoint(scores,times,3);
        unsigned expected=test<3?0:test==3?1:RNPointerCapacity;
        if (winner!=expected) {
            fprintf(stderr,"Motion case %d got %u wanted %u. Scores %u/%u %u/%u %u/%u\n",test,winner,expected,
                scores[0].appeared,scores[0].disappeared,scores[1].appeared,scores[1].disappeared,scores[2].appeared,scores[2].disappeared);
            abort();
        }
    }
    puts("Motion Metal: paired changes, 3 shapes, older in-flight point, 8 negative controls and isolated mask OK");
}
