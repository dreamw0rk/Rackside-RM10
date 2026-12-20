// SPDX-License-Identifier: GPL-3.0-or-later
// Fit the shared, unmasked iOS artwork to the inset macOS icon grid.
#import <Cocoa/Cocoa.h>

int main(int argc,char **argv) {
    if (argc!=3) return 1;
    @autoreleasepool {
        NSImage *art=[[NSImage alloc] initWithContentsOfFile:@(argv[2])];
        if (!art.isValid || art.size.width!=art.size.height) return 1;
        for (NSNumber *n in @[@16,@32,@128,@256,@512]) for (int scale=1;scale<=2;scale++) {
            int size=n.intValue*scale;
            NSBitmapImageRep *bitmap=[[NSBitmapImageRep alloc] initWithBitmapDataPlanes:nil pixelsWide:size pixelsHigh:size
                bitsPerSample:8 samplesPerPixel:4 hasAlpha:YES isPlanar:NO colorSpaceName:NSDeviceRGBColorSpace bytesPerRow:0 bitsPerPixel:0];
            [NSGraphicsContext saveGraphicsState];
            NSGraphicsContext.currentContext=[NSGraphicsContext graphicsContextWithBitmapImageRep:bitmap];
            NSGraphicsContext.currentContext.imageInterpolation=NSImageInterpolationHigh;
            CGFloat unit=size/1024.0;
            NSRect rect=NSMakeRect(100*unit,100*unit,824*unit,824*unit);
            NSBezierPath *tile=[NSBezierPath bezierPathWithRoundedRect:rect xRadius:184*unit yRadius:184*unit];
            [tile addClip];
            [art drawInRect:rect fromRect:NSZeroRect operation:NSCompositingOperationSourceOver fraction:1];
            [NSGraphicsContext restoreGraphicsState];
            NSString *name=[NSString stringWithFormat:@"icon_%@x%@%@.png",n,n,scale==2 ? @"@2x":@""];
            if (![[bitmap representationUsingType:NSBitmapImageFileTypePNG properties:@{}]
                writeToFile:[@(argv[1]) stringByAppendingPathComponent:name] atomically:YES]) return 2;
        }
    }
}
