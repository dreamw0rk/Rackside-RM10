// SPDX-License-Identifier: GPL-3.0-or-later
// Compare the shipped 0.39 kernels in their original, serial dispatch
// order to the grouped path. All data is synthetic. No screen or input.
typedef struct {
    RNPointerHit hit;
    RNMotionScore scores[RNPointerCapacity];
    uint32_t winner,first,last;
    RNArrowContour contour;
    RNPointerPlan plan;
} ProbeResult;

static void probeResult(ProbeResult *out,id<MTLBuffer> hit,unsigned count,RNPointerProbes jobs) {
    memset(out,0,sizeof(*out));
    out->hit=*(const RNPointerHit *)hit.contents;
    if (jobs.compared) memcpy(out->scores,(const RNPointerHit *)hit.contents+1,count*sizeof(RNMotionScore));
    if (jobs.flex) {
        const RNArrowResult *a=RNArrowOutput(hit);
        out->winner=a->winner;out->first=a->minOrigin;out->last=a->maxOrigin;
        if (a->winner!=UINT32_MAX) out->contour=a->candidates[a->winner&31];
    }
    out->plan=*RNPlan(hit);
}

enum { Patterns=10, Adversarial=RNPointerCapacity*3*5*Patterns };
// Aim the shape at the last position to exercise short final SIMD groups.
// Include edge pixels, ties, tinted surfaces and high-contrast distractions.
static unsigned challenge(int f,RNPoint *points,RNPointerBatch *batch) {
    const int count=1+f%RNPointerCapacity;
    const int kind=f/RNPointerCapacity%3;
    const int scale=4+f/RNPointerCapacity/3%5;
    const int scene=f/RNPointerCapacity/3/5;
    const int w=((kind==0?12:kind==1?7:15)*scale+3)/4;
    const int h=((kind==0?19:15)*scale+3)/4;
    int x=136,y=73;
    if (scene==2) {x=3;y=3;}
    if (scene==3) {x=W-w-3;y=H-h-3;}
    RNPoint tip={x+(kind?w/2:0),y+(kind?h/2:0)};
    RNPoint dest={tip.x+(scene==3?-65:65),tip.y};
    int background=scene==1?235:128;
    memset(yData,background,sizeof yData);memset(uvData,128,sizeof uvData);
    uint8_t normal[H][W];
    memset(normal,128,sizeof normal);
    sweepArrow(normal,(RNPoint){0,0},false);
    for (int j=0;j<h;j++) for (int i=0;i<w;i++) {
        int r=(4*j+2)/scale,c=(4*i+2)/scale;
        if (r>=(kind?15:19) || c>=(kind==0?12:kind==1?7:15)) continue;
        if (!kind) {
            if (normal[r][c]!=128) yData[y+j][x+i]=normal[r][c];
        } else if ((kind==1 && (c==3 || r==0 || r==14)) || (kind==2 && (c==7 || r==7)))
            yData[y+j][x+i]=16;
    }
    for (int i=0;i<count;i++) points[i]=(RNPoint){39+i*2,128-i};
    points[0]=dest;
    points[count-1]=tip;
    if (scene==4) yData[y+1][x+w-1]=142;
    if (scene==5) memset(uvData,186,sizeof uvData);
    if (scene==6) {
        for (int r=0;r<h;r++) memcpy(&yData[y+r][x+65],&yData[y+r][x],w);
    }
    if (scene==7) {
        points[count-1].x+=2;
        points[count-1].y-=2;
    }
    if (scene>=8) {
        for(int j=0;j<H;j++)for(int i=0;i<W;i++)
            yData[j][i]=scene==8 ? (uint8_t)((i*83+j*137+count)%216+16) :
                (((i/3+j/17)&1)?235:16);
    }
    *batch=(RNPointerBatch){.enabled=scene!=1,.cover=true,.fast=scene!=7,
        .priorKind=(RNPointerKind)(kind+1),.signature=(unsigned)(w|(h<<8))};
    return count;
}

