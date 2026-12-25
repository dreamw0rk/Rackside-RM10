// SPDX-License-Identifier: GPL-3.0-or-later
#import "DevicePane.h"
#import <WebKit/WebKit.h>

@interface PZDevicePane () <WKNavigationDelegate,WKScriptMessageHandler>
@end

@implementation PZDevicePane {
    NSString *_host;
    void (^_back)(void);
    NSButton *_returnButton,*_setup,*_retry,*_browser;
    NSTextField *_title,*_headline,*_detail;
    NSImageView *_symbol;
    NSView *_message;
    WKWebView *_web;
    NSTask *_task;
    NSFileHandle *_commands;
    NSNumber *_port;
    BOOL _external,_pending,_pairing;
}

- (instancetype)initWithFrame:(NSRect)frame host:(NSString *)host back:(void (^)(void))back {
    if (!(self=[super initWithFrame:frame])) return nil;
    _host=[host copy];
    _back=[back copy];
    self.autoresizingMask=NSViewWidthSizable|NSViewHeightSizable;
    _returnButton=[NSButton buttonWithTitle:@"Подключения"
        image:[NSImage imageWithSystemSymbolName:@"chevron.left" accessibilityDescription:nil]
        target:self action:@selector(goBack:)];
    _returnButton.toolTip=@"Вернуться в Prizma  ⇧⌘U";
    _title=[NSTextField labelWithString:@""];
    _title.font=[NSFont systemFontOfSize:14 weight:NSFontWeightSemibold];
    _title.alignment=NSTextAlignmentCenter;
    _setup=[NSButton buttonWithTitle:@"Настроить SSH…" target:self action:@selector(configure:)];
    _setup.toolTip=@"Выбрать ключ владельца и проверенный файл known_hosts для этого адреса";
    _browser=[NSButton buttonWithImage:[NSImage imageWithSystemSymbolName:@"safari" accessibilityDescription:@"Открыть в браузере"]
        target:self action:@selector(browser:)];
    _browser.toolTip=@"Открыть в браузере. Доступ действует, пока открыто управление устройством.";
    _browser.enabled=NO;
    _message=[NSView new];
    _symbol=[NSImageView imageViewWithImage:[NSImage imageWithSystemSymbolName:@"lock.shield" accessibilityDescription:nil]];
    _symbol.contentTintColor=NSColor.controlAccentColor;
    _symbol.symbolConfiguration=[NSImageSymbolConfiguration configurationWithPointSize:42 weight:NSFontWeightRegular];
    _headline=[NSTextField labelWithString:@""];
    _headline.font=[NSFont systemFontOfSize:21 weight:NSFontWeightSemibold];
    _detail=[NSTextField wrappingLabelWithString:@""];
    _detail.textColor=NSColor.secondaryLabelColor;
    _detail.font=[NSFont systemFontOfSize:14];
    _headline.alignment=_detail.alignment=NSTextAlignmentCenter;
    _retry=[NSButton buttonWithTitle:@"Повторить" target:self action:@selector(retry:)];
    for (NSView *v in @[_returnButton,_title,_setup,_browser,_message]) [self addSubview:v];
    for (NSView *v in @[_symbol,_headline,_detail,_retry]) [_message addSubview:v];
    [self updateSession:NO pin:nil];
    return self;
}

