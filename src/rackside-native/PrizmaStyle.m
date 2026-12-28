// SPDX-License-Identifier: GPL-3.0-or-later
#import "PrizmaStyle.h"
#import "../prizma-ios/Connections.h"

BOOL PZDark(NSAppearance *appearance) {
    return [[appearance bestMatchFromAppearancesWithNames:@[NSAppearanceNameAqua,NSAppearanceNameDarkAqua]]
        isEqualToString:NSAppearanceNameDarkAqua];
}
static NSColor *rgb(unsigned x) {
    return [NSColor colorWithSRGBRed:(x>>16)/255. green:((x>>8)&255)/255. blue:(x&255)/255. alpha:1];
}
static BOOL enhanced(void) { return NSWorkspace.sharedWorkspace.accessibilityDisplayShouldIncreaseContrast; }
NSColor *PZPair(unsigned light,unsigned dark) {
    return [NSColor colorWithName:nil dynamicProvider:^NSColor *(NSAppearance *a) { return rgb(PZDark(a)?dark:light); }];
}
NSColor *PZInk(void) { return enhanced()?NSColor.labelColor:PZPair(0x1d2028,0xf5f6fb); }
NSColor *PZSecondary(void) { return enhanced()?NSColor.labelColor:PZPair(0x596170,0xb3b7c3); }
NSColor *PZBackground(void) { return PZPair(0xfdfdfe,0x1f2024); }
NSColor *PZPaper(void) { return PZPair(0xffffff,0x2c2e32); }
NSColor *PZLine(void) { return [NSColor.labelColor colorWithAlphaComponent:enhanced()?.42:.115]; }
NSColor *PZAccent(void) { return enhanced()?PZPair(0x004396,0x99c9ff):PZPair(0x065fcf,0x72b7ff); }
NSImage *PZAppIcon(void) {
    NSImage *app=NSApp.applicationIconImage;
#if PZ_AGENT_FIXTURE
    NSString *folder=NSProcessInfo.processInfo.environment[@"OUT"];
    app=[[NSImage alloc] initWithContentsOfFile:[folder stringByAppendingPathComponent:@"Prizma.iconset/icon_128x128.png"]] ?: app;
#endif
    return app;
}
static NSBezierPath *roundBox(NSRect r,CGFloat radius) {
    return [NSBezierPath bezierPathWithRoundedRect:r xRadius:radius yRadius:radius];
}
void PZFill(NSRect r,CGFloat radius,NSColor *color) {
    [color setFill]; [roundBox(r,radius) fill];
}
static void edge(NSRect r,CGFloat radius,CGFloat width,NSColor *color) {
    NSBezierPath *p=roundBox(NSInsetRect(r,width*.5,width*.5),MAX(0,radius-width*.5));
    p.lineWidth=width;[color setStroke];[p stroke];
}
void PZOutline(NSRect r,CGFloat radius,NSColor *color) { edge(r,radius,enhanced()?1.2:.8,color); }
void PZDivider(CGFloat x,CGFloat y,CGFloat width) {
    [PZLine() setFill];NSRectFillUsingOperation(NSMakeRect(x,y,width,.75),NSCompositingOperationSourceOver);
}
static void elevated(NSRect r,CGFloat radius,NSColor *color,CGFloat amount,CGFloat offset,CGFloat blur) {
    [NSGraphicsContext saveGraphicsState];
    NSShadow *s=[NSShadow new];s.shadowBlurRadius=blur;s.shadowOffset=NSMakeSize(0,-offset);
    s.shadowColor=[NSColor.blackColor colorWithAlphaComponent:amount];[s set];
    PZFill(r,radius,color);
    [NSGraphicsContext restoreGraphicsState];
}
static void grad(NSBezierPath *p,NSArray<NSColor*> *colors,NSPoint start,NSPoint end) {
    [NSGraphicsContext saveGraphicsState];[p addClip];
    NSGradient *g=[[NSGradient alloc] initWithColors:colors];
    [g drawFromPoint:start toPoint:end options:NSGradientDrawsBeforeStartingLocation|NSGradientDrawsAfterEndingLocation];
    [NSGraphicsContext restoreGraphicsState];
}
static void at(CGFloat x,CGFloat y,CGFloat sx,CGFloat sy) {
    NSAffineTransform *t=[NSAffineTransform transform];
    [t translateXBy:x yBy:y];[t scaleXBy:sx yBy:sy];[t concat];
}
static void radial(CGFloat x,CGFloat y,CGFloat w,CGFloat h,NSColor *k) {
    [NSGraphicsContext saveGraphicsState];at(x,y,w,h);
    NSGradient *g=[[NSGradient alloc] initWithColors:@[k,[k colorWithAlphaComponent:k.alphaComponent*.35],
        [k colorWithAlphaComponent:0]]];
    [g drawFromCenter:NSZeroPoint radius:0 toCenter:NSZeroPoint radius:1 options:0];
    [NSGraphicsContext restoreGraphicsState];
}
void PZCard(NSRect r,CGFloat radius,NSColor *color) {
    elevated(r,radius,color,.045,1.5,4);
    PZOutline(r,radius,PZLine());
}
void PZSidebarSurface(NSRect bar) {
    BOOL dark=PZDark(NSAppearance.currentDrawingAppearance);
    NSBezierPath *surface=roundBox(bar,20);
    [NSGraphicsContext saveGraphicsState]; [surface addClip];
    grad(surface,@[rgb(dark?0x292b32:0xedf0f6),rgb(dark?0x26282f:0xe9edf4)],NSZeroPoint,
         NSMakePoint(NSMidX(bar),NSMaxY(bar)));
    radial(80,10,260,370,[rgb(0xafd2f9) colorWithAlphaComponent:dark?.045:.09]);
    radial(NSMaxX(bar),NSMaxY(bar)-110,257,219,[rgb(0xaba9d7) colorWithAlphaComponent:dark?.044:.085]);
    [NSGraphicsContext restoreGraphicsState];
    PZOutline(bar,20,[NSColor.labelColor colorWithAlphaComponent:enhanced()?.45:dark?.07:.035]);
}
NSTextField *PZLabel(NSView *view,NSString *title,CGFloat size,CGFloat weight,NSColor *color) {
    NSTextField *label=[NSTextField labelWithString:title];
    label.font=[NSFont systemFontOfSize:size weight:weight];
    label.maximumNumberOfLines=1;label.lineBreakMode=NSLineBreakByTruncatingTail;
    label.textColor=color;[view addSubview:label];
    return label;
}
NSImageView *PZSymbol(NSView *view,NSString *name,CGFloat size,NSColor *color) {
    NSImageView *image=[NSImageView imageViewWithImage:[NSImage imageWithSystemSymbolName:name accessibilityDescription:nil]];
    image.contentTintColor=color;
    image.symbolConfiguration=[NSImageSymbolConfiguration configurationWithPointSize:size weight:NSFontWeightMedium];
    image.accessibilityElement=NO;
    [view addSubview:image];return image;
}
@implementation PZSurface
- (BOOL)isFlipped {return YES;}
- (instancetype)initWithFrame:(NSRect)frame {
    if ((self=[super initWithFrame:frame])) { _outline=YES;_radius=15;_inset=48; }
    return self;
}
- (void)viewDidChangeEffectiveAppearance { [super viewDidChangeEffectiveAppearance];self.needsDisplay=YES; }
- (void)setRules:(NSArray *)rules {
    if (![_rules isEqual:rules]) { _rules=rules.copy;self.needsDisplay=YES; }
}
- (void)drawRect:(NSRect)dirty {
    if (_outline) PZCard(self.bounds,_radius,_fill ?: PZPaper());
    else PZFill(self.bounds,_radius,_fill ?: PZBackground());
    for (NSNumber *y in _rules) PZDivider(_inset,y.doubleValue,NSWidth(self.bounds)-_inset-(_inset>0?18:0));
    if (_splitLastRow) {
        CGFloat top=_rules.lastObject.doubleValue;
        PZFill(NSMakeRect(NSMidX(self.bounds),round((top+NSHeight(self.bounds))/2)-11,.75,22),0,PZLine());
    }
}
@end