static int orderTime(const void *a,const void *b) {
    double x=*(const double *)a,y=*(const double *)b;
    return (x>y)-(x<y);
}
static int compareKernels(const char *reference,const char *candidate) {
    id<MTLDevice> gpu=MTLCreateSystemDefaultDevice();
    id<MTLCommandQueue> queue=[gpu newCommandQueue];
    id<MTLComputePipelineState> strict[2],fit[2],resolve[2],changes[2];
    id<MTLRenderPipelineState> base[2],ink[2];
    id<MTLBuffer> hit[2];
    id<MTLTexture> target[2];
    for(int j=0;j<2;j++) {
        NSURL *url=[NSURL fileURLWithPath:@(j?candidate:reference)];
        id<MTLLibrary> lib=[gpu newLibraryWithURL:url error:NULL];
        assert(lib);
        strict[j]=kernel(gpu,lib,@"pointerProbe");
        fit[j]=kernel(gpu,lib,@"findLocalArrow");
        resolve[j]=kernel(gpu,lib,@"planPointer");
        changes[j]=kernel(gpu,lib,@"pointerChanges");
        base[j]=render(gpu,lib,@"plane",@"text420");
        ink[j]=render(gpu,lib,@"singlePointerQuad",@"singlePointerColor");
        hit[j]=[gpu newBufferWithLength:RNHitBufferSize options:MTLResourceStorageModeShared];
        target[j]=texture(gpu,MTLPixelFormatBGRA8Unorm,1,MTLTextureUsageRenderTarget);
        assert(hit[j] && target[j] && changes[j] && resolve[j] && fit[j] && strict[j] && ink[j] && base[j]);
    }
    id<MTLTexture> y=texture(gpu,MTLPixelFormatR8Unorm,1,MTLTextureUsageShaderRead);
    id<MTLTexture> prev=texture(gpu,MTLPixelFormatR8Unorm,1,MTLTextureUsageShaderRead);
    id<MTLTexture> uv=texture(gpu,MTLPixelFormatRG8Unorm,2,MTLTextureUsageShaderRead);
    static uint8_t oldData[H][W];
    static double times[2][Sweeps];
    RNArrowHistory history={0};
    unsigned moved[2]={0},strictHits=0;
    for (int f=0;f<Sweeps+Adversarial;f++) @autoreleasepool {
        if (!(f%Steps)) history=(RNArrowHistory){0};
        uint64_t now=1000000ull+8333ull*f;
        RNPoint points[RNPointerCapacity]={0};
        RNPointerBatch batch={.cover=true,.fast=true,.enabled=true,.priorKind=history.kind,
            .reference=history.sample,.signature=RNArrowSignature(&history,now)};
        unsigned count=Trail;
        if (f<Sweeps) {
            sweepFrame(f,points);
            assert(fread(yData,1,sizeof yData,stdin)==sizeof yData);
            assert(fread(uvData,1,sizeof uvData,stdin)==sizeof uvData);
        } else count=challenge(f-Sweeps,points,&batch);
        [y replaceRegion:MTLRegionMake2D(0,0,W,H) mipmapLevel:0 withBytes:yData bytesPerRow:W];
        [prev replaceRegion:MTLRegionMake2D(0,0,W,H) mipmapLevel:0 withBytes:oldData bytesPerRow:W];
        [uv replaceRegion:MTLRegionMake2D(0,0,W/2,H/2) mipmapLevel:0 withBytes:uvData bytesPerRow:W];
        memcpy(oldData,yData,sizeof oldData);
        ProbeResult result[2];
        for (int slot=0;slot<2;slot++) {
            unsigned j=slot^(f%2);
            id<MTLCommandBuffer> cmd=[queue commandBuffer];
            RNPointerProbes jobs={0};
            if (j) {
                jobs=RNProbeFrame(cmd,strict[j],fit[j],changes[j],y,uv,prev,points,count,hit[j],&batch);
            } else {
                id<MTLComputeCommandEncoder> e=[cmd computeCommandEncoder];
                RNProbePointer(e,strict[j],y,uv,points,count,hit[j],batch.enabled);
                [e endEncoding];
                jobs.started=YES;
                if (batch.fast) {
                    e=[cmd computeCommandEncoder];
                    jobs.flex=RNProbeLocalArrow(e,fit[j],y,uv,points,count,hit[j],&batch);
                    [e endEncoding];
                }
                if (batch.enabled) {
                    e=[cmd computeCommandEncoder];
                    jobs.compared=RNProbeChange(e,changes[j],y,prev,points,count,hit[j]);
                    [e endEncoding];
                }
            }
            assert(jobs.started && jobs.flex==batch.fast && jobs.compared==batch.enabled);
            assert(RNPlanPointer(cmd,resolve[j],y,uv,points,count,hit[j],&batch,jobs.flex));
            MTLRenderPassDescriptor *pass=[MTLRenderPassDescriptor renderPassDescriptor];
            pass.colorAttachments[0].texture=target[j];
            pass.colorAttachments[0].loadAction=MTLLoadActionDontCare;
            pass.colorAttachments[0].storeAction=MTLStoreActionStore;
            id<MTLRenderCommandEncoder> enc=[cmd renderCommandEncoderWithDescriptor:pass];
            unsigned options=1024|50;
            [enc setRenderPipelineState:base[j]];
            [enc setFragmentBytes:&options length:sizeof(options) atIndex:1];
            [enc setFragmentTexture:y atIndex:0];[enc setFragmentTexture:uv atIndex:1];
            [enc drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
            RNDrawPointer(enc,ink[j],y,uv,hit[j],YES);
            [enc endEncoding];[cmd commit];[cmd waitUntilCompleted];
            assert(cmd.status==MTLCommandBufferStatusCompleted);
            if (f<Sweeps) times[j][f]=(cmd.GPUEndTime-cmd.GPUStartTime)*1e6;
            [target[j] getBytes:pixels[j] bytesPerRow:W*4 fromRegion:MTLRegionMake2D(0,0,W,H) mipmapLevel:0];
            probeResult(&result[j],hit[j],count,jobs);
            if (f<Sweeps && result[j].plan.move) moved[j]++;
        }
        if (memcmp(result,result+1,sizeof(ProbeResult)) || memcmp(pixels[0],pixels[1],sizeof pixels[0])) {
            fprintf(stderr,"Mismatch frame %d, candidates %u, strict %u/%u, plan %u/%u, pixel diff %d\n",
                f,count,result[0].hit.visual,result[1].hit.visual,result[0].plan.move,result[1].plan.move,
                memcmp(pixels[0],pixels[1],sizeof pixels[0]));
            return 3;
        }
        RNPointerPlan p=result[0].plan;
        RNObservePointer(&history,p.sample,(RNPointerKind)p.kind,now);
        if (f>=Sweeps && result[0].hit.visual!=UINT32_MAX) strictHits++;
    }
    assert(getc(stdin)==EOF && moved[0]==moved[1] && moved[0]>1500 && strictHits>1000);
    printf("identical=%d encoded=%d stress=%d strict_hits=%u transfers=%u/%u\n",
        Sweeps+Adversarial,Sweeps,Adversarial,strictHits,moved[0],moved[1]);
    for (int j=0;j<2;j++) {
        printf("%s GPU median/p95 us",j?"current":"reference");
        for (int k=0;k<2;k++) {
            int n=Sweeps/2-32;
            double *t=times[j]+k*Sweeps/2+32;
            qsort(t,n,sizeof(double),orderTime);
            printf("  %.1f/%.1f",t[n/2],t[n*95/100]);
        }
        puts("");
    }
    return 0;
}
