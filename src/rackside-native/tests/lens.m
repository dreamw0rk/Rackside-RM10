// SPDX-License-Identifier: GPL-3.0-or-later
// GPU test only. No Mac screen access, input or KVM session.
#import <Cocoa/Cocoa.h>
#import "Loupe.h"
#include <assert.h>
static const int W=960,H=600;
static uint8_t luma[600][960],chroma[300][960];
static uint32_t pixels[600][960],plain[600][960];

static void sampleSheet(void) {
    NSBitmapImageRep *bitmap=[[NSBitmapImageRep alloc] initWithBitmapDataPlanes:NULL pixelsWide:W pixelsHigh:H
        bitsPerSample:8 samplesPerPixel:4 hasAlpha:YES isPlanar:NO colorSpaceName:NSDeviceRGBColorSpace
        bytesPerRow:0 bitsPerPixel:0];
    [NSGraphicsContext saveGraphicsState];
    NSGraphicsContext.currentContext=[NSGraphicsContext graphicsContextWithBitmapImageRep:bitmap];
    [NSColor.whiteColor setFill]; NSRectFill(NSMakeRect(0,0,W,H));
    void (^line)(NSString *,int,int,float,BOOL)=^(NSString *text,int x,int y,float size,BOOL bold) {
        [text drawAtPoint:NSMakePoint(x,H-y-size) withAttributes:@{NSFontAttributeName:
            [NSFont systemFontOfSize:size weight:bold ? NSFontWeightSemibold : NSFontWeightRegular],
            NSForegroundColorAttributeName:[NSColor colorWithWhite:.10 alpha:1]}];
    };
    line(@"Prizma    /    Тестовый кадр",42,28,20,YES);
    line(@"Проверка увеличения текста",42,76,28,YES);
    line(@"Данные для проверки отрисовки на Mac",43,116,15,NO);
    NSArray *rows=@[@"Подключение к дисплею",@"Входной видеосигнал",@"Проверка координат",@"Разрешение HDMI",
        @"Показ на Mac",@"Чтение мелкого текста",@"Сочетания клавиш",@"Копирование текста",@"Звук сеанса"];
    for (NSInteger i=0;i<9;i++) {
        int y=166+43*(int)i;
        [[NSColor colorWithWhite:i%2 ? 1 : .94 alpha:1] setFill]; NSRectFill(NSMakeRect(35,H-y-40,890,40));
        line([NSString stringWithFormat:@"%02ld",(long)i+1],52,y+12,13,NO);
        line(rows[i],96,y+12,14,YES);
        line(@[@"Активно",@"59,94 Гц",@"В центре",@"2304 × 1440",@"60 FPS",@"Проверка 2×",@"EN / RU",@"По выделению",@"Стерео"][i],406,y+12,14,NO);
        line(@"Демонстрация",758,y+12,13,NO);
    }
    [NSGraphicsContext restoreGraphicsState];
    for(int y=0;y<H;y++) for(int x=0;x<W;x++)
        luma[y][x]=16+(bitmap.bitmapData[y*bitmap.bytesPerRow+4*x+1]*219)/255;
    unsigned dark=0;
    for (int i=0;i<W*H;i++) dark+=((uint8_t *)luma)[i]<100;
    printf("Synthetic sheet: %u dark pixels\n",dark);
    assert(dark>3000);
}
static id<MTLTexture> image(id<MTLDevice> gpu,MTLPixelFormat format,int divisor) {
    MTLTextureDescriptor *desc=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:format width:W/divisor height:H/divisor mipmapped:NO];
    desc.storageMode=MTLStorageModeShared;
    desc.usage=format==MTLPixelFormatBGRA8Unorm ? MTLTextureUsageRenderTarget : MTLTextureUsageShaderRead;
    return [gpu newTextureWithDescriptor:desc];
}
int main(void) {
  @autoreleasepool {
    [NSApplication sharedApplication];
    [NSApp setActivationPolicy:NSApplicationActivationPolicyAccessory];
    id<MTLDevice> gpu=MTLCreateSystemDefaultDevice();
    id<MTLCommandQueue> queue=[gpu newCommandQueue];
    NSError *error=nil;
    NSString *src=[NSString stringWithContentsOfFile:@"Video.metal" encoding:NSUTF8StringEncoding error:&error];
    id<MTLLibrary> lib=[gpu newLibraryWithSource:src options:nil error:&error];
    assert(lib && !error);
    MTLRenderPipelineDescriptor *d=[MTLRenderPipelineDescriptor new];
    d.colorAttachments[0].pixelFormat=MTLPixelFormatBGRA8Unorm;
    d.vertexFunction=[lib newFunctionWithName:@"plane"];
    d.fragmentFunction=[lib newFunctionWithName:@"convert709"];
    id<MTLRenderPipelineState> base=[gpu newRenderPipelineStateWithDescriptor:d error:&error];
    d.vertexFunction=[lib newFunctionWithName:@"lensQuad"];
    d.fragmentFunction=[lib newFunctionWithName:@"lensColor"];
    id<MTLRenderPipelineState> lens=[gpu newRenderPipelineStateWithDescriptor:d error:&error];
    assert(lens && base && !error);
    assert(!PZLensPosition(CGPointMake(-.1,.3),CGSizeMake(W,H)) && !PZLensPosition(CGPointZero,CGSizeZero));
    for(int i=0;i<=20;i++) for(int j=0;j<=20;j++) {
        CGPoint p=CGPointMake(i/20.,j/20.);
        PZLens z=PZLensAt(PZLensPosition(p,CGSizeMake(W,H)));
        assert(z.rect.x>=0 && z.rect.y>=0 && z.rect.x+z.rect.z<=1 && z.rect.y+z.rect.w<=1);
        assert(z.sample.x>=0 && z.sample.y>=0 && z.sample.x+z.sample.z<=1 && z.sample.y+z.sample.w<=1);
        assert(fabs(z.rect.z/z.sample.z-2)<.0001 && fabs(z.rect.w/z.sample.w-2)<.0001);
        assert(p.y<=z.rect.y || p.y>=z.rect.y+z.rect.w);
    }
    id<MTLTexture> y=image(gpu,MTLPixelFormatR8Unorm,1),uv=image(gpu,MTLPixelFormatRG8Unorm,2);
    id<MTLTexture> out=image(gpu,MTLPixelFormatBGRA8Unorm,1);
    for(int row=0;row<H;row++) for(int col=0;col<W;col++) luma[row][col]=((col/8)%2) ? 230 : 20;
    memset(chroma,128,sizeof(chroma));
    [uv replaceRegion:MTLRegionMake2D(0,0,W/2,H/2) mipmapLevel:0 withBytes:chroma bytesPerRow:W];
    for (int mode=0;mode<4;mode++) {
        if (mode==3) sampleSheet();
        [y replaceRegion:MTLRegionMake2D(0,0,W,H) mipmapLevel:0 withBytes:luma bytesPerRow:W];
        id<MTLCommandBuffer> buf=[queue commandBuffer];
        MTLRenderPassDescriptor *pass=[MTLRenderPassDescriptor renderPassDescriptor];
        pass.colorAttachments[0].texture=out;
        pass.colorAttachments[0].loadAction=MTLLoadActionDontCare;
        pass.colorAttachments[0].storeAction=MTLStoreActionStore;
        id<MTLRenderCommandEncoder> enc=[buf renderCommandEncoderWithDescriptor:pass];
        [enc setRenderPipelineState:base];
        [enc setFragmentTexture:y atIndex:0];
        [enc setFragmentTexture:uv atIndex:1];
        [enc drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
        CGPoint p=mode==3 ? CGPointMake(449./W,313./H) : CGPointMake(.5,.65);
        uint64_t packed=PZLensPosition(p,CGSizeMake(W,H));
        if (mode==2) {
            [enc endEncoding];
            pass.colorAttachments[0].loadAction=MTLLoadActionLoad;
            enc=[buf renderCommandEncoderWithDescriptor:pass];
        }
        if (mode) PZDrawLoupe(enc,lens,y,uv,packed);
        [enc endEncoding]; [buf commit]; [buf waitUntilCompleted];
        assert(buf.status==MTLCommandBufferStatusCompleted);
        [out getBytes:pixels bytesPerRow:W*4 fromRegion:MTLRegionMake2D(0,0,W,H) mipmapLevel:0];
        if (!mode) memcpy(plain,pixels,sizeof(plain));
        else if (mode<3) {
            int row=round((PZLensAt(packed).rect.y+.135)*H);
            assert(!memcmp(pixels[12],plain[12],W*4));
            int toggles=0;
            for(int i=351;i<607;i++) toggles+=((pixels[row][i]&255)>128)!=((pixels[row][i+1]&255)>128);
            assert(toggles==16);
        }
    }
    NSBitmapImageRep *png=[[NSBitmapImageRep alloc] initWithBitmapDataPlanes:NULL pixelsWide:W pixelsHigh:H
        bitsPerSample:8 samplesPerPixel:4 hasAlpha:YES isPlanar:NO colorSpaceName:NSDeviceRGBColorSpace
        bitmapFormat:0 bytesPerRow:W*4 bitsPerPixel:32];
    for (int i=0;i<W*H;i++) {
        uint8_t *dst=png.bitmapData+4*i;
        const uint8_t *src=(uint8_t *)pixels+4*i;
        dst[0]=src[2]; dst[1]=src[1]; dst[2]=src[0]; dst[3]=255;
    }
    NSString *path=[NSProcessInfo.processInfo.environment[@"OUT"] stringByAppendingPathComponent:@"lens.png"];
    assert([[png representationUsingType:NSBitmapImageFileTypePNG properties:@{}] writeToFile:path atomically:YES]);
    puts("Metal: 2x stripe spacing, original pixels outside lens, single and second render pass, 441 cursor positions OK");
  }
  return 0;
}