static NSColor *alphaColor(NSColor *value,CGFloat alpha) { return [value colorWithAlphaComponent:alpha]; }
static void curve(NSBezierPath *path,CGFloat ax,CGFloat ay,CGFloat bx,CGFloat by,CGFloat x,CGFloat y){[path curveToPoint:NSMakePoint(x,y) controlPoint1:NSMakePoint(ax,ay) controlPoint2:NSMakePoint(bx,by)];}
static NSBezierPath *wave(CGFloat y1,CGFloat ax,CGFloat ay,CGFloat bx,CGFloat by,CGFloat y2){
    NSBezierPath *p=[NSBezierPath bezierPath];[p moveToPoint:NSMakePoint(-1,y1)];curve(p,ax,ay,bx,by,321,y2);
    [p lineToPoint:NSMakePoint(321,190)];[p lineToPoint:NSMakePoint(-1,190)];[p closePath];return p;
}
void PZDrawWallpaper(NSRect r,int theme,CGFloat rd) {
    [NSGraphicsContext saveGraphicsState];[roundBox(r,rd)addClip];at(NSMinX(r),NSMinY(r),NSWidth(r)/320,NSHeight(r)/180);
    // Sky, successive translucent waves and the ridge of light.
    unsigned sky[][10]={
        {0x183ddd,0x94cdff,0xcdf9ff,0x50caff,0x7657fa,0xd692ff,0x152ab7,0x563fef,0x101580,0xa089ff},
        {0xff804d,0xffc17a,0xfff1d8,0xffbf67,0xe72157,0xff807c,0x9b1555,0xef5533,0x6b144b,0xf2477f},
        {0x1188bb,0x6cdecb,0xdfffc9,0x43dbc8,0x008174,0xa4ffea,0x004577,0x078cad,0x102e5d,0x61e3c3}
    };unsigned *l=sky[theme%3];
    grad(roundBox(NSMakeRect(-1,-1,322,182),0),@[rgb(l[0]),rgb(l[1]),rgb(l[2])],NSMakePoint(14,8),NSMakePoint(218,115));
    radial(90,55,148,96,alphaColor(rgb(l[3]),.88));radial(310,18,200,92,alphaColor(rgb(l[5]),.98));
    NSBezierPath *f=wave(36,115,214,207,17,4);
    grad(f,@[rgb(l[1]),rgb(l[2]),rgb(l[9]),rgb(l[4])],NSMakePoint(260,7),NSMakePoint(288,105));
    f=wave(1,82,26,104,218,180);
    grad(f,@[rgb(l[3]),rgb(l[1]),rgb(l[6])],NSMakePoint(5,14),NSMakePoint(126,146));
    f=wave(21,92,74,79,245,242);
    grad(f,@[rgb(l[2]),rgb(l[3]),rgb(l[6])],NSMakePoint(-12,102),NSMakePoint(92,53));
    f=wave(135,142,148,156,-15,54);
    grad(f,@[rgb(l[2]),rgb(l[9]),rgb(l[5]),rgb(l[4]),rgb(l[6])],NSMakePoint(171,66),NSMakePoint(213,180));
    [NSGraphicsContext saveGraphicsState];[f addClip];radial(45,102,133,98,rgb(l[0]));radial(276,30,72,112,alphaColor(NSColor.whiteColor,.46));[NSGraphicsContext restoreGraphicsState];
    f=wave(70,108,181,213,163,92);
    grad(f,@[rgb(l[4]),rgb(l[7]),rgb(l[8]),rgb(l[0])],NSMakePoint(22,97),NSMakePoint(141,181));
    [NSGraphicsContext saveGraphicsState];[f addClip];radial(60,102,172,73,alphaColor(rgb(l[5]),.89));[NSGraphicsContext restoreGraphicsState];
    f=wave(144,159,226,191,10,108);
    grad(f,@[rgb(l[1]),rgb(l[0]),rgb(l[6]),rgb(l[8])],NSMakePoint(128,118),NSMakePoint(191,186));
    [NSGraphicsContext saveGraphicsState];[f addClip];radial(257,130,170,92,rgb(l[7]));radial(328,96,105,89,alphaColor(rgb(l[5]),.82));[NSGraphicsContext restoreGraphicsState];
    f=wave(196,135,216,240,78,118);
    grad(f,@[rgb(l[0]),rgb(l[6]),rgb(l[8])],NSMakePoint(137,134),NSMakePoint(193,210));
    [NSGraphicsContext restoreGraphicsState];
}
static void monitor(CGFloat cx,CGFloat cy,CGFloat w,int style,BOOL dark) {
    BOOL tiny=w<60;CGFloat h=w*.59;
    NSRect r=NSMakeRect(cx-w/2,cy,w,h);
    CGFloat border=tiny?1.8:w*.023;
    CGFloat radius=tiny?3:w*.041;
    CGFloat base=cy+h+w*.126;
    if(!tiny){
        radial(cx,base+1,w*.49,w*.046,alphaColor(rgb(dark?0x000000:0x253459),dark?.43:.13));
        radial(cx,base,w*.225,w*.013,alphaColor(NSColor.blackColor,dark?.62:.30));
    }
    [NSGraphicsContext saveGraphicsState];at(cx,cy,w/240,w/240);
    NSBezierPath *stem=[NSBezierPath bezierPath];[stem moveToPoint:NSMakePoint(-18,131)];
    [stem lineToPoint:NSMakePoint(18,131)];[stem lineToPoint:NSMakePoint(19,164)];
    curve(stem,19,169,34,168,40,171);[stem lineToPoint:NSMakePoint(-40,171)];
    curve(stem,-34,168,-19,169,-19,164);[stem closePath];
    grad(stem,@[rgb(0x444653),rgb(0x999ba7),rgb(0xc0c4ce),rgb(0xa3a6b2),rgb(0xf4f6fe)],NSMakePoint(0,141),NSMakePoint(0,171));
    NSBezierPath *foot=roundBox(NSMakeRect(-41,170,82,tiny?7:3.2),1.5);
    grad(foot,@[rgb(0xb6bbc6),rgb(0xe7eaf1),rgb(0x82838c),rgb(0xbfc1c8)],NSMakePoint(0,170),NSMakePoint(0,174));[NSGraphicsContext restoreGraphicsState];
    if(!tiny)elevated(r,radius,rgb(0x303242),dark?.32:.16,6,15);
    grad(roundBox(r,radius),@[rgb(0xa8aab0),rgb(0x646670),rgb(0xbbbdc4),rgb(0x5b5e69)],NSMakePoint(cx,cy),NSMakePoint(cx,NSMaxY(r)));
    PZFill(NSInsetRect(r,tiny?.45:1,tiny?.45:1),radius*.88,rgb(0x101216));
    PZDrawWallpaper(NSInsetRect(r,border,border),style,radius*.48);
    edge(r,radius,tiny?.45:.65,alphaColor(NSColor.whiteColor,dark?.28:.4));
}



