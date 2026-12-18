// SPDX-License-Identifier: GPL-3.0-or-later
#import "Native.h"
#import <Security/Security.h>
#include <arpa/inet.h>
#include <openssl/pem.h>
#include <openssl/rand.h>

static NSString *hex(const unsigned char *bytes,int n) {
    NSMutableString *s=[NSMutableString string];
    for (int i=0;i<n;i++) [s appendFormat:@"%02x",bytes[i]];
    return s;
}
#if TARGET_OS_IOS
#import "../prizma-ios/MobileProfile.h"
#else
static NSString *readPEM(NSString *dir,NSString *name) {
    NSString *p=[dir stringByAppendingPathComponent:name];
    return [NSString stringWithContentsOfFile:p encoding:NSASCIIStringEncoding error:NULL];
}
#endif
static NSData *certDER(NSString *pem) {
    if (!pem.length) return nil;
    BIO *src=BIO_new_mem_buf(pem.UTF8String,-1);
    X509 *x=src ? PEM_read_bio_X509(src,NULL,NULL,NULL) : NULL;
    BIO_free(src);
    if (!x) return nil;
    unsigned char *raw=NULL;
    int len=i2d_X509(x,&raw);
    NSData *result=len>0 ? [NSData dataWithBytes:raw length:len] : nil;
    OPENSSL_free(raw);
    X509_free(x);
    return result;
}
static NSURLCredential *clientCredential(NSString *cert,NSString *key) {
    NSData *der=certDER(cert);
    if (!der || !key.length) return nil;
    BIO *input=BIO_new_mem_buf(key.UTF8String,-1);
    EVP_PKEY *p=input ? PEM_read_bio_PrivateKey(input,NULL,NULL,NULL) : NULL;
    BIO_free(input);
    if (!p) return nil;
    unsigned char *raw=NULL;
    int len=i2d_PrivateKey(p,&raw);
    EVP_PKEY_free(p);
    if (len<=0) return nil;
    NSData *data=[NSData dataWithBytes:raw length:len];
    OPENSSL_clear_free(raw,len);
    NSDictionary *attrs=@{(id)kSecAttrKeyClass:(id)kSecAttrKeyClassPrivate,
                          (id)kSecAttrKeyType:(id)kSecAttrKeyTypeRSA};
    SecKeyRef sk=SecKeyCreateWithData((__bridge CFDataRef)data,(__bridge CFDictionaryRef)attrs,NULL);
    SecCertificateRef sc=SecCertificateCreateWithData(NULL,(__bridge CFDataRef)der);
    SecIdentityRef ident=sk && sc ? SecIdentityCreate(NULL,sc,sk) : NULL;
    NSURLCredential *result=ident ? [NSURLCredential credentialWithIdentity:ident certificates:nil
                                            persistence:NSURLCredentialPersistenceNone] : nil;
    if (ident) CFRelease(ident);
    if (sk) CFRelease(sk);
    if (sc) CFRelease(sc);
    return result;
}
static NSString *pemString(BIO *out) {
    char *ptr=NULL;
    long size=BIO_get_mem_data(out,&ptr);
    return size>0 ? [[NSString alloc] initWithBytes:ptr length:size encoding:NSASCIIStringEncoding] : nil;
}
static NSDictionary *newIdentity(void) {
    EVP_PKEY *key=EVP_RSA_gen(2048);
    X509 *cert=X509_new();
    BIO *a=BIO_new(BIO_s_mem()), *b=BIO_new(BIO_s_mem());
    unsigned char uid[8];
    NSDictionary *result=nil;
    if (key && cert && a && b && RAND_bytes(uid,sizeof(uid))==1 &&
        X509_set_version(cert,2) && ASN1_INTEGER_set(X509_get_serialNumber(cert),1+arc4random_uniform(0x7ffffffe)) &&
        X509_gmtime_adj(X509_getm_notBefore(cert),-3600) &&
        X509_gmtime_adj(X509_getm_notAfter(cert),10L*365*86400) &&
        X509_set_pubkey(cert,key) && X509_NAME_add_entry_by_txt(X509_get_subject_name(cert),"CN",
            MBSTRING_ASC,(const unsigned char *)"Prizma",-1,-1,0) &&
        X509_set_issuer_name(cert,X509_get_subject_name(cert)) && X509_sign(cert,key,EVP_sha256())>0 &&
        PEM_write_bio_X509(a,cert) && PEM_write_bio_PrivateKey(b,key,NULL,NULL,0,NULL,NULL)) {
        result=@{@"uid":hex(uid,sizeof(uid)),@"mac.crt":pemString(a),@"mac.key":pemString(b)};
    }
    BIO_free(a); BIO_free(b); X509_free(cert); EVP_PKEY_free(key);
    return result;
}

