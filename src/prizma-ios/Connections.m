// SPDX-License-Identifier: GPL-3.0-or-later
#import "Connections.h"
#import "StreamSettings.h"

static NSString *const connectionsKey=@"PrizmaConnections.v1";
static NSString *const importedKey=@"PrizmaPairedHostsImported.v1";
static NSString *const skippedKey=@"PrizmaPendingImportExclusions.v1";

static NSString *trim(id value) {
    return [value isKindOfClass:NSString.class] ?
        [value stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceAndNewlineCharacterSet] : @"";
}
static NSInteger number(id value) {
    return [value isKindOfClass:NSNumber.class] ? [value integerValue] : 0;
}

@implementation PRConnection
- (instancetype)initWithHost:(NSString *)host {
    if (!(self=[super init])) return nil;
    _host=trim(host);
    _name=@"";
    _mode=RNResolutions().firstObject;
    _mbps=RNMbps(0);
    _fps=RNDisplayFPS(0);
    _adaptive=YES;
    return self;
}
- (instancetype)initWithValues:(NSDictionary *)values {
    if (!(self=[self initWithHost:values[@"Host"]])) return nil;
    _name=trim(values[@"Name"]);
    if ([RNResolutions() containsObject:values[@"Resolution"]]) _mode=[values[@"Resolution"] copy];
    _mbps=RNMbps(number(values[@"Rate"]));
    _fps=RNDisplayFPS(number(values[@"FPS"]));
    _adaptive=!number(values[@"BaseOnly"]);
    // Never inherit the legacy adaptive default as a server opt-in.
    _detail422=number(values[@"Detail422"])==1;
    _audio=number(values[@"HDMIAudio"])!=0;
    _favorite=number(values[@"Favorite"])!=0;
    return self;
}
- (NSString *)title { return _name.length ? _name : @"RM10"; }
- (NSDictionary *)values {
    return @{@"Host":trim(_host), @"Name":trim(_name), @"Resolution":_mode ?: @"",
             @"Rate":@(_mbps), @"FPS":@(_fps), @"BaseOnly":@(!_adaptive),
             @"HDMIAudio":@(_audio), @"Favorite":@(_favorite), @"Detail422":@(_detail422)};
}
- (id)copyWithZone:(NSZone *)zone {
    return [[PRConnection allocWithZone:zone] initWithValues:self.values];
}
@end

@implementation PRConnectionStore {
    NSUserDefaults *_defaults;
}
- (instancetype)initWithDefaults:(NSUserDefaults *)defaults {
    if (!(self=[super init])) return nil;
    _defaults=defaults;
    if (![defaults objectForKey:connectionsKey]) {
        // Keep only the last host's playback settings. Older hosts used global preferences.
        NSArray *keys=@[@"Host",@"Resolution",@"Rate",@"FPS",@"BaseOnly",@"HDMIAudio"];
        PRConnection *last=[[PRConnection alloc] initWithValues:[[defaults dictionaryRepresentation] dictionaryWithValuesForKeys:keys]];
        [defaults setObject:RNLocalIPv4(last.host) ? @[last.values] : @[] forKey:connectionsKey];
    }
    return self;
}
- (void)importPairedHosts:(NSArray<NSString *> *)hosts {
    if (!hosts || [_defaults boolForKey:importedKey]) return;
    NSMutableArray *list=[self.connections mutableCopy];
    NSMutableSet *seen=[NSMutableSet setWithArray:[_defaults arrayForKey:skippedKey] ?: @[]];
    for (PRConnection *entry in list) [seen addObject:entry.host];
    for (NSString *host in hosts) {
        if (!RNLocalIPv4(host) || [seen containsObject:host]) continue;
        [list addObject:[[PRConnection alloc] initWithHost:host]];
        [seen addObject:host];
    }
    [self write:list];
    [_defaults setBool:YES forKey:importedKey];
    [_defaults removeObjectForKey:skippedKey];
}
- (void)skipDuringImport:(NSString *)host {
    // A user can remove or move the old host before Keychain access becomes available.
    if ([_defaults boolForKey:importedKey]) return;
    NSArray *excluded=[_defaults arrayForKey:skippedKey] ?: @[];
    if (![excluded containsObject:host]) [_defaults setObject:[excluded arrayByAddingObject:host] forKey:skippedKey];
}
- (NSArray<PRConnection *> *)connections {
    NSMutableArray *list=[NSMutableArray array];
    NSMutableSet *seen=[NSMutableSet set];
    for (id values in [_defaults arrayForKey:connectionsKey]) {
        if (![values isKindOfClass:NSDictionary.class]) continue;
        PRConnection *item=[[PRConnection alloc] initWithValues:values];
        if (!RNLocalIPv4(item.host) || [seen containsObject:item.host]) continue;
        [list addObject:item];
        [seen addObject:item.host];
    }
    return list;
}
- (PRConnection *)connectionForHost:(NSString *)host {
    for (PRConnection *item in self.connections) if ([item.host isEqual:host]) return item;
    return nil;
}
- (BOOL)isCurrent:(PRConnection *)item {
    return [[[self connectionForHost:item.host] values] isEqual:item.values];
}
- (void)write:(NSArray<PRConnection *> *)list {
    NSMutableArray *values=[NSMutableArray arrayWithCapacity:list.count];
    for (PRConnection *item in list) [values addObject:item.values];
    [_defaults setObject:values forKey:connectionsKey];
}
- (NSString *)save:(PRConnection *)item replacing:(PRConnection *)original {
    item.host=trim(item.host);
    item.name=trim(item.name);
    if (!RNLocalIPv4(item.host)) return @"Введите локальный IPv4-адрес, например 192.168.1.10.";
    if (item.name.length>80) return @"Сократите название до 80 символов.";
    NSMutableArray<PRConnection *> *list=[self.connections mutableCopy];
    NSUInteger match=NSNotFound;
    for (NSUInteger i=0;i<list.count;i++) {
        if (original && [list[i].host isEqual:original.host]) {
            if ([list[i].values isEqual:original.values]) match=i;
        }
        else if ([list[i].host isEqual:item.host]) return @"Этот IP уже сохранён. Выберите его в списке подключений.";
    }
    if (original && match==NSNotFound) return @"Подключение изменилось в другом окне. Откройте его заново.";
    if (original && ![original.host isEqual:item.host]) [self skipDuringImport:original.host];
    if (original) list[match]=item;
    else [list insertObject:item atIndex:0];
    [self write:list];
    return nil;
}
- (BOOL)remove:(PRConnection *)item {
    NSMutableArray<PRConnection *> *list=[self.connections mutableCopy];
    for (NSUInteger i=0;i<list.count;i++) {
        if (![list[i].values isEqual:item.values]) continue;
        [self skipDuringImport:item.host];
        [list removeObjectAtIndex:i];
        [self write:list];
        return YES;
    }
    return NO;
}
- (void)didConnect:(NSString *)host {
    NSMutableArray<PRConnection *> *list=[self.connections mutableCopy];
    for (NSUInteger i=1;i<list.count;i++) {
        PRConnection *item=list[i];
        if (![item.host isEqual:host]) continue;
        [list removeObjectAtIndex:i];
        [list insertObject:item atIndex:0];
        [self write:list];
        return;
    }
}
@end
