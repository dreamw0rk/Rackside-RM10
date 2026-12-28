// SPDX-License-Identifier: GPL-3.0-or-later
// Reproducible grayscale glyph coverage, without a window or a display.
#import <Foundation/Foundation.h>
#import <CoreText/CoreText.h>
#import <CoreGraphics/CoreGraphics.h>
#include <assert.h>

enum { Width=512, LineHeight=32, Lines=6 };
int main(void) {
    @autoreleasepool {
        uint8_t ink[Width*LineHeight*Lines]={0};
        CGColorSpaceRef gray=CGColorSpaceCreateDeviceGray();
        CGContextRef ctx=CGBitmapContextCreate(ink,Width,LineHeight*Lines,8,Width,gray,(CGBitmapInfo)kCGImageAlphaNone);
        assert(ctx);
        CGContextSetGrayFillColor(ctx,1,1);
        CGContextSetShouldAntialias(ctx,true);
        CGContextSetShouldSmoothFonts(ctx,false);
        NSArray *names=@[@"Menlo-Regular",@"Helvetica",@"Menlo-Bold",@"TimesNewRomanPSMT",@"Helvetica-Bold",@"Menlo-Regular"];
        const int sizes[Lines]={9,11,12,14,16,20};
        for (int i=0;i<Lines;i++) {
            CTFontRef font=CTFontCreateWithName((__bridge CFStringRef)names[i],sizes[i],NULL);
            assert(font);
            NSDictionary *attrs=@{(__bridge id)kCTFontAttributeName:(__bridge id)font,
                                  (__bridge id)kCTForegroundColorFromContextAttributeName:@YES};
            NSString *sample=i%2 ? @"Таблица 0123 → 78,41 %   /   Черновик" :
                @"git diff  src/main.c   AaБб  [A:F]  0x3f";
            NSAttributedString *s=[[NSAttributedString alloc] initWithString:sample attributes:attrs];
            CTLineRef line=CTLineCreateWithAttributedString((__bridge CFAttributedStringRef)s);
            CGContextSetTextPosition(ctx,11+i%2,(Lines-1-i)*LineHeight+10);
            CTLineDraw(line,ctx);
            CFRelease(line);
            CFRelease(font);
        }
        CGContextRelease(ctx);
        CGColorSpaceRelease(gray);
        assert(fwrite(ink,1,sizeof ink,stdout)==sizeof ink);
    }
}
