// SPDX-License-Identifier: GPL-3.0-or-later
// Implementation included once from main.m.
#import "RM10Runtime.h"
#include <stdatomic.h>
static atomic_bool rm10On=true;
static atomic_uint_fast64_t rm10Last,rm10Tag,rm10Detail,rm10Count,rm10ColorCount;
static BOOL rm10Testing;
static NSString *const baseKey=@"RM10BaseOnly";
static NSString *const preferencesKey=@"RM10UseHostSettings";
BOOL RM10Profile(NSString *app) {
    return [app isEqualToString:@"RM10 HDMI"] &&
           ![NSUserDefaults.standardUserDefaults boolForKey:preferencesKey];
}
void RM10Configure(StreamConfiguration *c) {
    c.width=2304; c.height=1440; c.frameRate=60; c.bitRate=60000;
    c.videoCodecPreference=1; c.allowHevc=YES; c.videoRendererMode=1;
    c.enableHdr=NO; c.enable10BitSdr=NO; c.enableYuv444=NO; c.dynamicHdrCaps=0;
    c.upscalingMode=0; c.frameInterpolationMode=0;
    c.frameQueueTarget=0; c.timingBufferLevel=0; c.enableVsync=NO;
    c.framePacingMode=0; c.smoothnessLatencyMode=0; c.displaySyncMode=0;
    c.timingPrioritizeResponsiveness=YES; c.timingResponsivenessBias=2;
    c.timingCompatibilityMode=NO; c.timingSdrCompatibilityWorkaround=NO;
    c.hdrOpticalOutputScale=1;
}
uint64_t RM10Now(void) { return clock_gettime_nsec_np(CLOCK_MONOTONIC)/1000; }
BOOL RM10Measuring(void) { return rm10Testing; }
BOOL RM10Enabled(void) { return atomic_load(&rm10On); }
void RM10Stamp(char phase,uint32_t frame,uint64_t stamp,uint32_t value) {
    if (!rm10Testing) return;
    char row[128];
    int len=snprintf(row,sizeof(row),"RM10 %c %u %llu %u\n",phase,frame,(unsigned long long)stamp,value);
    if (len>0 && len<(int)sizeof(row)) (void)write(STDOUT_FILENO,row,(size_t)len);
}
void RM10SetEnabled(BOOL on) {
    atomic_store(&rm10On,on);
    RM10Stamp('S',0,RM10Now(),on);
    if (!rm10Testing) [NSUserDefaults.standardUserDefaults setBool:!on forKey:baseKey];
}
void RM10Ready(uint32_t frame, uint32_t generation, BOOL enhanced) {
    uint64_t t=RM10Now();
    atomic_store(&rm10Last,t);
    if (generation) atomic_store(&rm10Tag,t);
    RM10Stamp('D',frame,t,(generation?2:0)+enhanced);
}
void RM10Rendered(BOOL enhanced) {
    atomic_fetch_add(&rm10Count,1);
    if (enhanced) {
        atomic_fetch_add(&rm10ColorCount,1);
        atomic_store(&rm10Detail,RM10Now());
    }
}