@implementation PZMonitorView
- (BOOL)isFlipped {return YES;}
- (NSView *)hitTest:(NSPoint)point {return nil;}
- (void)setStyle:(NSUInteger)style { if (_style!=style) {_style=style;self.needsDisplay=YES;} }
- (void)setHovered:(BOOL)hovered { if(_hovered!=hovered){_hovered=hovered;self.needsDisplay=YES;} }
- (void)viewDidChangeEffectiveAppearance { [super viewDidChangeEffectiveAppearance];self.needsDisplay=YES; }
- (void)drawRect:(NSRect)dirty {
    CGFloat w=NSWidth(self.bounds),h=NSHeight(self.bounds);
    BOOL dark=PZDark(self.effectiveAppearance);
    if (w<=0 || h<=0) return;
    CGFloat size=_small ? MIN(w,h/.73) : MIN(w*.61,h/.91);
    if (!_small && !NSWorkspace.sharedWorkspace.accessibilityDisplayShouldReduceTransparency)
        radial(w/2,h/2,w/2,h*.6,alphaColor(rgb(dark?0x477ce6:0x97c6ff),dark?.10:.17));
    CGFloat top=round((h-size*.72)/2.);
    monitor(w/2,top,size,(int)_style,dark);
    if (_hovered) {
        CGFloat r=MIN(size*.26,12);
        NSRect area=NSMakeRect(w/2-r,top+size*.29-r,r*2,r*2);
        PZFill(area,r,alphaColor(NSColor.blackColor,.68));
        NSImage *play=[NSImage imageWithSystemSymbolName:@"play.fill" accessibilityDescription:nil];
        play=[play imageWithSymbolConfiguration:[[NSImageSymbolConfiguration configurationWithPointSize:9 weight:NSFontWeightMedium]
            configurationByApplyingConfiguration:[NSImageSymbolConfiguration configurationWithPaletteColors:@[NSColor.whiteColor]]]];
        [play drawInRect:NSMakeRect(NSMidX(area)-play.size.width/2+.5,NSMidY(area)-play.size.height/2,
            play.size.width,play.size.height) fromRect:NSZeroRect operation:NSCompositingOperationSourceOver
            fraction:1 respectFlipped:YES hints:nil];
    }
}
@end