// A separate delegate for each exchange. No redirects, shared cookies, cached
// responses, credentials or trust exceptions. Pin the complete leaf DER.
@interface Exchange : NSObject <NSURLSessionTaskDelegate>
@property(nonatomic,strong) NSData *pin;
@property(nonatomic,strong) NSURLCredential *client;
@end
@implementation Exchange
- (void)URLSession:(NSURLSession *)session task:(NSURLSessionTask *)task
    willPerformHTTPRedirection:(NSHTTPURLResponse *)response newRequest:(NSURLRequest *)request
    completionHandler:(void (^)(NSURLRequest *))done { done(nil); }
- (void)URLSession:(NSURLSession *)session didReceiveChallenge:(NSURLAuthenticationChallenge *)c
    completionHandler:(void (^)(NSURLSessionAuthChallengeDisposition,NSURLCredential *))done {
    NSString *method=c.protectionSpace.authenticationMethod;
    NSURLCredential *result=nil;
    if (_pin && [method isEqual:NSURLAuthenticationMethodServerTrust]) {
        SecTrustRef trust=c.protectionSpace.serverTrust;
        NSArray *chain=trust ? CFBridgingRelease(SecTrustCopyCertificateChain(trust)) : nil;
        NSData *leaf=chain.count ? CFBridgingRelease(SecCertificateCopyData((__bridge SecCertificateRef)chain.firstObject)) : nil;
        if (trust && leaf && [_pin isEqual:leaf]) result=[NSURLCredential credentialForTrust:trust];
    } else if (_pin && [method isEqual:NSURLAuthenticationMethodClientCertificate]) result=_client;
    done(result ? NSURLSessionAuthChallengeUseCredential : NSURLSessionAuthChallengeCancelAuthenticationChallenge,result);
}
@end

