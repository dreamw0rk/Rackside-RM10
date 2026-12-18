// SPDX-License-Identifier: GPL-3.0-or-later
#import "PairGesture.h"
#import <UIKit/UIGestureRecognizerSubclass.h>

// Resolve two-finger motion once, before sending anything to the remote PC.
// The same gesture handles scaling and translation around a moving centroid.
@implementation PRPairGesture {
    NSMutableSet<UITouch *> *_touches;
    CGFloat _span;
}
- (void)reset {
    [super reset];
    _touches=nil;
    _intent=PRPending;
    _factor=1;
    _wheel=0;
}
- (void)finish:(BOOL)cancel {
    if (self.state==UIGestureRecognizerStatePossible) self.state=UIGestureRecognizerStateFailed;
    else if (self.state==UIGestureRecognizerStateBegan || self.state==UIGestureRecognizerStateChanged)
        self.state=cancel?UIGestureRecognizerStateCancelled:UIGestureRecognizerStateEnded;
}
- (CGFloat)sample:(CGPoint *)mid {
    NSArray<UITouch *> *pair=_touches.allObjects;
    CGPoint a=[pair[0] locationInView:self.view],b=[pair[1] locationInView:self.view];
    *mid=CGPointMake((a.x+b.x)/2,(a.y+b.y)/2);
    return MAX(1,hypot(a.x-b.x,a.y-b.y));
}
- (void)touchesBegan:(NSSet<UITouch *> *)touches withEvent:(UIEvent *)event {
    if (!_touches) _touches=[NSMutableSet set];
    [_touches unionSet:touches];
    if (_touches.count>2) { [self finish:YES]; return; }
    if (_touches.count==2) {
        _span=[self sample:&_anchor];
        _centre=_anchor;
    }
}
- (void)touchesMoved:(NSSet<UITouch *> *)touches withEvent:(UIEvent *)event {
    if (_touches.count!=2) return;
    CGPoint point;
    CGFloat span=[self sample:&point];
    CGPoint d=CGPointMake(point.x-_anchor.x,point.y-_anchor.y);
    BOOL first=_intent==PRPending;
    if (first) _intent=PRClassify(_span,span,d,_magnified);
    if (_intent==PRPending) return;
    _wheel=point.y-_centre.y;
    _centre=point;
    _factor=_intent==PRZoom?span/_span:1;
    self.state=first?UIGestureRecognizerStateBegan:UIGestureRecognizerStateChanged;
}
- (void)touchesEnded:(NSSet<UITouch *> *)touches withEvent:(UIEvent *)event { [self finish:NO]; }
- (void)touchesCancelled:(NSSet<UITouch *> *)touches withEvent:(UIEvent *)event { [self finish:YES]; }
@end
