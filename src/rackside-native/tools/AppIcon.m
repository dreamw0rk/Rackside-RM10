// SPDX-License-Identifier: GPL-3.0-or-later
// Render the app's prism mark at each native iconset scale.
#import <Cocoa/Cocoa.h>
static NSColor *rgb(unsigned x) {
    return [NSColor colorWithSRGBRed:((x>>16)&255)/255.0 green:((x>>8)&255)/255.0 blue:(x&255)/255.0 alpha:1];
}
static NSBezierPath *roundBox(NSRect r, CGFloat radius) {
    return [NSBezierPath bezierPathWithRoundedRect:r xRadius:radius yRadius:radius];
}
static NSBezierPath *triangle(NSPoint top,NSPoint left,NSPoint right) {
    NSBezierPath *p=[NSBezierPath bezierPath];
    [p moveToPoint:top]; [p lineToPoint:left]; [p lineToPoint:right]; [p closePath];
    return p;
}
static void beam(NSPoint from,NSPoint to,CGFloat width,unsigned color) {
    NSBezierPath *p=[NSBezierPath bezierPath];
    [p moveToPoint:from]; [p lineToPoint:to];
    p.lineWidth=width; p.lineCapStyle=NSLineCapStyleRound;
    [rgb(color) setStroke]; [p stroke];
}
static void draw(int size) {
    NSBezierPath *tile=roundBox(NSMakeRect(100,100,824,824),184);
    [[[NSGradient alloc] initWithColors:@[rgb(0x090E29),rgb(0x212059),rgb(0x474CC2)]]
        drawInBezierPath:tile angle:72];
    [[NSColor colorWithWhite:1 alpha:.3] setStroke];
    tile.lineWidth=6; [tile stroke];
    NSPoint a=NSMakePoint(470,766), b=NSMakePoint(222,304), c=NSMakePoint(718,304);
    NSBezierPath *glass=triangle(a,b,c);
    [[[NSGradient alloc] initWithColors:@[rgb(0x3EBBFF),rgb(0x7E7CFA),rgb(0xDECDFF)]]
        drawInBezierPath:glass angle:72];
    NSPoint center=NSMakePoint(470,457);
    [rgb(0x444CC8) setFill]; [triangle(center,b,c) fill];
    [rgb(0x9EEBFF) setFill]; [triangle(center,a,b) fill];
    CGFloat w=size<64?51:33;
    glass.lineWidth=w; glass.lineJoinStyle=NSLineJoinStyleRound;
    [rgb(0xF7FCFF) setStroke]; [glass stroke];
    beam(NSMakePoint(178,521),NSMakePoint(590,521),w,0xF7FCFF);
    beam(NSMakePoint(580,561),NSMakePoint(801,652),w+9,0xFF928A);
    beam(NSMakePoint(598,521),NSMakePoint(826,521),w+9,0xFFEBA6);
    beam(NSMakePoint(630,474),NSMakePoint(802,395),w+9,0x51FFED);
}
int main(int argc,char **argv) {
    if (argc!=2) return 1;
    @autoreleasepool {
        for (NSNumber *n in @[@16,@32,@128,@256,@512]) for (int scale=1;scale<=2;scale++) {
            int size=n.intValue*scale;
            NSBitmapImageRep *bitmap=[[NSBitmapImageRep alloc] initWithBitmapDataPlanes:nil pixelsWide:size pixelsHigh:size
                bitsPerSample:8 samplesPerPixel:4 hasAlpha:YES isPlanar:NO colorSpaceName:NSDeviceRGBColorSpace bytesPerRow:0 bitsPerPixel:0];
            [NSGraphicsContext saveGraphicsState];
            NSGraphicsContext.currentContext=[NSGraphicsContext graphicsContextWithBitmapImageRep:bitmap];
            NSAffineTransform *transform=[NSAffineTransform transform];
            [transform scaleBy:size/1024.0]; [transform concat];
            draw(size);
            [NSGraphicsContext restoreGraphicsState];
            NSString *name=[NSString stringWithFormat:@"icon_%@x%@%@.png",n,n,scale==2 ? @"@2x":@""];
            if (![[bitmap representationUsingType:NSBitmapImageFileTypePNG properties:@{}]
                writeToFile:[@(argv[1]) stringByAppendingPathComponent:name] atomically:YES]) return 2;
        }
    }
}
