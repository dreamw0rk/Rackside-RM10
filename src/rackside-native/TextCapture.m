// SPDX-License-Identifier: GPL-3.0-or-later
#import "TextCapture.h"
#import "Surface.h"
#import <CoreImage/CoreImage.h>
#import <Vision/Vision.h>

// The selection uses top-left view coordinates. Vision processes only the
// selected pixels from the original frame, independent of the display scale.
static CGRect pixelRect(NSRect selection, NSRect fit, CGSize pixels) {
    NSRect part=NSIntersectionRect(fit,selection);
    if (NSIsEmptyRect(part)) return CGRectZero;
    CGFloat x=pixels.width/fit.size.width,y=pixels.height/fit.size.height;
    CGRect crop=CGRectMake((part.origin.x-fit.origin.x)*x,(part.origin.y-fit.origin.y)*y,
                           part.size.width*x,part.size.height*y);
    return CGRectIntersection(CGRectIntegral(crop),(CGRect){CGPointZero,pixels});
}

static NSString *readText(CGImageRef image, VNRecognizeTextRequest *request, NSError **error) {
    request.recognitionLevel=VNRequestTextRecognitionLevelAccurate;
    request.usesLanguageCorrection=NO;
    NSArray *supported=[request supportedRecognitionLanguagesAndReturnError:error];
    if (!supported) return nil;
    NSMutableArray *languages=[NSMutableArray array];
    for (NSString *language in @[@"ru-RU",@"en-US"]) {
        if ([supported containsObject:language]) [languages addObject:language];
    }
    if (languages.count) request.recognitionLanguages=languages;
    VNImageRequestHandler *handler=[[VNImageRequestHandler alloc] initWithCGImage:image options:@{}];
    if (![handler performRequests:@[request] error:error]) return nil;
    NSMutableArray *lines=[NSMutableArray array];
    for (VNRecognizedTextObservation *observation in request.results) {
        NSString *text=[observation topCandidates:1].firstObject.string;
        if (text.length) [lines addObject:text];
    }
    return [lines componentsJoinedByString:@"\n"];
}

@implementation PZTextCapture {
    void (^_close)(BOOL);
    NSImage *_frameImage;
    NSRect _selection;
    NSPoint _anchor;
    NSSize _previousSize;
    BOOL _dragging;
    VNRecognizeTextRequest *_request;
    NSTextField *_hint;
    NSButton *_cancel,*_copy,*_again;
    NSView *_card;
    NSTextView *_editor;
    NSScrollView *_scroll;
}

