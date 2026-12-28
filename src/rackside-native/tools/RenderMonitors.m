// SPDX-License-Identifier: GPL-3.0-or-later
// Generate UIKit assets directly from the native Mac artwork. No screen capture.
#import "../PrizmaStyle.h"

static void writeImage(NSString *file,NSSize size,NSInteger scale,NSAppearance *appearance,void (^draw)(void)) {
    NSBitmapImageRep *rep=[[NSBitmapImageRep alloc] initWithBitmapDataPlanes:NULL
        pixelsWide:size.width*scale pixelsHigh:size.height*scale bitsPerSample:8 samplesPerPixel:4 hasAlpha:YES
        isPlanar:NO colorSpaceName:NSCalibratedRGBColorSpace bytesPerRow:0 bitsPerPixel:0];
    rep.size=size;
    NSGraphicsContext *bitmap=[NSGraphicsContext graphicsContextWithBitmapImageRep:rep];
    [NSGraphicsContext saveGraphicsState];
    NSGraphicsContext.currentContext=[NSGraphicsContext graphicsContextWithCGContext:bitmap.CGContext flipped:YES];
    NSAffineTransform *flip=[NSAffineTransform transform];
    [flip translateXBy:0 yBy:size.height];[flip scaleXBy:1 yBy:-1];[flip concat];
    [appearance performAsCurrentDrawingAppearance:draw];
    [NSGraphicsContext restoreGraphicsState];
    NSData *data=[rep representationUsingType:NSBitmapImageFileTypePNG properties:@{}];
    assert([data writeToFile:file atomically:YES]);
}
int main(int argc,char **argv) {
    @autoreleasepool {
        if (argc!=3) return 2;
        [NSApplication sharedApplication];
        [NSApp setActivationPolicy:NSApplicationActivationPolicyProhibited];
        NSImage *icon=[[NSImage alloc] initWithContentsOfFile:@(argv[2])];
        assert(icon);
        for (int index=0;index<7;index++) {
            BOOL mini=index<3,mark=index==6;
            NSString *name=mark?@"PrizmaMark":[NSString stringWithFormat:@"Prizma%@%d",mini?@"Mini":@"Screen",index%3];
            NSString *directory=[@(argv[1]) stringByAppendingPathComponent:[name stringByAppendingString:@".imageset"]];
            assert([NSFileManager.defaultManager createDirectoryAtPath:directory withIntermediateDirectories:YES attributes:nil error:NULL]);
            NSSize size=mark?NSMakeSize(42,42):mini?NSMakeSize(52,42):NSMakeSize(300,172);
            NSMutableArray *images=[NSMutableArray array];
            for (int dark=0;dark<=(mark||mini?0:1);dark++) for (int scale=1;scale<=3;scale++) @autoreleasepool {
                NSString *file=[NSString stringWithFormat:@"%@%@-%dx.png",name,dark?@"Dark":@"",scale];
                NSMutableDictionary *entry=[@{@"idiom":@"universal",@"scale":[NSString stringWithFormat:@"%dx",scale],
                    @"filename":file} mutableCopy];
                if (dark) entry[@"appearances"]=@[@{@"appearance":@"luminosity",@"value":@"dark"}];
                [images addObject:entry];
                PZMonitorView *screen=[[PZMonitorView alloc] initWithFrame:NSMakeRect(0,0,size.width,size.height)];
                screen.style=index%3;screen.small=mini;
                screen.appearance=[NSAppearance appearanceNamed:dark?NSAppearanceNameDarkAqua:NSAppearanceNameAqua];
                writeImage([directory stringByAppendingPathComponent:file],size,scale,screen.appearance,^{
                    if (!mark) [screen drawRect:screen.bounds];
                    else [icon drawInRect:screen.bounds fromRect:NSZeroRect operation:NSCompositingOperationSourceOver fraction:1
                            respectFlipped:YES hints:@{NSImageHintInterpolation:@(NSImageInterpolationHigh)}];
                });
            }
            NSData *json=[NSJSONSerialization dataWithJSONObject:@{@"images":images,
                @"info":@{@"version":@1,@"author":@"xcode"}} options:NSJSONWritingPrettyPrinted|NSJSONWritingSortedKeys error:NULL];
            assert([json writeToFile:[directory stringByAppendingPathComponent:@"Contents.json"] atomically:YES]);
        }
        return 0;
    }
}