- (void)drawRect:(NSRect)dirty {
    [NSColor.windowBackgroundColor setFill];
    NSRectFill(dirty);
    [NSColor.separatorColor setFill];
    NSRectFill(NSMakeRect(0,NSHeight(self.bounds)-50,NSWidth(self.bounds),1));
}
- (void)layout {
    [super layout];
    CGFloat w=NSWidth(self.bounds),h=NSHeight(self.bounds);
    _returnButton.frame=NSMakeRect(12,h-42,150,33);
    _title.frame=NSMakeRect(202,h-36,w-404,22);
    _browser.frame=NSMakeRect(w-202,h-42,42,33);
    _setup.frame=NSMakeRect(w-160,h-42,148,33);
    _web.frame=NSMakeRect(0,0,w,h-50);
    _message.frame=NSMakeRect(round((w-520)/2),round((h-50-220)/2),520,220);
    _symbol.frame=NSMakeRect(230,164,60,55);
    _headline.frame=NSMakeRect(0,119,520,32);
    _detail.frame=NSMakeRect(20,45,480,65);
    _retry.frame=NSMakeRect(160,6,200,34);
}
- (void)updateSession:(BOOL)inSession pin:(NSString *)pin {
    _returnButton.title=inSession ? @"К видео" : @"Подключения";
    _pairing=pin.length>0;
    _title.stringValue=[NSString stringWithFormat:@"Устройство  ·  %@%@",_host,
        _pairing ? [@"  ·  PIN " stringByAppendingString:pin] : @""];
}
- (void)goBack:(id)sender { if (_back) _back(); }
- (void)retry:(id)sender { [self start]; }
- (void)start { [self launch:@{@"mode":@"open"}]; }
- (void)configure:(id)sender {
    if (!self.window || self.window.attachedSheet) return;
    NSOpenPanel *key=[NSOpenPanel openPanel];
    key.directoryURL=[NSURL fileURLWithPath:[NSHomeDirectory() stringByAppendingPathComponent:@".ssh"]];
    key.showsHiddenFiles=YES;
    key.message=[NSString stringWithFormat:@"Закрытый ключ SSH владельца для %@. Ключ останется на Mac.",_host];
    key.prompt=@"Выбрать ключ";
    [key beginSheetModalForWindow:self.window completionHandler:^(NSModalResponse reply){
        if (reply!=NSModalResponseOK || !self.window) return;
        NSOpenPanel *known=[NSOpenPanel openPanel];
        known.directoryURL=key.URL.URLByDeletingLastPathComponent;
        known.showsHiddenFiles=YES;
        known.message=@"Выберите файл known_hosts с заранее проверенным ключом устройства.";
        known.prompt=@"Проверить доступ";
        [known beginSheetModalForWindow:self.window completionHandler:^(NSModalResponse response){
            if (response!=NSModalResponseOK || !self.window) return;
            [self launch:@{@"mode":@"configure",@"identity":key.URL.path,@"known_hosts":known.URL.path}];
        }];
    }];
}
- (void)notice:(NSString *)title detail:(NSString *)detail setup:(BOOL)setup {
    _headline.stringValue=title;
    _detail.stringValue=detail;
    _message.hidden=NO;
    _retry.title=setup ? @"Настроить SSH…" : @"Повторить";
    _retry.action=setup ? @selector(configure:) : @selector(retry:);
    _retry.hidden=NO;
    _setup.enabled=YES;
    self.needsLayout=YES;
}
- (void)stop {
    _web.navigationDelegate=nil;
    [_web.configuration.userContentController removeAllScriptMessageHandlers];
    [_web stopLoading];
    [_web removeFromSuperview];
    _web=nil;
    _browser.enabled=NO;
    _port=nil;
    _task=nil;
    [_commands closeAndReturnError:NULL]; // EOF shuts down this server and its browser sessions.
    _commands=nil;
    _pending=_external=NO;
}
- (void)failed:(NSString *)reason {
    [self stop];
    if ([reason isEqual:@"NEED_PROFILE"]) {
        [self notice:@"Настройте доступ к устройству"
             detail:@"Выберите ключ SSH и файл known_hosts для этого адреса. Видео и сопряжение доступны отдельно." setup:YES];
    } else if ([reason isEqual:@"INVALID_PROFILE"] || [reason isEqual:@"SSH_FAILED"]) {
        [self notice:@"Не удалось проверить доступ"
             detail:@"Проверьте адрес, сеть и файлы SSH. Используйте ключ владельца и проверенный known_hosts. Прежние настройки сохранены." setup:NO];
    } else {
        [self notice:@"Панель недоступна"
             detail:@"Проверьте установку Python 3 на Mac и повторите попытку. Можно вернуться к видео в любой момент." setup:NO];
    }
}

- (void)launch:(NSDictionary *)request {
    [self stop];
    [self notice:@"Открываем управление…" detail:@"Подключение к локальной панели на этом Mac" setup:NO];
    _setup.enabled=NO;
    _retry.hidden=YES;
    NSString *path=[NSBundle.mainBundle.resourcePath stringByAppendingPathComponent:@"panel/device_bridge.py"];
    NSTask *task=[NSTask new];
    for (NSString *python in @[@"/opt/homebrew/bin/python3",@"/usr/local/bin/python3",@"/usr/bin/python3"]) {
        if ([NSFileManager.defaultManager isExecutableFileAtPath:python]) {
            task.executableURL=[NSURL fileURLWithPath:python];
            break;
        }
    }
    task.arguments=@[@"-EsBu",path,_host];
    task.environment=@{@"HOME":NSHomeDirectory(),@"PATH":@"/usr/bin:/bin:/usr/sbin:/sbin",@"LC_CTYPE":@"UTF-8"};
    NSPipe *input=[NSPipe pipe],*output=[NSPipe pipe];
    task.standardInput=input;
    task.standardOutput=output;
    task.standardError=NSFileHandle.fileHandleWithNullDevice;
    if (!task.executableURL || ![task launchAndReturnError:NULL]) { [self failed:nil]; return; }
    _task=task;
    _commands=input.fileHandleForWriting;
    NSMutableData *data=[[NSJSONSerialization dataWithJSONObject:request options:0 error:NULL] mutableCopy];
    [data appendBytes:"\n" length:1];
    if (![_commands writeData:data error:NULL]) { [self failed:nil]; return; }
    __weak PZDevicePane *weakSelf=self;
    // Handle split reads and EOF. A previous host can never populate a new pane.
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_UTILITY,0),^{
        NSFileHandle *reader=output.fileHandleForReading;
        NSMutableData *line=[NSMutableData data];
        for (;;) @autoreleasepool {
            NSData *chunk=reader.availableData;
            if (!chunk.length || line.length+chunk.length>1024) break;
            const char *bytes=chunk.bytes;
            for (NSUInteger i=0;i<chunk.length;i++) {
                if (bytes[i]!='\n') { [line appendBytes:bytes+i length:1]; continue; }
                NSString *response=[[NSString alloc] initWithData:line encoding:NSUTF8StringEncoding];
                line.length=0;
                dispatch_async(dispatch_get_main_queue(),^{ [weakSelf receive:response task:task]; });
            }
        }
        dispatch_async(dispatch_get_main_queue(),^{ [weakSelf receive:nil task:task]; });
    });
}