- (instancetype)initWithFrame:(NSRect)bounds close:(void (^)(BOOL))close {
    if (!(self=[super initWithFrame:bounds])) return nil;
    _close=[close copy];
    self.autoresizingMask=NSViewWidthSizable|NSViewHeightSizable;
    self.wantsLayer=YES;
    _hint=[NSTextField labelWithString:@"Ожидаем видеокадр…"];
    _hint.textColor=NSColor.whiteColor;
    _hint.font=[NSFont systemFontOfSize:14 weight:NSFontWeightMedium];
    _hint.alignment=NSTextAlignmentCenter;
    _cancel=[NSButton buttonWithTitle:@"Отмена" target:self action:@selector(cancelOperation:)];
    _cancel.keyEquivalent=@"\033";
    _cancel.appearance=[NSAppearance appearanceNamed:NSAppearanceNameDarkAqua];
    _card=[NSView new];
    _card.wantsLayer=YES;
    _card.layer.cornerRadius=16;
    _card.hidden=YES;
    NSTextField *title=[NSTextField labelWithString:@"Проверьте распознанный текст"];
    title.font=[NSFont systemFontOfSize:18 weight:NSFontWeightSemibold];
    title.frame=NSMakeRect(22,270,526,26);
    _scroll=[NSTextView scrollablePlainDocumentContentTextView];
    _scroll.frame=NSMakeRect(22,68,524,186);
    _scroll.borderType=NSBezelBorder;
    _editor=_scroll.documentView;
    _editor.automaticSpellingCorrectionEnabled=NO;
    _editor.automaticDashSubstitutionEnabled=NO;
    _editor.automaticQuoteSubstitutionEnabled=NO;
    _editor.automaticTextReplacementEnabled=NO;
    _editor.continuousSpellCheckingEnabled=NO;
    _editor.allowsUndo=NO;
    _editor.accessibilityLabel=@"Текст для копирования на Mac";
    _editor.font=[NSFont monospacedSystemFontOfSize:14 weight:NSFontWeightRegular];
    _editor.textContainerInset=NSMakeSize(8,8);
    _copy=[NSButton buttonWithTitle:@"Скопировать на Mac" target:self action:@selector(copySelection:)];
    _copy.frame=NSMakeRect(353,17,197,35);
    _copy.bezelColor=NSColor.controlAccentColor;
    _copy.keyEquivalent=@"\r";
    _copy.keyEquivalentModifierMask=NSEventModifierFlagCommand;
    _copy.toolTip=@"Скопировать весь текст  ⌘↩";
    _again=[NSButton buttonWithTitle:@"Выделить заново" target:self action:@selector(again:)];
    _again.frame=NSMakeRect(17,17,169,35);
    for (NSView *v in @[title,_scroll,_copy,_again]) [_card addSubview:v];
    for (NSView *v in @[_hint,_cancel,_card]) [self addSubview:v];
    __weak PZTextCapture *owner=self;
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW,2*NSEC_PER_SEC),dispatch_get_main_queue(),^{
        PZTextCapture *view=owner;
        if (view && view->_close && !view->_frameImage)
            view->_hint.stringValue=@"Нет нового кадра. Проверьте видео и повторите попытку.";
    });
    return self;
}
- (BOOL)isFlipped { return YES; }
- (BOOL)isOpaque { return YES; }
- (BOOL)acceptsFirstResponder { return YES; }
- (void)layout {
    [super layout];
    CGFloat w=NSWidth(self.bounds),h=NSHeight(self.bounds);
    _hint.frame=NSMakeRect(104,14,w-208,22);
    _cancel.frame=NSMakeRect(w-103,7,93,33);
    _card.frame=NSMakeRect(round((w-568)/2),round((h-316+48)/2),568,316);
    _card.layer.backgroundColor=NSColor.windowBackgroundColor.CGColor;
    if (!NSEqualSizes(self.bounds.size,_previousSize)) {
        _dragging=NO;
        _selection=NSZeroRect;
        _previousSize=self.bounds.size;
    }
    self.needsDisplay=YES;
}
- (void)viewDidChangeEffectiveAppearance {
    [super viewDidChangeEffectiveAppearance];
    self.needsLayout=YES;
}
- (NSRect)fit {
    return RNFitRect(NSMakeRect(0,48,NSWidth(self.bounds),NSHeight(self.bounds)-48),_frameImage.size);
}
- (void)resetCursorRects {
    if (_frameImage && _card.hidden && !_request)
        [self addCursorRect:self.fit cursor:NSCursor.crosshairCursor];
}
- (void)drawRect:(NSRect)dirty {
    [[NSColor colorWithWhite:.08 alpha:1] setFill];
    NSRectFill(self.bounds);
    if (!_frameImage) return;
    NSRect fit=self.fit;
    [_frameImage drawInRect:fit fromRect:NSZeroRect operation:NSCompositingOperationCopy
                    fraction:1 respectFlipped:YES hints:nil];
    if (!NSIsEmptyRect(_selection) || !_card.hidden) {
        NSBezierPath *mask=[NSBezierPath bezierPathWithRect:fit];
        mask.windingRule=NSWindingRuleEvenOdd;
        if (_card.hidden) [mask appendBezierPathWithRect:_selection];
        [[NSColor colorWithWhite:0 alpha:.52] setFill];
        [mask fill];
        if (_card.hidden) {
            [NSColor.controlAccentColor setFill];
            NSFrameRectWithWidth(_selection,2);
        }
    }
}
- (void)acceptFrame:(CVPixelBufferRef)buffer {
    if (!_close || _frameImage || !buffer) return;
    CIImage *image=[CIImage imageWithCVPixelBuffer:buffer];
    __weak PZTextCapture *owner=self;
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED,0),^{
        CIContext *context=[CIContext contextWithOptions:@{kCIContextCacheIntermediates:@NO}];
        CGImageRef bitmap=[context createCGImage:image fromRect:image.extent];
        dispatch_async(dispatch_get_main_queue(),^{
            PZTextCapture *view=owner;
            if (view && view->_close && bitmap) {
                view->_frameImage=[[NSImage alloc] initWithCGImage:bitmap size:
                    NSMakeSize(CGImageGetWidth(bitmap),CGImageGetHeight(bitmap))];
                [view again:nil];
            }
            if (bitmap) CGImageRelease(bitmap);
        });
    });
}
- (void)again:(id)sender {
    _editor.string=@"";
    _card.hidden=YES;
    _hint.stringValue=@"Выделите текст   ·   ⌥ при отпускании — сразу скопировать   ·   Esc для отмены";
    _selection=NSZeroRect;
    self.needsDisplay=YES;
    [self.window makeFirstResponder:self];
    [self.window invalidateCursorRectsForView:self];
}
- (void)mouseDown:(NSEvent *)event {
    if (!_card.hidden || !_frameImage || _request) return;
    _anchor=[self convertPoint:event.locationInWindow fromView:nil];
    _dragging=NSPointInRect(_anchor,self.fit);
    _selection=NSZeroRect;
    self.needsDisplay=YES;
}
- (void)mouseDragged:(NSEvent *)event {
    if (!_dragging) return;
    NSPoint p=[self convertPoint:event.locationInWindow fromView:nil];
    _selection=NSIntersectionRect(self.fit,NSMakeRect(MIN(_anchor.x,p.x),MIN(_anchor.y,p.y),
        fabs(p.x-_anchor.x),fabs(p.y-_anchor.y)));
    self.needsDisplay=YES;
}
- (void)mouseUp:(NSEvent *)event {
    if (!_dragging) return;
    [self mouseDragged:event];
    _dragging=NO;
    if (_selection.size.width<6 || _selection.size.height<6) { [self again:nil]; return; }
    [self recognizeSelection:(event.modifierFlags&NSEventModifierFlagOption)!=0];
}
- (void)recognizeSelection:(BOOL)direct {
    CGImageRef original=[_frameImage CGImageForProposedRect:NULL context:nil hints:nil];
    CGRect crop=pixelRect(_selection,self.fit,_frameImage.size);
    CGImageRef region=original ? CGImageCreateWithImageInRect(original,crop) : NULL;
    if (!region) { [self again:nil]; return; }
    _hint.stringValue=@"Распознаём выделенный фрагмент на Mac…";
    VNRecognizeTextRequest *request=[VNRecognizeTextRequest new];
    _request=request;
    NSInteger revision=direct ? NSPasteboard.generalPasteboard.changeCount : 0;
    [self.window invalidateCursorRectsForView:self];
    __weak PZTextCapture *owner=self;
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW,1500*NSEC_PER_MSEC),dispatch_get_main_queue(),^{
        PZTextCapture *view=owner;
        if (view && view->_request==request)
            view->_hint.stringValue=@"Идёт распознавание   ·   Esc для отмены";
    });
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED,0),^{
        NSError *error=nil;
        NSString *text=readText(region,request,&error);
        CGImageRelease(region);
        dispatch_async(dispatch_get_main_queue(),^{
            PZTextCapture *view=owner;
            if (!view || view->_request!=request || !view->_close) return;
            view->_request=nil;
            if (!text.length) {
                [view again:nil];
                view->_hint.stringValue=error ? @"Распознавание недоступно. Выберите другой фрагмент." :
                    @"Текст не найден. Выделите область чуть шире.";
                return;
            }
            view->_hint.stringValue=@"⌘↩  Скопировать на Mac   ·   Esc  Отмена";
            view->_editor.string=text;
            view->_card.hidden=NO;
            if (direct && view.window.keyWindow && NSPasteboard.generalPasteboard.changeCount==revision) {
                [view copySelection:nil];
                return;
            }
            view.needsDisplay=YES;
            [view.window makeFirstResponder:view->_editor];
            [view->_editor selectAll:nil];
        });
    });
}
- (void)copySelection:(id)sender {
    if (!_close || _card.hidden || !_editor.string.length) { NSBeep(); return; }
    NSPasteboard *board=NSPasteboard.generalPasteboard;
    [board clearContents];
    if (![board setString:_editor.string forType:NSPasteboardTypeString]) { NSBeep(); return; }
    _close(YES);
}
- (void)cancelOperation:(id)sender { if (_close) _close(NO); }
- (void)invalidate {
    [_request cancel];
    _request=nil;
    _close=nil;
    _editor.string=@"";
    _frameImage=nil;
    [self removeFromSuperview];
}
@end