#if !TARGET_OS_IOS
typedef NSXMLElement PRNode;
#endif
static NSString *value(PRNode *elem,NSString *name) {
    return [[elem elementsForName:name].firstObject stringValue];
}
@implementation Control {
    NSString *_host,*_dir,*_uid,*_server;
    NSURLCredential *_identity;
    BOOL _ownsLaunch;
}
+ (BOOL)valid:(NSString *)ip {
    struct in_addr addr;
    if (!ip.length || inet_pton(AF_INET,ip.UTF8String,&addr)!=1) return NO;
    uint32_t h=ntohl(addr.s_addr);
    return h>>24==10 || h>>20==0xac1 || h>>16==0xc0a8;
}
- (instancetype)initWithHost:(NSString *)ip {
    if (!(self=[super init]) || ![Control valid:ip]) return nil;
    _host=[ip copy];
#if TARGET_OS_IOS
    NSDictionary *fresh=PRReadProfile(ip);
#else
    NSString *root=NSSearchPathForDirectoriesInDomains(NSApplicationSupportDirectory,NSUserDomainMask,YES).firstObject;
    _dir=[[root stringByAppendingPathComponent:@"Prizma"] stringByAppendingPathComponent:ip];
    NSString *profile=[NSUserDefaults.standardUserDefaults dictionaryForKey:@"PairedProfiles"][ip];
    NSDictionary *fresh=[NSDictionary dictionaryWithContentsOfFile:[_dir stringByAppendingPathComponent:@"identity.plist"]];
    // Use the already paired certificate in place. Never copy private
    // key material or silently replace an invalid current identity.
    if (!fresh && ![NSFileManager.defaultManager fileExistsAtPath:[_dir stringByAppendingPathComponent:@"identity.plist"]]) {
        NSString *legacy=[[root stringByAppendingPathComponent:@"Rackside Native"] stringByAppendingPathComponent:ip];
        fresh=[NSDictionary dictionaryWithContentsOfFile:[legacy stringByAppendingPathComponent:@"identity.plist"]];
    }
#endif
    if (fresh) {
        _server=fresh[@"server.pem"];
        _uid=fresh[@"uid"];
        _identity=clientCredential(fresh[@"mac.crt"],fresh[@"mac.key"]);
    }
#if !TARGET_OS_IOS
    else if (profile.isAbsolutePath) {
        _server=readPEM(profile,@"server.pem");
        _uid=readPEM(profile,@"uid");
        _identity=clientCredential(readPEM(profile,@"mac.crt"),readPEM(profile,@"mac.key"));
    }
#endif
    return self;
}
- (BOOL)paired { return _uid.length && _identity && _server.length; }
- (NSData *)get:(NSString *)path server:(NSString *)pem {
    Exchange *d=[Exchange new];
    d.pin=certDER(pem);
    d.client=_identity;
    if (pem && (!d.pin || !d.client)) { _problem=@"Не удалось прочитать сертификат"; return nil; }
    NSURL *url=[NSURL URLWithString:[NSString stringWithFormat:@"%@://%@:%d%@",
        pem?@"https":@"http",_host,pem?47984:47989,path]];
    if (!url) return nil;
    NSURLSessionConfiguration *cfg=NSURLSessionConfiguration.ephemeralSessionConfiguration;
    cfg.URLCache=nil;
    cfg.URLCredentialStorage=nil;
    cfg.HTTPCookieStorage=nil;
    cfg.timeoutIntervalForRequest=8;
    cfg.timeoutIntervalForResource=12;
    NSURLSession *session=[NSURLSession sessionWithConfiguration:cfg delegate:d delegateQueue:nil];
    dispatch_semaphore_t done=dispatch_semaphore_create(0);
    __block NSData *result=nil;
    __block NSInteger code=0;
    NSURLSessionDataTask *task=[session dataTaskWithURL:url completionHandler:^(NSData *data,NSURLResponse *r,NSError *err){
        code=err ? err.code : [(NSHTTPURLResponse *)r statusCode];
        if (!err && code==200 && data.length<=1048576) result=data;
        dispatch_semaphore_signal(done);
    }];
    [task resume];
    dispatch_semaphore_wait(done,DISPATCH_TIME_FOREVER);
    [session finishTasksAndInvalidate];
    _transientFailure=!result && (code==NSURLErrorTimedOut || code==NSURLErrorCannotConnectToHost ||
        code==NSURLErrorNetworkConnectionLost || code==NSURLErrorNotConnectedToInternet ||
        code==NSURLErrorCannotFindHost || code==NSURLErrorDNSLookupFailed);
    if (!result && code==NSURLErrorTimedOut)
        _problem=@"Истекло время ожидания. Проверьте доступ к RM10 в настройках устройства или сетевом фильтре и повторите попытку.";
    else if (!result) _problem=[NSString stringWithFormat:@"Ошибка соединения (%ld). Проверьте сеть и сопряжение.",(long)code];
    return result;
}
- (BOOL)pair:(NSString *)pin {
    if (self.paired || pin.length!=4) return NO;
    NSDictionary *keys=newIdentity();
    _uid=keys[@"uid"];
    _identity=clientCredential(keys[@"mac.crt"],keys[@"mac.key"]);
    if (!_identity) return NO;
    PAIRING_CONFIG cfg={pin.UTF8String,[keys[@"mac.crt"] UTF8String],[keys[@"mac.key"] UTF8String],
                        _uid.UTF8String,"Prizma",NULL};
    PPAIRING_CONTEXT ctx=LiAllocatePairingContext(&cfg);
    if (!ctx) return NO;
    NSData *prev=nil;
    NSString *verified=nil;
    BOOL success=NO;
    for (int i=0;i<12;i++) {
        PHTTP_REQUEST_DATA q=NULL;
        int status=LiNextPairingStep(ctx,&q,prev.bytes,prev.length);
        if (status==LI_PS_OK && verified) { success=YES; break; }
        if (status!=LI_PS_SEND_REQ || !q) break;
        NSString *path=[NSString stringWithFormat:@"%s?%s",q->path,q->query ?: ""];
        NSString *pem=q->useHttps && q->unverifiedCertPem ? @(q->unverifiedCertPem) : nil;
        prev=(q->useHttps && !pem) || q->postBody ? nil : [self get:path server:pem];
        if (prev && pem) verified=pem;
        LiFreeHttpRequestData(q);
    }
    LiFreePairingContext(ctx);
    if (!success) { if (!_problem) _problem=@"Сопряжение не удалось. Проверьте PIN на RM10."; return NO; }
    NSMutableDictionary *all=keys.mutableCopy;
    all[@"server.pem"]=verified;
#if TARGET_OS_IOS
    if (!PRSaveProfile(_host,all)) {
#else
    NSString *file=[_dir stringByAppendingPathComponent:@"identity.plist"];
    if (![NSFileManager.defaultManager createDirectoryAtPath:_dir withIntermediateDirectories:YES
            attributes:@{NSFilePosixPermissions:@0700} error:NULL] || ![all writeToFile:file atomically:YES]) {
#endif
        _problem=@"Не удалось сохранить локальный профиль"; return NO;
    }
    _server=verified;
    return YES;
}
- (PRNode *)call:(NSString *)method extra:(NSString *)args {
    if (!self.paired) return nil;
    NSString *path=[NSString stringWithFormat:@"/%@?uniqueid=%@&uuid=%@%@",method,_uid,NSUUID.UUID.UUIDString,args];
    NSData *data=[self get:path server:_server];
    if (!data) return nil;
#if TARGET_OS_IOS
    PRNode *root=[PRNode parse:data];
#else
    NSXMLDocument *doc=[[NSXMLDocument alloc] initWithData:data options:NSXMLNodeLoadExternalEntitiesNever error:NULL];
    PRNode *root=doc.rootElement;
#endif
    NSString *status=[root attributeForName:@"status_code"].stringValue;
    if (!root || (status && ![status isEqual:@"200"])) {
        _problem=@"RM10 отклонил запрос. Проверьте сопряжение."; return nil;
    }
    return root;
}
- (BOOL)check {
    PRNode *info=[self call:@"serverinfo" extra:@""];
    if (!info) return NO;
    _occupied=![value(info,@"currentgame") isEqual:@"0"] || ![value(info,@"state") hasSuffix:@"_FREE"];
    PRNode *apps=[self call:@"applist" extra:@""];
    for (PRNode *app in [apps elementsForName:@"App"])
        if ([value(app,@"AppTitle") isEqual:@"RM10 HDMI"]) return YES;
    return NO;
}
- (NSDictionary *)launchMode:(NSString *)mode mbps:(unsigned)rate {
    CGSize requested=RNSize(RNResolution(mode));
    PRNode *info=[self call:@"serverinfo" extra:@""];
    if (!info) return nil;
    if (![value(info,@"currentgame") isEqual:@"0"] || ![value(info,@"state") hasSuffix:@"_FREE"]) {
        _occupied=YES; _problem=@"RM10 занят другим сеансом"; return nil;
    }
    PRNode *apps=[self call:@"applist" extra:@""];
    int app=0;
    for (PRNode *a in [apps elementsForName:@"App"])
        if ([value(a,@"AppTitle") isEqual:@"RM10 HDMI"]) app=value(a,@"ID").intValue;
    if (!app) { if (!_problem) _problem=@"Нет приложения RM10 HDMI"; return nil; }
    unsigned char key[16];
    if (RAND_bytes(key,sizeof(key))!=1) return nil;
    unsigned kid=arc4random_uniform(1u<<30);
    NSString *params=[NSString stringWithFormat:@"&appid=%d&mode=%dx%dx%d&additionalStates=1&sops=0&rikey=%@&rikeyid=%u&localAudioPlayMode=0&surroundAudioInfo=196610&corever=1",app,(int)requested.width,(int)requested.height,RNWireFPS,hex(key,16),kid];
    if (self.wantsAudio) params=[params stringByAppendingString:@"&prizmaaudio=1"];
    PRNode *reply=[self call:@"launch" extra:params];
    if (!reply) return nil;
    _ownsLaunch=YES;
    NSString *url=value(reply,@"sessionUrl0");
    if (![url hasPrefix:@"rtsp"]) { _problem=@"RM10 не вернул адрес RTSP"; return nil; }
    return @{@"width":@((int)requested.width),@"height":@((int)requested.height),
             @"mbps":@(RNMbps(rate)),@"audio":@(self.wantsAudio),@"host":_host,@"key":[[NSData dataWithBytes:key length:16] base64EncodedStringWithOptions:0],
             @"kid":@(kid),@"url":url,@"version":value(info,@"appversion") ?: @"",
             @"gfe":value(info,@"GfeVersion") ?: @"",@"modes":@(value(info,@"ServerCodecModeSupport").intValue)};
}
- (void)close {
    if (_ownsLaunch) {
        _ownsLaunch=NO;
        [self call:@"cancel" extra:@""];
    }
}
@end