static void symbol(NSImage *image,CGFloat x,CGFloat y,CGFloat size,NSColor *color) {
    if (!image) return;
    NSImageSymbolConfiguration *config=[NSImageSymbolConfiguration configurationWithPointSize:size weight:NSFontWeightMedium];
    NSImage *shaped=[image imageWithSymbolConfiguration:[config configurationByApplyingConfiguration:
        [NSImageSymbolConfiguration configurationWithPaletteColors:@[color]]]];
    NSSize s=shaped.size;
    NSRect box=NSMakeRect(round(x*2-s.width)*.5,round(y*2-s.height)*.5,s.width,s.height);
    [shaped drawInRect:box fromRect:NSZeroRect operation:NSCompositingOperationSourceOver fraction:1 respectFlipped:YES hints:nil];
}
static CGFloat buttonText(NSString *title,NSRect bounds,NSFont *font,NSColor *color,NSTextAlignment align) {
    NSMutableParagraphStyle *p=[NSMutableParagraphStyle new];p.alignment=align;p.lineBreakMode=NSLineBreakByTruncatingTail;
    NSDictionary *attributes=@{NSFontAttributeName:font,NSForegroundColorAttributeName:color,NSParagraphStyleAttributeName:p};
    NSSize actual=[title sizeWithAttributes:attributes];
    NSRect r=NSMakeRect(NSMinX(bounds),round(NSMidY(bounds)*2-actual.height)/2,MAX(0,NSWidth(bounds)),actual.height+1);
    [title drawInRect:r withAttributes:attributes];return actual.width;
}
@implementation PZButton {
    NSTrackingArea *_tracking;
    BOOL _hover;
}
- (BOOL)isFlipped { return YES; }
- (void)setSelected:(BOOL)value {
    _selected=value;
    self.needsDisplay=YES;
}
- (void)setGlyph:(NSString *)glyph {
    if ([_glyph isEqual:glyph]) return;
    _glyph=glyph.copy;self.image=glyph?[NSImage imageWithSystemSymbolName:glyph accessibilityDescription:nil]:nil;
    self.needsDisplay=YES;
}
- (void)viewDidChangeEffectiveAppearance { [super viewDidChangeEffectiveAppearance];self.needsDisplay=YES; }
- (void)updateTrackingAreas {
    [super updateTrackingAreas];
    if (_tracking) [self removeTrackingArea:_tracking];
    _tracking=[[NSTrackingArea alloc] initWithRect:NSZeroRect options:NSTrackingMouseEnteredAndExited|
        NSTrackingActiveInKeyWindow|NSTrackingInVisibleRect owner:self userInfo:nil];
    [self addTrackingArea:_tracking];
}
- (void)mouseEntered:(NSEvent *)event { _hover=YES;self.needsDisplay=YES; }
- (void)mouseExited:(NSEvent *)event { _hover=NO;self.needsDisplay=YES; }
- (NSRect)focusRingMaskBounds { return NSInsetRect(self.bounds,2,2); }
- (void)drawFocusRingMask {
    CGFloat radius=(_design==PZPrimary || _design==PZSecondaryAction || _design==PZCompact)?NSHeight(self.bounds)/2:9;
    [roundBox(self.focusRingMaskBounds,radius) fill];
}
- (void)drawRect:(NSRect)dirty {
    BOOL dark=PZDark(self.effectiveAppearance), press=self.highlighted,enabled=self.enabled;
    NSRect rect=self.bounds;CGFloat w=NSWidth(rect),h=NSHeight(rect);
    if (w<2 || h<2) return;
    NSColor *primary=enabled?PZInk():NSColor.disabledControlTextColor;
    NSColor *secondary=enabled?PZSecondary():NSColor.disabledControlTextColor;
    NSColor *tint=enabled?(self.contentTintColor ?: primary):primary;
    NSFont *font=self.font;
    CGFloat point=_symbolSize?:15;
    CGFloat padding=_padding?:12;
    BOOL pill=_design==PZPrimary || _design==PZSecondaryAction || _design==PZCompact;
    if (_design==PZPrimary && enabled) {
        CGFloat contrast=enhanced()?1:0;
        NSColor *top=rgb(contrast?0x0052ae:dark?0x1977f6:0x1476f0);
        NSColor *bottom=rgb(contrast?0x003f9e:0x045dde);
        grad(roundBox(rect,h/2),@[top,bottom],NSMakePoint(0,0),NSMakePoint(0,h));
        PZOutline(rect,h/2,alphaColor(dark?NSColor.whiteColor:rgb(0x0052ae),.22));
        tint=NSColor.whiteColor;
    } else if (pill) {
        PZFill(rect,h/2,PZPair(0xf6f8fb,0x34363d));
        grad(roundBox(rect,h/2),@[alphaColor(NSColor.whiteColor,dark?.075:.43),alphaColor(NSColor.whiteColor,0)],
             NSMakePoint(0,0),NSMakePoint(0,h/2));
        PZOutline(rect,h/2,PZLine());
    }
    if (_selected) {
        PZFill(NSInsetRect(rect,2,1),14,PZPair(0xdbe8fc,0x243e61));
        tint=PZAccent();
    }
    if (enabled && (press || _hover)) {
        NSColor *overlay=_design==PZPrimary ? (press?NSColor.blackColor:NSColor.whiteColor) : NSColor.labelColor;
        PZFill(NSInsetRect(rect,pill?0:1,pill?0:1),pill?h/2:10,alphaColor(overlay,press?.13:.055));
    }
    if (_design==PZTab) {
        if (!_selected) tint=secondary;
        symbol(self.image,w/2,21,point,tint);
        buttonText(self.title,NSMakeRect(0,35,w,h-38),font,tint,NSTextAlignmentCenter);return;
    }
    if (_design==PZIcon) {symbol(self.image,w/2,h/2,point,tint);return;}
    CGFloat right=w-padding;
    BOOL primaryIcon=_design==PZPrimary && self.keyEquivalent.length && enabled;
    NSString *trailing=primaryIcon?@"return":_trailing;
    if (trailing.length) {
        CGFloat size=primaryIcon?13:11;
        symbol([NSImage imageWithSystemSymbolName:trailing accessibilityDescription:nil],right-8,h/2,size,
               primaryIcon?alphaColor(tint,.93):secondary);
        right-=26;
    }
    if (_shortcut.length) {
        buttonText(_shortcut,NSMakeRect(right-45,0,45,h),[NSFont systemFontOfSize:12 weight:NSFontWeightMedium],
                   secondary,NSTextAlignmentRight);right-=51;
    }
    CGFloat x=padding;
    if (_centered) {
        CGFloat tw=[self.title sizeWithAttributes:@{NSFontAttributeName:font}].width;
        x=MAX(4,(right+padding-tw-(self.image?29:0))*.5);
    }
    if (self.image) {
        symbol(self.image,x+10,h*.5,point,_design==PZRow?secondary:tint);
        x+=_design==PZRow?31:28;
    }
    if (_leadingLabel) {
        CGFloat l=buttonText(_leadingLabel,NSMakeRect(x,0,right-x,h),font,primary,NSTextAlignmentLeft);
        x+=l+12;
        buttonText(self.title,NSMakeRect(x,0,right-x,h),[NSFont systemFontOfSize:13.5],
                   secondary,NSTextAlignmentRight);
    } else {
        buttonText(self.title,NSMakeRect(x,0,right-x+(_centered?padding-3:0),h),font,tint,NSTextAlignmentLeft);
    }
}
@end
PZButton *PZAction(NSView *parent,id target,SEL selector,NSString *title,NSString *glyph,PZButtonStyle style) {
    PZButton *b=[[PZButton alloc] initWithFrame:NSZeroRect];
    b.target=target;b.action=selector;b.bordered=NO;b.design=style;
    b.title=title ?: @"";b.glyph=glyph;
    b.font=[NSFont systemFontOfSize:style==PZPrimary?15:14 weight:style==PZPrimary?NSFontWeightSemibold:
        style==PZRow?NSFontWeightRegular:NSFontWeightMedium];
    b.centered=style==PZPrimary || style==PZSecondaryAction || style==PZCompact;
    b.focusRingType=NSFocusRingTypeExterior;
    if(style==PZIcon) b.imagePosition=NSImageOnly;
    [parent addSubview:b];
    return b;
}


