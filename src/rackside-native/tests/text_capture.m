// SPDX-License-Identifier: GPL-3.0-or-later
// Compiled against a copy with a private named pasteboard, never the user's.
#import <Cocoa/Cocoa.h>
static NSPasteboard *fixture;
#import "TestCapture.inc"

static BOOL waitFor(BOOL (^test)(void)) {
    NSDate *until=[NSDate dateWithTimeIntervalSinceNow:45];
    while (!test() && until.timeIntervalSinceNow>0)
        [NSRunLoop.currentRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:.025]];
    return test();
}
static void snapshot(NSView *view,NSString *name) {
    [view layoutSubtreeIfNeeded];
    NSBitmapImageRep *image=[view bitmapImageRepForCachingDisplayInRect:view.bounds];
    [view cacheDisplayInRect:view.bounds toBitmapImageRep:image];
    assert([[image representationUsingType:NSBitmapImageFileTypePNG properties:@{}] writeToFile:name atomically:YES]);
}
static CVPixelBufferRef synthetic(void) {
    NSBitmapImageRep *rep=[[NSBitmapImageRep alloc] initWithBitmapDataPlanes:NULL pixelsWide:1600 pixelsHigh:1000
        bitsPerSample:8 samplesPerPixel:4 hasAlpha:YES isPlanar:NO colorSpaceName:NSDeviceRGBColorSpace bytesPerRow:0 bitsPerPixel:0];
    [NSGraphicsContext saveGraphicsState];
    NSGraphicsContext.currentContext=[NSGraphicsContext graphicsContextWithBitmapImageRep:rep];
    [[NSColor colorWithWhite:.93 alpha:1] setFill]; NSRectFill(NSMakeRect(0,0,1600,1000));
    [NSColor.whiteColor setFill];
    NSRectFill(NSMakeRect(140,520,1320,310));
    NSDictionary *a=@{NSFontAttributeName:[NSFont systemFontOfSize:48 weight:NSFontWeightMedium],
                      NSForegroundColorAttributeName:NSColor.blackColor};
    [@"Prizma Display 2026" drawAtPoint:NSMakePoint(210,710) withAttributes:a];
    [@"Проверка текста" drawAtPoint:NSMakePoint(210,600) withAttributes:a];
    [@"Outside selection" drawAtPoint:NSMakePoint(210,220) withAttributes:a];
    [NSGraphicsContext restoreGraphicsState];
    CVPixelBufferRef frame=NULL;
    assert(!CVPixelBufferCreate(NULL,1600,1000,kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange,
        (__bridge CFDictionaryRef)@{(id)kCVPixelBufferIOSurfacePropertiesKey:@{}},&frame));
    CIContext *context=[CIContext contextWithOptions:nil];
    [context render:[CIImage imageWithCGImage:rep.CGImage] toCVPixelBuffer:frame];
    return frame;
}
// Simulate a very slow Vision call, including a result that arrives after
// cancellation. The UI must remain responsive and ignore the late text.
static dispatch_semaphore_t slow,returned;
@interface SlowResult : PZRecognition
@end
@implementation SlowResult
- (NSString *)recognize:(CGImageRef)image error:(NSError **)error {
    assert(!NSThread.isMainThread);
    assert(!dispatch_semaphore_wait(slow,dispatch_time(DISPATCH_TIME_NOW,8*NSEC_PER_SEC)));
    dispatch_semaphore_signal(returned);
    return @"Late result";
}
@end
@interface DelayedCapture : PZTextCapture
@end
@implementation DelayedCapture
- (PZRecognition *)recognitionTask { return [SlowResult new]; }
@end
@interface FixtureWindow : NSWindow
@end
@implementation FixtureWindow
- (BOOL)isKeyWindow { return YES; }
@end
static NSEventModifierFlags mouseFlags;
static NSEvent *click(NSView *view,NSPoint point,NSEventType type) {
    return [NSEvent mouseEventWithType:type location:[view convertPoint:point toView:nil] modifierFlags:mouseFlags timestamp:0
        windowNumber:0 context:nil eventNumber:0 clickCount:1 pressure:1];
}
int main(void) {
  @autoreleasepool {
    [NSApplication sharedApplication];
    [NSApp setActivationPolicy:NSApplicationActivationPolicyAccessory];
    [NSApp finishLaunching];
    fixture=[NSPasteboard pasteboardWithUniqueName];
    [fixture clearContents];
    [fixture setString:@"Unchanged" forType:NSPasteboardTypeString];
    NSInteger original=fixture.changeCount;
    if (!getenv("PZ_SKIP_PREFLIGHT")) {
        double started=CACurrentMediaTime();
        [PZTextCapture prepareRecognition];
        double returned=CACurrentMediaTime();
        dispatch_group_t warm=prepareVision();
        assert(prepareVision()==warm);
        assert(waitFor(^BOOL{ return !dispatch_group_wait(warm,DISPATCH_TIME_NOW); }));
        assert(fixture.changeCount==original && !atomic_load(&selectionStarted));
        NSLog(@"Preflight returned in %.3f ms, ready in %.0f ms",1000*(returned-started),1000*(CACurrentMediaTime()-started));
    }
    assert(CGRectEqualToRect(pixelRect(NSMakeRect(0,0,110,100),NSMakeRect(10,50,800,500),CGSizeMake(1600,1000)),
        CGRectMake(0,0,200,100)));
    __block BOOL completed=NO;
    NSWindow *window=[[FixtureWindow alloc] initWithContentRect:NSMakeRect(0,0,960,648) styleMask:NSWindowStyleMaskTitled
        backing:NSBackingStoreBuffered defer:NO];
    window.releasedWhenClosed=NO;
    window.appearance=[NSAppearance appearanceNamed:NSAppearanceNameAqua];
    PZTextCapture *view=[[PZTextCapture alloc] initWithFrame:window.contentView.bounds close:^(BOOL copied){completed=copied;}];
    [window.contentView addSubview:view];
    CVPixelBufferRef frame=synthetic();
    [view acceptFrame:frame];
    CVPixelBufferRelease(frame);
    assert(waitFor(^BOOL{ return [view valueForKey:@"frameImage"]!=nil; }));
    [view layoutSubtreeIfNeeded];
    NSPoint a=NSMakePoint(107,172), b=NSMakePoint(675,326);
    [view mouseDown:click(view,b,NSEventTypeLeftMouseDown)];
    [view mouseDragged:click(view,a,NSEventTypeLeftMouseDragged)];
    snapshot(view,@"selection.png");
    double start=CACurrentMediaTime();
    [view mouseUp:click(view,a,NSEventTypeLeftMouseUp)];
    NSLog(@"User action returned in %.3f ms",1000*(CACurrentMediaTime()-start));
    assert(waitFor(^BOOL{ return [view valueForKey:@"request"]==nil; }));
    NSTextView *editor=[view valueForKey:@"editor"];
    NSString *text=editor.string;
    NSLog(@"Synthetic selection in %.0f ms: %@",1000*(CACurrentMediaTime()-start),text);
    assert([text containsString:@"2026"] && [text containsString:@"Проверка"] && ![text containsString:@"Outside"]);
    assert(fixture.changeCount==original);
    snapshot(view,@"preview.png");
    editor.string=@"Corrected / Исправлено";
    [view copySelection:nil];
    assert(completed && [[fixture stringForType:NSPasteboardTypeString] isEqual:editor.string]);
    [view again:nil];
    assert(!editor.string.length);
    completed=NO;
    mouseFlags=NSEventModifierFlagOption;
    start=CACurrentMediaTime();
    [view mouseDown:click(view,a,NSEventTypeLeftMouseDown)];
    [view mouseUp:click(view,b,NSEventTypeLeftMouseUp)];
    assert(waitFor(^BOOL{ return [view valueForKey:@"request"]==nil; }));
    assert([text isEqual:editor.string] && completed && [[fixture stringForType:NSPasteboardTypeString] isEqual:text]);
    NSLog(@"Repeated selection in %.0f ms",1000*(CACurrentMediaTime()-start));
    [view again:nil];
    [view mouseDown:click(view,a,NSEventTypeLeftMouseDown)];
    [view mouseUp:click(view,b,NSEventTypeLeftMouseUp)];
    completed=NO;
    [fixture clearContents];
    [fixture setString:@"New local copy" forType:NSPasteboardTypeString];
    assert(waitFor(^BOOL{ return [view valueForKey:@"request"]==nil; }));
    assert(!completed && [[fixture stringForType:NSPasteboardTypeString] isEqual:@"New local copy"]);
    [view again:nil];
    [view mouseDown:click(view,a,NSEventTypeLeftMouseDown)];
    [view mouseUp:click(view,b,NSEventTypeLeftMouseUp)];
    [view disableDirectCopy];
    assert(waitFor(^BOOL{ return [view valueForKey:@"request"]==nil; }));
    assert(!completed && [text isEqual:editor.string] &&
        [[fixture stringForType:NSPasteboardTypeString] isEqual:@"New local copy"]);
    puts("Focus loss retains preview but suppresses direct copy OK");
    [view again:nil];
    [view mouseDown:click(view,a,NSEventTypeLeftMouseDown)];
    [view mouseUp:click(view,b,NSEventTypeLeftMouseUp)];
    [view invalidate];
    assert(![view valueForKey:@"frameImage"] && ![view valueForKey:@"request"] && !view.superview);
    slow=dispatch_semaphore_create(0);
    returned=dispatch_semaphore_create(0);
    completed=NO;
    PZTextCapture *delayed=[[DelayedCapture alloc] initWithFrame:window.contentView.bounds close:^(BOOL copied){completed=copied;}];
    [window.contentView addSubview:delayed];
    frame=synthetic();
    [delayed acceptFrame:frame];
    CVPixelBufferRelease(frame);
    assert(waitFor(^BOOL{ return [delayed valueForKey:@"frameImage"]!=nil; }));
    [delayed layoutSubtreeIfNeeded];
    [delayed mouseDown:click(delayed,a,NSEventTypeLeftMouseDown)];
    [delayed mouseUp:click(delayed,b,NSEventTypeLeftMouseUp)];
    assert(waitFor(^BOOL{ return [[[delayed valueForKey:@"hint"] stringValue] containsString:@"Esc"]; }));
    assert([delayed valueForKey:@"request"]);
    snapshot(delayed,@"slow.png");
    [delayed invalidate];
    assert(!delayed.superview && ![delayed valueForKey:@"request"]);
    dispatch_semaphore_signal(slow);
    __block BOOL done=NO;
    assert(waitFor(^BOOL{ if (!done) done=dispatch_semaphore_wait(returned,DISPATCH_TIME_NOW)==0; return done; }));
    [NSRunLoop.currentRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:.1]];
    assert(!completed && [[fixture stringForType:NSPasteboardTypeString] isEqual:@"New local copy"]);
    assert(![[[delayed valueForKey:@"editor"] string] length]);
    puts("Cancelled slow recognition and discarded late result without copying OK");
    [window close];
    [fixture releaseGlobally];
    puts("Vision EN/RU, NV12, crop, reverse selection, edit, isolated clipboard and cancellation OK");
  }
  return 0;
}
