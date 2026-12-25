// SPDX-License-Identifier: GPL-3.0-or-later
#import "DevicePane.h"
#import <WebKit/WebKit.h>

static BOOL until(BOOL (^check)(void)) {
    NSDate *limit=[NSDate dateWithTimeIntervalSinceNow:10];
    while (!check() && limit.timeIntervalSinceNow>0)
        [NSRunLoop.currentRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:.03]];
    return check();
}
static id js(WKWebView *web,NSString *script) {
    __block BOOL done=NO;
    __block id value=nil;
    [web evaluateJavaScript:script completionHandler:^(id reply,NSError *error) {
        value=reply;
        done=YES;
    }];
    assert(until(^{ return done; }));
    return value;
}
static BOOL online(WKWebView *web) {
    return [js(web,@"document.getElementById('status')?.textContent==='В сети'") boolValue];
}
static void snapshot(WKWebView *web,NSString *file) {
    __block BOOL saved=NO;
    [web takeSnapshotWithConfiguration:nil completionHandler:^(NSImage *picture,NSError *error) {
        NSBitmapImageRep *bitmap=[NSBitmapImageRep imageRepWithData:picture.TIFFRepresentation];
        saved=[[bitmap representationUsingType:NSBitmapImageFileTypePNG properties:@{}] writeToFile:file atomically:YES];
    }];
    assert(until(^{ return saved; }));
}
int main(void) {
  @autoreleasepool {
    [NSApplication sharedApplication];
    [NSApp setActivationPolicy:NSApplicationActivationPolicyAccessory];
    [NSApp finishLaunching];
    NSWindow *w=[[NSWindow alloc] initWithContentRect:NSMakeRect(0,0,960,648) styleMask:NSWindowStyleMaskTitled
        backing:NSBackingStoreBuffered defer:NO];
    w.releasedWhenClosed=NO;
    PZDevicePane *pane=[[PZDevicePane alloc] initWithFrame:w.contentView.bounds host:@"192.168.50.99" back:^{}];
    [w.contentView addSubview:pane];
    [pane start];
    assert(until(^BOOL{ return ![[pane valueForKey:@"retry"] isHidden]; }));
    assert([[[pane valueForKey:@"headline"] stringValue] isEqual:@"Настройте доступ к устройству"]);
    [pane stop];
    [pane removeFromSuperview];
    __block BOOL returned=NO;
    pane=[[PZDevicePane alloc] initWithFrame:w.contentView.bounds host:@"192.168.50.12" back:^{ returned=YES; }];
    [w.contentView addSubview:pane];
    [pane updateSession:NO pin:@"1234"];
    [pane start];
    NSTask *task=[pane valueForKey:@"task"];
    if (!until(^BOOL{ return [pane valueForKey:@"web"]!=nil; })) {
        NSLog(@"UI status %@, running %d",[[pane valueForKey:@"headline"] stringValue],task.running);
        return 2;
    }
    WKWebView *web=[pane valueForKey:@"web"];
    [w.contentView layoutSubtreeIfNeeded];
    assert(until(^BOOL{ return online(web); }));
    assert(!web.configuration.websiteDataStore.persistent);
    assert([js(web,@"location.hash==='' && document.querySelectorAll('#nav button').length===5 && !document.body.innerText.includes('1234')") boolValue]);
    assert([js(web,@"document.querySelector('#title').textContent") isEqual:@"Доступ"]);
    assert([js(web,@"document.documentElement.dataset.prizma==='mac' && document.getElementById('external').hidden") boolValue]);
    assert([js(web,@"document.querySelector('[data-act=approve-view]').click();document.querySelector('#modal').open && document.getElementById('pin').value===''") boolValue]);
    js(web,@"document.getElementById('dismiss').click();void 0");
    assert(until(^BOOL{ return [js(web,@"!document.getElementById('modal').open") boolValue]; }));
    [pane updateSession:YES pin:nil];
    assert([[[pane valueForKey:@"returnButton"] title] isEqual:@"К видео"]);
    assert(![[[pane valueForKey:@"title"] stringValue] containsString:@"1234"]);
    NSArray *pages=@[@"Обзор",@"Видео",@"Доступ",@"Экран",@"Система"];
    for (int i=0;i<5;i++) {
        NSString *script=[NSString stringWithFormat:@"document.querySelectorAll('#nav button')[%d].click(); document.querySelector('#title').textContent",i];
        assert([js(web,script) isEqual:pages[i]]);
        assert([js(web,@"document.querySelector('#view').innerText.trim().length>40 && document.body.scrollWidth<=innerWidth") boolValue]);
        if (i==1) {
            assert([js(web,@"document.querySelector('#limit').max==='150000' && document.querySelector('#limit').value==='150000'") boolValue]);
            js(web,@"document.getElementById('limit').scrollIntoView({block:'center'});void 0");
            snapshot(web,@"video-limit.png");
        }
        if (!i) snapshot(web,@"overview.png");
    }
    [w setContentSize:NSMakeSize(780,536)];
    [w.contentView layoutSubtreeIfNeeded];
    assert(until(^BOOL{ return [js(web,@"innerWidth===780 && document.body.scrollWidth<=innerWidth") boolValue]; }));
    js(web,@"if(document.documentElement.dataset.theme!=='dark')document.getElementById('theme').click();void 0");
    assert([js(web,@"document.documentElement.dataset.theme==='dark'") boolValue]);
    // A hidden web view suspends the CSS transition clock. Complete it before sampling.
    js(web,@"document.getAnimations().forEach(animation=>animation.finish());void 0");
    assert(until(^BOOL{ return [js(web,@"getComputedStyle(document.querySelector('#theme')).backgroundColor===getComputedStyle(document.querySelector('#interval')).backgroundColor") boolValue]; }));
    snapshot(web,@"compact.png");
    js(web,@"document.getElementById('logout').click();document.getElementById('submit').click();void 0");
    assert(until(^BOOL{ return [js(web,@"!!document.querySelector('.lock button')") boolValue]; }));
    js(web,@"document.querySelector('.lock button').click();void 0");
    assert(until(^BOOL{ return online(web); }));
    js(web,@"location.href='/not-allowed';void 0");
    [NSRunLoop.currentRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:.25]];
    assert([web.URL.path isEqual:@"/"] && online(web));
    [[pane valueForKey:@"returnButton"] performClick:nil];
    assert(returned);
    [pane stop];
    assert(until(^BOOL{ return !task.running; }));
    assert(task.terminationStatus==0 && [pane valueForKey:@"web"]==nil);
    puts("WKWebView: host binding, owner login, 5 sections, PIN isolation, compact width, logout, re-entry, navigation, return and server shutdown OK");
    [w close];
  }
  return 0;
}