#import <SystemConfiguration/SystemConfiguration.h>
NSString *PZNetworkIcon(NSString *route) {
    // Match the interface already chosen by the route code. No SSID,
    // network request or permission prompt is needed for the label.
    NSString *name=[route componentsSeparatedByString:@" · "].lastObject;
    if (!name.length) return @"network";
    NSArray *interfaces=CFBridgingRelease(SCNetworkInterfaceCopyAll());
    for (id obj in interfaces) {
        SCNetworkInterfaceRef link=(__bridge SCNetworkInterfaceRef)obj;
        if (![name isEqualToString:(__bridge NSString *)SCNetworkInterfaceGetBSDName(link)]) continue;
        CFStringRef type=SCNetworkInterfaceGetInterfaceType(link);
        if (type && CFEqual(type,kSCNetworkInterfaceTypeIEEE80211)) return @"wifi";
        if (type && CFEqual(type,kSCNetworkInterfaceTypeEthernet)) return @"cable.connector";
    }
    return @"network";
}
@implementation PZReadout
- (NSView *)hitTest:(NSPoint)point {return nil;}
@end
@implementation PZAddressField {
    BOOL _over;
    NSTrackingArea *_tracking;
}
- (void)updateTrackingAreas {
    [super updateTrackingAreas];
    if (_tracking) [self removeTrackingArea:_tracking];
    _tracking=[[NSTrackingArea alloc] initWithRect:NSZeroRect options:NSTrackingMouseEnteredAndExited|
        NSTrackingActiveInKeyWindow|NSTrackingInVisibleRect owner:self userInfo:nil];
    [self addTrackingArea:_tracking];
}
- (void)setEmphasizesEntry:(BOOL)flag { _emphasizesEntry=flag;self.needsDisplay=YES; }
- (void)mouseEntered:(NSEvent *)ev { _over=YES;self.needsDisplay=YES; }
- (void)mouseExited:(NSEvent *)ev { _over=NO;self.needsDisplay=YES; }
- (void)drawRect:(NSRect)dirty {
    if (self.editable && self.enabled && (_emphasizesEntry || _over || self.currentEditor)) {
        PZFill(self.bounds,7,[PZAccent() colorWithAlphaComponent:.055]);
        PZOutline(self.bounds,7,self.currentEditor?PZAccent():PZLine());
    }
    [super drawRect:dirty];
}
@end
