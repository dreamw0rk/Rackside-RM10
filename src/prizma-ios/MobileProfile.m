// SPDX-License-Identifier: GPL-3.0-or-later
#import <Security/Security.h>
#import "MobileProfile.h"

static NSMutableDictionary *profileItems(void) {
    return [@{(id)kSecClass:(id)kSecClassGenericPassword,
              (id)kSecAttrService:@"local.mindw0rk.Prizma.mobile.v1"} mutableCopy];
}
static NSMutableDictionary *query(NSString *host) {
    NSMutableDictionary *item=profileItems();
    item[(id)kSecAttrAccount]=host;
    return item;
}
NSArray<NSString *> *PRPairedHosts(void) {
    // Enumerate only the account attributes for this service. Never fetch identity blobs here.
    NSMutableDictionary *lookup=profileItems();
    lookup[(id)kSecReturnAttributes]=@YES;
    lookup[(id)kSecMatchLimit]=(id)kSecMatchLimitAll;
    CFTypeRef matches=NULL;
    OSStatus result=SecItemCopyMatching((__bridge CFDictionaryRef)lookup,&matches);
    if (result==errSecItemNotFound) return @[];
    if (result!=errSecSuccess) return nil;
    NSArray *items=CFBridgingRelease(matches);
    NSMutableArray<NSString *> *hosts=[NSMutableArray array];
    for (NSDictionary *item in items) {
        NSString *host=item[(id)kSecAttrAccount];
        if ([host isKindOfClass:NSString.class]) [hosts addObject:host];
    }
    return [hosts sortedArrayUsingSelector:@selector(compare:)];
}
NSDictionary *PRReadProfile(NSString *host) {
    if (!host.length) return nil;
    NSMutableDictionary *lookup=query(host);
    lookup[(id)kSecReturnData]=@YES;
    CFTypeRef blob=NULL;
    if (SecItemCopyMatching((__bridge CFDictionaryRef)lookup,&blob)!=errSecSuccess) return nil;
    NSData *data=CFBridgingRelease(blob);
    id p=[NSPropertyListSerialization propertyListWithData:data options:0 format:NULL error:NULL];
    if (![p isKindOfClass:NSDictionary.class]) return nil;
    for (NSString *key in @[@"uid",@"server.pem",@"mac.key",@"mac.crt"])
        if (![p[key] isKindOfClass:NSString.class] || ![p[key] length]) return nil;
    return p;
}
BOOL PRSaveProfile(NSString *host,NSDictionary *profile) {
    if (!host.length) return NO;
    NSData *data=[NSPropertyListSerialization dataWithPropertyList:profile format:NSPropertyListBinaryFormat_v1_0 options:0 error:NULL];
    if (!data) return NO;
    NSMutableDictionary *add=query(host);
    // Never discard an existing pairing on a failed write or a race with another window.
    add[(id)kSecValueData]=data;
    add[(id)kSecAttrAccessible]=(id)kSecAttrAccessibleWhenUnlockedThisDeviceOnly;
    return SecItemAdd((__bridge CFDictionaryRef)add,NULL)==errSecSuccess;
}
BOOL PRForgetProfile(NSString *host) {
    if (!host.length) return NO;
    OSStatus result=SecItemDelete((__bridge CFDictionaryRef)query(host));
    return result==errSecSuccess || result==errSecItemNotFound;
}

// The streaming server returns a small XML tree. Keep the same accessors as
// the Mac control layer without requiring NSXMLDocument on iOS.
@interface PRNode ()
@property(nonatomic, copy) NSString *name;
@property(nonatomic, copy) NSDictionary *attrs;
@property(nonatomic, strong) NSMutableArray<PRNode *> *children;
@end
@interface PRReader : NSObject <NSXMLParserDelegate>
@property(nonatomic, strong) PRNode *root;
@property(nonatomic, strong) NSMutableArray<PRNode *> *stack;
@property(nonatomic) NSUInteger count,bytes;
@end
@implementation PRReader
- (void)parser:(NSXMLParser *)p didStartElement:(NSString *)name namespaceURI:(NSString *)ns
        qualifiedName:(NSString *)q attributes:(NSDictionary *)attrs {
    if (_stack.count>=12 || ++_count>512) { [p abortParsing]; return; }
    PRNode *item=[PRNode new];
    item.name=name;
    item.attrs=attrs;
    item.children=[NSMutableArray array];
    item.stringValue=@"";
    if (!_stack.count) _root=item;
    else [_stack.lastObject.children addObject:item];
    [_stack addObject:item];
}
- (void)parser:(NSXMLParser *)p foundCharacters:(NSString *)s {
    _bytes+=s.length;
    if (_bytes>65536) { [p abortParsing]; return; }
    PRNode *node=_stack.lastObject;
    node.stringValue=[node.stringValue stringByAppendingString:s];
}
- (void)parser:(NSXMLParser *)p didEndElement:(NSString *)n namespaceURI:(NSString *)ns qualifiedName:(NSString *)q {
    [_stack removeLastObject];
}
@end
@implementation PRNode
+ (PRNode *)parse:(NSData *)data {
    if (!data.length || data.length>131072) return nil;
    // RM10 control replies are UTF-8 and do not use a DTD.
    NSString *xml=[[NSString alloc] initWithData:data encoding:NSUTF8StringEncoding];
    if (!xml || [xml containsString:@"<!DOCTYPE"] ||
        [xml rangeOfString:[NSString stringWithFormat:@"%C",(unichar)0]].location!=NSNotFound) return nil;
    NSXMLParser *parser=[[NSXMLParser alloc] initWithData:data];
    parser.shouldResolveExternalEntities=NO;
    PRReader *reader=[PRReader new];
    reader.stack=[NSMutableArray array];
    parser.delegate=reader;
    return [parser parse] && !reader.stack.count ? reader.root : nil;
}
- (NSArray<PRNode *> *)elementsForName:(NSString *)name {
    NSMutableArray *a=[NSMutableArray array];
    for (PRNode *n in _children) if ([n.name isEqual:name]) [a addObject:n];
    return a;
}
- (PRNode *)attributeForName:(NSString *)name {
    if (!_attrs[name]) return nil;
    PRNode *n=[PRNode new]; n.stringValue=_attrs[name]; return n;
}
@end
