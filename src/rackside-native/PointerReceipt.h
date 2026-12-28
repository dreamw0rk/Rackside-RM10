// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#import "Native.h"

// One record for a candidate video frame. GPU completion and a valid
// presentedTime can arrive in either order. Match the decoded HDMI image,
// before any local movement. Only a presented decision may qualify
// a later frame. Neither a pixel buffer nor an event is held here.
@interface RNPointerReceipt : NSObject
- (instancetype)initWithView:(Screen *)view epoch:(uint64_t)epoch frame:(uint64_t)arrival
                       batch:(const RNPointerBatch *)batch count:(unsigned)count;
- (void)detected:(uint32_t)hit;
- (void)detected:(uint32_t)hit changes:(const RNMotionScore *)scores plan:(RNPointerPlan)plan;
- (void)displayed:(uint64_t)when;
@end
@implementation RNPointerReceipt {
    __weak Screen *_view;
    uint64_t _epoch;
    uint64_t _times[RNPointerCapacity];
    unsigned _count;
    RNPointerTrip _trip;
    RNArrowLocation _location;
    RNPointerKind _kind;
    BOOL _measuring,_observing,_moved,_detected;
}
- (instancetype)initWithView:(Screen *)view epoch:(uint64_t)epoch frame:(uint64_t)arrival
                       batch:(const RNPointerBatch *)batch count:(unsigned)count {
    if (!batch || (!batch->enabled && !batch->cover) || !count || count>RNPointerCapacity) return nil;
    if ((self=[super init])) {
        _view=view;
        _epoch=epoch;
        _count=count;
        _measuring=batch->enabled;
        _observing=batch->cover;
        _trip.received=arrival;
        memcpy(_times,batch->sent,count*sizeof(*_times));
    }
    return self;
}
- (void)deliverIfReady {
    if (!_detected || !_trip.shown || _trip.shown<_trip.received) return;
    Screen *view=_view;
    _view=nil;
    if (_observing) [view cursorProbe:_location kind:_kind local:_moved tracking:_measuring
                                epoch:_epoch arrival:_trip.received];
    if (_trip.sent) [view recordTrip:_trip epoch:_epoch];
}
- (void)detected:(uint32_t)hit {
    [self detected:hit changes:NULL plan:(RNPointerPlan){0}];
}
- (void)detected:(uint32_t)hit changes:(const RNMotionScore *)scores plan:(RNPointerPlan)plan {
    @synchronized(self) {
        if (_detected) return;
        _detected=YES;
        _location=plan.sample;
        _kind=(RNPointerKind)plan.kind;
        _moved=plan.move!=0;
        if (_measuring) {
            unsigned point=hit/RNPointerVariants;
            bool byChange=point>=_count || !_times[point];
            if (byChange) point=RNMovingPoint(scores,_times,_count);
            if (point<_count) {
                _trip.sent=_times[point];
                _trip.fromChange=byChange;
            }
        }
        [self deliverIfReady];
    }
}
- (void)displayed:(uint64_t)when {
    @synchronized(self) {
        if (_trip.shown || !when) return;
        _trip.shown=when;
        [self deliverIfReady];
    }
}
@end