- (BOOL)trusted:(NSURL *)url {
    return _port && [url.scheme isEqual:@"http"] && [url.host isEqual:@"127.0.0.1"] &&
        [url.port isEqual:_port] && !url.user && !url.password && !url.query && [url.path isEqual:@"/"];
}
- (void)receive:(NSString *)line task:(NSTask *)task {
    if (task!=_task) return;
    NSURL *url=line.length ? [NSURL URLWithString:line] : nil;
    if (!_port && url.port.integerValue>0 && url.port.integerValue<=65535) _port=url.port;
    if (![self trusted:url] || url.fragment.length!=43 ||
        [url.fragment rangeOfString:@"^[a-zA-Z0-9_-]{43}$" options:NSRegularExpressionSearch].location==NSNotFound) {
        [self failed:line];
        return;
    }
    _pending=NO;
    if (_external) { _external=NO; [NSWorkspace.sharedWorkspace openURL:url]; return; }
    if (!_web) {
        WKWebViewConfiguration *config=[WKWebViewConfiguration new];
        config.websiteDataStore=WKWebsiteDataStore.nonPersistentDataStore;
        [config.userContentController addScriptMessageHandler:self name:@"ownerLogin"];
        [config.userContentController addUserScript:[[WKUserScript alloc]
            initWithSource:@"window.prizmaDevice=true" injectionTime:WKUserScriptInjectionTimeAtDocumentStart
            forMainFrameOnly:YES]];
        _web=[[WKWebView alloc] initWithFrame:NSZeroRect configuration:config];
        _web.navigationDelegate=self;
        _web.allowsBackForwardNavigationGestures=NO;
        [self addSubview:_web positioned:NSWindowBelow relativeTo:_message];
        self.needsLayout=YES;
    }
    [_web loadRequest:[NSURLRequest requestWithURL:url]];
}
- (void)webView:(WKWebView *)web decidePolicyForNavigationAction:(WKNavigationAction *)action
        decisionHandler:(void (^)(WKNavigationActionPolicy))decide {
    BOOL ok=web==_web && action.targetFrame.isMainFrame && [self trusted:action.request.URL];
    decide(ok ? WKNavigationActionPolicyAllow : WKNavigationActionPolicyCancel);
}
- (void)webView:(WKWebView *)web didFinishNavigation:(WKNavigation *)navigation {
    if (web!=_web || ![self trusted:web.URL]) return;
    _message.hidden=YES;
    _browser.enabled=YES;
    _setup.enabled=YES;
    if (_pairing) [web evaluateJavaScript:@"go('access')" completionHandler:nil];
    [self.window makeFirstResponder:web];
}
- (void)webView:(WKWebView *)web didFailProvisionalNavigation:(WKNavigation *)navigation withError:(NSError *)error {
    if (web==_web && error.code!=NSURLErrorCancelled) [self failed:nil];
}
- (void)webView:(WKWebView *)web didFailNavigation:(WKNavigation *)navigation withError:(NSError *)error {
    if (web==_web && error.code!=NSURLErrorCancelled) [self failed:nil];
}
- (void)webViewWebContentProcessDidTerminate:(WKWebView *)web {
    if (web==_web) [self failed:nil];
}
- (void)userContentController:(WKUserContentController *)controller didReceiveScriptMessage:(WKScriptMessage *)message {
    if (_pending || message.webView!=_web || !message.frameInfo.isMainFrame ||
        ![self trusted:message.frameInfo.request.URL] || ![message.body isEqual:@"open"]) return;
    [self requestTicket:NO];
}
- (void)browser:(id)sender { [self requestTicket:YES]; }
- (void)requestTicket:(BOOL)external {
    if (_pending || !_commands) return;
    _external=external;
    _pending=YES;
    if (![_commands writeData:[@"open\n" dataUsingEncoding:NSUTF8StringEncoding] error:NULL]) [self failed:nil];
}
@end
