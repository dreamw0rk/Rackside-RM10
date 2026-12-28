// SPDX-License-Identifier: GPL-3.0-or-later
// No window is ordered onto the desktop. Model only AppKit's sheet attachment
// for the buttons and completion block in the real consent controller.
#if !PZ_AGENT_FIXTURE
#error This fixture is only for isolated UI tests.
#endif
@interface PZFixtureSheet : PZGrantPanel
@property(nonatomic,weak) NSWindow *simulatedParent;
@end
@implementation PZFixtureSheet
- (NSWindow *)sheetParent { return _simulatedParent; }
@end
@interface PZFixtureWindow : NSWindow
@property(nonatomic,strong) PZFixtureSheet *simulated;
@property(nonatomic,copy) void(^reply)(NSModalResponse);
@end
@implementation PZFixtureWindow
- (NSWindow *)attachedSheet {
    return _simulated ?: [super attachedSheet];
}
- (void)beginSheet:(NSWindow *)sheet completionHandler:(void(^)(NSModalResponse))reply {
    if (![sheet isKindOfClass:PZFixtureSheet.class]) { [super beginSheet:sheet completionHandler:reply];return; }
    assert(!_simulated && reply);
    self.reply=reply;self.simulated=(PZFixtureSheet *)sheet;_simulated.simulatedParent=self;
}
- (void)endSheet:(NSWindow *)sheet returnCode:(NSModalResponse)result {
    if (!_simulated || sheet!=_simulated) { [super endSheet:sheet returnCode:result];return; }
    void(^reply)(NSModalResponse)=_reply;
    self.reply=nil;_simulated.simulatedParent=nil;self.simulated=nil;
    reply(result);
}
@end
@interface PZFixtureAgent : NSObject
@property(nonatomic,setter=setAgentState:) PZAgentState state;
@property(nonatomic) BOOL paused;
@property(nonatomic,copy) NSString *code;
@property(nonatomic,copy) dispatch_block_t changed;
@property(nonatomic) unsigned secondsLeft;
@end
@implementation PZFixtureAgent
- (void)pause {}
- (void)stop { _state=PZAgentOff;if (_changed) _changed(); }
@end
@interface PZFixtureWallpaper : NSView
@end
@implementation PZFixtureWallpaper
- (BOOL)isFlipped {return YES;}
- (void)drawRect:(NSRect)dirty { PZDrawWallpaper(self.bounds,0,0); }
@end
