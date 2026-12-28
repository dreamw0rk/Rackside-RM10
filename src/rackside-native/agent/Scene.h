// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#import <CoreVideo/CoreVideo.h>
#import <Foundation/Foundation.h>

// A sparse luma check guards the interval between seeing a frame and
// acting on it. It cannot identify Citrix, a user, or the focused control.
// A new crop is never sent to the helper as part of this verification.
enum { PZSampleStride=8 };
static inline NSData *PZSampleLuma(CVPixelBufferRef pic) {
    if (!pic || CVPixelBufferGetPixelFormatType(pic)!=kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange ||
        CVPixelBufferGetPlaneCount(pic)!=2) return nil;
    size_t width=CVPixelBufferGetWidthOfPlane(pic,0),height=CVPixelBufferGetHeightOfPlane(pic,0);
    if (!width || !height || width>8192 || height>8192 ||
        CVPixelBufferLockBaseAddress(pic,kCVPixelBufferLock_ReadOnly)) return nil;
    size_t stride=CVPixelBufferGetBytesPerRowOfPlane(pic,0);
    const uint8_t *y=CVPixelBufferGetBaseAddressOfPlane(pic,0);
    NSMutableData *samples=nil;
    if (y && stride>=width) {
        size_t cols=(width+PZSampleStride-1)/PZSampleStride;
        samples=[NSMutableData dataWithLength:cols*((height+PZSampleStride-1)/PZSampleStride)];
        uint8_t *dst=samples.mutableBytes;
        for (size_t row=0;row<height;row+=PZSampleStride) {
            const uint8_t *src=y+stride*row;
            for (size_t col=0;col<width;col+=PZSampleStride) *dst++=src[col];
        }
    }
    CVPixelBufferUnlockBaseAddress(pic,kCVPixelBufferLock_ReadOnly);
    return samples;
}
static inline BOOL PZSimilarRegion(const uint8_t *a,const uint8_t *b,int cols,int rows,int x,int y) {
    BOOL local=x>=0 && y>=0;
    int left=local?MAX(0,x/PZSampleStride-6):0;
    int top=local?MAX(0,y/PZSampleStride-4):0;
    int right=local?MIN(cols,x/PZSampleStride+7):cols;
    int bottom=local?MIN(rows,y/PZSampleStride+5):rows;
    int changed=0;
    for (int r=top;r<bottom;r++) for (int c=left;c<right;c++) {
        int offset=r*cols+c;
        if (abs((int)a[offset]-(int)b[offset])>24) changed++;
    }
    // Tolerate compression noise, a caret and a small cursor. Reject
    // substantial change around the target or across the display.
    return 5*changed<(right-left)*(bottom-top);
}
static inline BOOL PZSimilarScene(NSData *a,NSData *b,CGSize size,NSDictionary *args) {
    int cols=((int)size.width+PZSampleStride-1)/PZSampleStride;
    int rows=((int)size.height+PZSampleStride-1)/PZSampleStride;
    if (cols<=0 || rows<=0 || a.length!=(NSUInteger)cols*rows || b.length!=a.length) return NO;
    if (!PZSimilarRegion(a.bytes,b.bytes,cols,rows,-1,-1)) return NO;
    if (args[@"x"] && !PZSimilarRegion(a.bytes,b.bytes,cols,rows,[args[@"x"] intValue],[args[@"y"] intValue])) return NO;
    return !args[@"to_x"] || PZSimilarRegion(a.bytes,b.bytes,cols,rows,[args[@"to_x"] intValue],[args[@"to_y"] intValue]);
}

static inline NSDictionary *PZTextBox(CGRect box,CGSize size) {
    if (!isfinite(box.origin.x) || !isfinite(box.origin.y) ||
        !isfinite(box.size.width) || !isfinite(box.size.height) ||
        box.size.width<=0 || box.size.height<=0) return nil;
    box=CGRectIntersection(box,CGRectMake(0,0,1,1));
    if (CGRectIsEmpty(box)) return nil;
    // Vision is bottom-left. Bound the half-open result to the original
    // HDMI grid, including labels at the edge of a frame.
    int l=MAX(0,(int)floor(CGRectGetMinX(box)*size.width));
    int t=MAX(0,(int)floor((1-CGRectGetMaxY(box))*size.height));
    int r=MIN((int)size.width,(int)ceil(CGRectGetMaxX(box)*size.width));
    int b=MIN((int)size.height,(int)ceil((1-CGRectGetMinY(box))*size.height));
    if (r<=l || b<=t) return nil;
    return @{@"left":@(l),@"top":@(t),@"width":@(r-l),@"height":@(b-t),@"x":@((l+r)/2),@"y":@((t+b)/2)};
}