@interface RM10Options : NSObject <NSMenuDelegate>
@property(nonatomic,strong) NSMenu *menu;
@property(nonatomic,strong) NSMenuItem *root;
@property(nonatomic,strong) NSMenuItem *toggle;
@property(nonatomic,strong) NSMenuItem *profile;
@property(nonatomic,strong) NSMenuItem *info;
@property(nonatomic,strong) NSMenuItem *rates;
@property(nonatomic,strong) id monitor;
@end
@implementation RM10Options
- (void)toggleColor:(id)sender {
    RM10SetEnabled(!RM10Enabled());
    [self refresh];
}
- (void)toggleProfile:(id)sender {
    NSUserDefaults *d=NSUserDefaults.standardUserDefaults;
    [d setBool:![d boolForKey:preferencesKey] forKey:preferencesKey];
    [self refresh];
}
- (void)refresh {
    uint64_t t=RM10Now();
    BOOL active=t-atomic_load(&rm10Last)<2000000 && atomic_load(&rm10Last)!=0;
    BOOL tagged=t-atomic_load(&rm10Tag)<2000000 && atomic_load(&rm10Tag)!=0;
    BOOL detail=t-atomic_load(&rm10Detail)<1000000 && atomic_load(&rm10Detail)!=0;
    self.toggle.state=RM10Enabled()?NSControlStateValueOn:NSControlStateValueOff;
    self.profile.state=RM10Profile(@"RM10 HDMI")?NSControlStateValueOn:NSControlStateValueOff;
    self.root.title=!active ? @"RM10" : (detail && RM10Enabled() ? @"RM10 · 4:2:2" : @"RM10 · 4:2:0");
    self.info.title=!active ? @"Waiting for 2304 × 1440 HEVC · Metal" :
        !RM10Enabled()?@"Base only · 4:2:0" : detail ? @"Restoring chroma · 4:2:2" :
        tagged?@"Waiting for matching frames" : @"Base · no recent RM10 detail";
}
- (void)tick:(NSTimer *)timer {
    unsigned long long all=atomic_exchange(&rm10Count,0);
    unsigned long long side=atomic_exchange(&rm10ColorCount,0);
    self.rates.title=[NSString stringWithFormat:@"Last second · %llu of %llu enhanced",side,all];
    [self refresh];
}
- (void)menuWillOpen:(NSMenu *)menu { [self refresh]; }
@end

void RM10InstallMenu(void) {
    static RM10Options *state;
    if (state || !NSApp.mainMenu) return;
    state=[RM10Options new];
    atomic_store(&rm10On,![NSUserDefaults.standardUserDefaults boolForKey:baseKey]);
    state.root=[[NSMenuItem alloc] initWithTitle:@"RM10" action:NULL keyEquivalent:@""];
    state.menu=[[NSMenu alloc] initWithTitle:@"RM10"];
    state.menu.delegate=state;
    state.menu.autoenablesItems=NO;
    state.root.submenu=state.menu;
    [NSApp.mainMenu insertItem:state.root atIndex:MIN(2,NSApp.mainMenu.numberOfItems)];
    state.toggle=[state.menu addItemWithTitle:@"Adaptive 4:2:2" action:@selector(toggleColor:) keyEquivalent:@"9"];
    state.toggle.target=state;
    state.toggle.keyEquivalentModifierMask=NSEventModifierFlagCommand|NSEventModifierFlagOption;
    state.toggle.toolTip=@"Also available with F9 during an RM10 stream";
    state.info=[state.menu addItemWithTitle:@"Waiting for stream" action:NULL keyEquivalent:@""];
    state.rates=[state.menu addItemWithTitle:@"Last second" action:NULL keyEquivalent:@""];
    state.info.enabled=state.rates.enabled=NO;
    [state.menu addItem:NSMenuItem.separatorItem];
    state.profile=[state.menu addItemWithTitle:@"RM10 preset · 2304 × 1440 · 60 FPS · HEVC"
                                         action:@selector(toggleProfile:) keyEquivalent:@""];
    state.profile.target=state;
    NSMenuItem *help=[state.menu addItemWithTitle:@"Preset applies on next RM10 HDMI connection" action:NULL keyEquivalent:@""];
    help.enabled=NO;
    [state refresh];
    state.monitor=[NSEvent addLocalMonitorForEventsMatchingMask:NSEventMaskKeyDown|NSEventMaskKeyUp
        handler:^NSEvent *(NSEvent *event) {
            if (event.keyCode!=101 || RM10Now()-atomic_load(&rm10Last)>2000000 || !atomic_load(&rm10Last))
                return event;
            if (event.type==NSEventTypeKeyDown && !event.isARepeat) [state toggleColor:nil];
            return nil;
        }];
    NSTimer *timer=[NSTimer timerWithTimeInterval:1 target:state selector:@selector(tick:) userInfo:nil repeats:YES];
    [NSRunLoop.mainRunLoop addTimer:timer forMode:NSRunLoopCommonModes];
}
