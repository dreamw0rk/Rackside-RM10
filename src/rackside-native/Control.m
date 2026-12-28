// SPDX-License-Identifier: GPL-3.0-or-later
#import "Native.h"
#import <Security/Security.h>
#include <arpa/inet.h>
#include <sys/stat.h>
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
@property(atomic) BOOL pinMismatch;
#if !TARGET_OS_IOS
@property(atomic) NSUInteger startupTask;
@property(atomic) unsigned stage;
#endif
@end
@implementation Exchange
#if !TARGET_OS_IOS
- (void)URLSession:(NSURLSession *)session task:(NSURLSessionTask *)task
    didFinishCollectingMetrics:(NSURLSessionTaskMetrics *)metrics {
    if (!self.startupTask || self.startupTask!=task.taskIdentifier) return;
    NSURLSessionTaskTransactionMetrics *m=metrics.transactionMetrics.lastObject;
    // Retain only a stage number. The task URL and credentials are private.
    if (m.requestStartDate || m.secureConnectionEndDate) self.stage=3;
    else if (m.secureConnectionStartDate) self.stage=2;
    else if (m.connectStartDate && !self.stage) self.stage=1;
}
#endif
- (void)URLSession:(NSURLSession *)session task:(NSURLSessionTask *)task
    willPerformHTTPRedirection:(NSHTTPURLResponse *)response newRequest:(NSURLRequest *)request
    completionHandler:(void (^)(NSURLRequest *))done { done(nil); }
- (void)URLSession:(NSURLSession *)session didReceiveChallenge:(NSURLAuthenticationChallenge *)c
    completionHandler:(void (^)(NSURLSessionAuthChallengeDisposition,NSURLCredential *))done {
    NSString *method=c.protectionSpace.authenticationMethod;
    NSURLCredential *result=nil;
#if !TARGET_OS_IOS
    if (self.startupTask) self.stage=2;
#endif
    if (_pin && [method isEqual:NSURLAuthenticationMethodServerTrust]) {
        SecTrustRef trust=c.protectionSpace.serverTrust;
        NSArray *chain=trust ? CFBridgingRelease(SecTrustCopyCertificateChain(trust)) : nil;
        NSData *leaf=chain.count ? CFBridgingRelease(SecCertificateCopyData((__bridge SecCertificateRef)chain.firstObject)) : nil;
        if (trust && leaf && [_pin isEqual:leaf]) result=[NSURLCredential credentialForTrust:trust];
        else if (leaf) self.pinMismatch=YES;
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
    NSString *_host,*_dir,*_uid,*_server,*_sessionServer;
    NSURLCredential *_identity;
    NSURLSession *_session;
    Exchange *_sessionExchange;
    BOOL _ownsLaunch;
#if !TARGET_OS_IOS
    NSURLSessionDataTask *_pendingRead;
    BOOL _didRetry;
    atomic_bool _aborted;
    unsigned _stage;
#endif
}
- (void)dealloc {
    [_session invalidateAndCancel];
}
+ (BOOL)valid:(NSString *)ip {
    return RNLocalIPv4(ip);
}
- (instancetype)initWithHost:(NSString *)ip {
#if !TARGET_OS_IOS
    return [self initWithHost:ip identityDirectory:nil];
}
- (instancetype)initWithHost:(NSString *)ip identityDirectory:(NSString *)directory {
#endif
    if (!(self=[super init]) || ![Control valid:ip]) return nil;
    _host=[ip copy];
#if !TARGET_OS_IOS
    atomic_init(&_aborted,false);
#endif
#if TARGET_OS_IOS
    NSDictionary *fresh=PRReadProfile(ip);
#else
    NSString *root=NSSearchPathForDirectoriesInDomains(NSApplicationSupportDirectory,NSUserDomainMask,YES).firstObject;
    _dir=directory ?: [[root stringByAppendingPathComponent:@"Prizma"] stringByAppendingPathComponent:ip];
    NSString *profile=directory ? nil : [NSUserDefaults.standardUserDefaults dictionaryForKey:@"PairedProfiles"][ip];
    NSDictionary *fresh=[NSDictionary dictionaryWithContentsOfFile:[_dir stringByAppendingPathComponent:@"identity.plist"]];
    // Use the already paired certificate in place. Never copy private
    // key material or silently replace an invalid current identity.
    if (!directory && !fresh && ![NSFileManager.defaultManager fileExistsAtPath:[_dir stringByAppendingPathComponent:@"identity.plist"]]) {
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
#if !TARGET_OS_IOS
- (void)cancelStartup {
    atomic_store(&_aborted,true);
    @synchronized(self) { [_pendingRead cancel]; }
}
static NSString *RNRequestStage(NSString *operation,unsigned stage) {
    NSString *what=[operation isEqual:@"applist"] ? @"Список приложений" :
        [operation isEqual:@"launch"] ? @"Запуск видео" : @"Проверка RM10";
    NSString *where=stage==1 ? @"соединение" : stage==2 ? @"согласование TLS" :
        stage==3 ? @"ответ устройства" : @"ответ по TCP 47984";
    return [NSString stringWithFormat:@"%@ · тайм-аут (%@). Проверьте сеть и доступ Prizma к RM10.",what,where];
}
#endif
- (NSData *)request:(NSString *)method path:(NSString *)path server:(NSString *)pem
    timeout:(NSTimeInterval)timeout httpStatus:(NSInteger *)outStatus
    cancelOnStop:(BOOL)cancelOnStop rawError:(BOOL)rawError {
    BOOL reuse=pem && _server && [_server isEqual:pem] && _identity && timeout<=12;
    NSURL *url=[NSURL URLWithString:[NSString stringWithFormat:@"%@://%@:%d%@",
        pem?@"https":@"http",_host,pem?47984:47989,path]];
    if (!url) { if (outStatus) *outStatus=0; return nil; }
    NSURLSession *session=nil;
    Exchange *ex=nil;
    if (reuse) {
        if (!_session || ![_sessionServer isEqual:pem]) {
            [_session invalidateAndCancel];
            Exchange *d=[Exchange new];
            d.pin=certDER(pem);
            d.client=_identity;
            if (!d.pin) { _problem=@"Не удалось прочитать сертификат"; if (outStatus) *outStatus=0; return nil; }
            NSURLSessionConfiguration *cfg=NSURLSessionConfiguration.ephemeralSessionConfiguration;
            cfg.URLCache=nil;
            cfg.URLCredentialStorage=nil;
            cfg.HTTPCookieStorage=nil;
            cfg.timeoutIntervalForRequest=8;
            cfg.timeoutIntervalForResource=12;
            _session=[NSURLSession sessionWithConfiguration:cfg delegate:d delegateQueue:nil];
            _sessionServer=[pem copy];
            _sessionExchange=d;
        }
        session=_session;
        ex=_sessionExchange;
    } else {
        Exchange *d=[Exchange new];
        d.pin=certDER(pem);
        d.client=_identity;
        if (pem && (!d.pin || !d.client)) { _problem=@"Не удалось прочитать сертификат"; if (outStatus) *outStatus=0; return nil; }
        NSURLSessionConfiguration *cfg=NSURLSessionConfiguration.ephemeralSessionConfiguration;
        cfg.URLCache=nil;
        cfg.URLCredentialStorage=nil;
        cfg.HTTPCookieStorage=nil;
        cfg.timeoutIntervalForRequest=timeout>0 ? timeout : 8;
        cfg.timeoutIntervalForResource=(timeout>0 ? timeout : 8)+4;
        session=[NSURLSession sessionWithConfiguration:cfg delegate:d delegateQueue:nil];
        ex=d;
    }
    ex.pinMismatch=NO;
    NSMutableURLRequest *req=[NSMutableURLRequest requestWithURL:url];
    req.HTTPMethod=method ?: @"GET";
    if (timeout>0) req.timeoutInterval=timeout;
    dispatch_semaphore_t done=dispatch_semaphore_create(0);
    __block NSData *result=nil;
    __block NSInteger code=0;
    NSURLSessionDataTask *task=[session dataTaskWithRequest:req completionHandler:^(NSData *data,NSURLResponse *r,NSError *err){
        code=err ? err.code : [(NSHTTPURLResponse *)r statusCode];
        if (!err && data.length<=1048576 && (code==200 || rawError)) result=data;
        dispatch_semaphore_signal(done);
    }];
#if !TARGET_OS_IOS
    BOOL readOnly=_startupMessage && ([path hasPrefix:@"/serverinfo?"] || [path hasPrefix:@"/applist?"]);
    BOOL launching=_startupMessage && [path hasPrefix:@"/launch?"];
    ex.stage=0;
    ex.startupTask=(readOnly || launching) ? task.taskIdentifier : 0;
    if (readOnly) @synchronized(self) { _pendingRead=task; }
    if ((readOnly || launching) && atomic_load(&_aborted)) [task cancel];
    else [task resume];
    if (readOnly) {
        // Keep the sum of the two budgets within the old 12 s resource
        // timeout. Only an explicitly requested, paired read is eligible.
        int64_t limit=(_didRetry ? 8LL : 4LL)*NSEC_PER_SEC;
        if (dispatch_semaphore_wait(done,dispatch_time(DISPATCH_TIME_NOW,limit))) {
            [task cancel];
            dispatch_semaphore_wait(done,DISPATCH_TIME_FOREVER);
            if (code==NSURLErrorCancelled && !atomic_load(&_aborted) && !ex.pinMismatch)
                code=NSURLErrorTimedOut;
        }
        @synchronized(self) { _pendingRead=nil; }
        if (atomic_load(&_aborted)) { result=nil; code=NSURLErrorCancelled; }
    } else
#else
    [task resume];
#endif
    if (cancelOnStop) {
        int64_t limitNS=(int64_t)((timeout>0 ? timeout : 12)+4)*NSEC_PER_SEC;
        int64_t elapsed=0;
        const int64_t slice=250*NSEC_PER_MSEC;
        BOOL finished=NO;
        while (elapsed<limitNS) {
            if (!dispatch_semaphore_wait(done,dispatch_time(DISPATCH_TIME_NOW,slice))) {
                finished=YES;
                break;
            }
            if (atomic_load(&stopping)) break;
            elapsed+=slice;
        }
        if (!finished) {
            [task cancel];
            // Do not race the asynchronous completion's result variables.
            if (!reuse) [session finishTasksAndInvalidate];
            if (outStatus) *outStatus=NSURLErrorCancelled;
            _transientFailure=NO;
            _problem=@"Подключение отменено";
            return nil;
        }
    } else {
        dispatch_semaphore_wait(done,DISPATCH_TIME_FOREVER);
    }
#if !TARGET_OS_IOS
    _stage=ex.stage;
    ex.startupTask=0;
#endif
    if (!reuse) [session finishTasksAndInvalidate];
    if (outStatus) *outStatus=code;
    _transientFailure=(code!=200) && (code==NSURLErrorTimedOut || code==NSURLErrorCannotConnectToHost ||
        code==NSURLErrorNetworkConnectionLost || code==NSURLErrorNotConnectedToInternet ||
        code==NSURLErrorCannotFindHost || code==NSURLErrorDNSLookupFailed);
    if (code!=200) {
        if (code==NSURLErrorTimedOut)
            _problem=@"Истекло время ожидания. Проверьте доступ к RM10 в настройках устройства или сетевом фильтре и повторите попытку.";
        else if (code==NSURLErrorCancelled && ex.pinMismatch) {
            _problem=@"Сертификат RM10 изменился. Выберите «Забыть сопряжение» и выполните вход с новым PIN.";
            if (reuse) {
                [_session invalidateAndCancel];
                _session=nil;
                _sessionServer=nil;
                _sessionExchange=nil;
            }
        } else if (code==NSURLErrorCancelled)
            _problem=@"Подключение отменено";
        else
            _problem=[NSString stringWithFormat:@"Ошибка соединения (%ld). Проверьте сеть и сопряжение.",(long)code];
    }
    return result;
}
- (NSData *)get:(NSString *)path server:(NSString *)pem {
    return [self request:@"GET" path:path server:pem timeout:12 httpStatus:NULL cancelOnStop:NO rawError:NO];
}
- (NSDictionary *)rateWithNonce:(uint64_t)nonce kbps:(unsigned)target level:(unsigned)level
    rtt:(int)rtt jitter:(unsigned)jitter gaps:(unsigned)gaps frames:(unsigned)frames
    httpStatus:(NSInteger *)outStatus {
    if (!self.paired || level>2 || (!!target!=!!nonce)) {
        if (outStatus) *outStatus=0;
        return nil;
    }
    NSMutableString *path=[NSMutableString stringWithFormat:@"/rm10/rate?gen=%llu&kbps=%u&level=%u&jitter=%u&gaps=%u&frames=%u",
        (unsigned long long)nonce,target,level,jitter,gaps,frames];
    if (rtt>=0) [path appendFormat:@"&rtt=%d",rtt];
    NSInteger code=0;
    NSData *data=[self request:@"POST" path:path server:_server timeout:4 httpStatus:&code cancelOnStop:NO rawError:NO];
    if (outStatus) *outStatus=code;
    if (code!=200 || !data.length || data.length>4096) return nil;
    id obj=[NSJSONSerialization JSONObjectWithData:data options:0 error:NULL];
    return [obj isKindOfClass:NSDictionary.class] ? obj : nil;
}
- (NSDictionary *)boardRequest:(NSString *)action httpStatus:(NSInteger *)outStatus
    errorText:(NSString **)outError {
    if (!self.paired || !action.length) {
        if (outStatus) *outStatus=0;
        return nil;
    }
    NSString *method=@"GET", *path=nil;
    NSTimeInterval timeout=12;
    if ([action isEqual:@"status"]) {
        path=@"/rm10/board/status";
    } else if ([action isEqual:@"start444"] || [action isEqual:@"start444wide"]) {
        method=@"POST";
        path=[action isEqual:@"start444wide"] ? @"/rm10/board/rgb?mode=wide" : @"/rm10/board/rgb?mode=hd";
        timeout=125;
    } else if ([action hasPrefix:@"video."]) {
        method=@"POST";
        path=[@"/rm10/board/video?action=" stringByAppendingString:action];
        timeout=150;
    } else {
        if (outStatus) *outStatus=400;
        return nil;
    }
    NSInteger code=0;
    NSData *data=[self request:method path:path server:_server timeout:timeout httpStatus:&code cancelOnStop:YES rawError:YES];
    if (outStatus) *outStatus=code;
    NSDictionary *obj=data.length && data.length<=8192 ? [NSJSONSerialization JSONObjectWithData:data options:0 error:NULL] : nil;
    if (![obj isKindOfClass:NSDictionary.class]) obj=nil;
    if (code!=200) {
        if (outError) *outError=[obj[@"error"] isKindOfClass:NSString.class] ? obj[@"error"] : nil;
        return nil;
    }
    return obj;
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
        // Only this request waits for a person to enter the PIN on RM10 (45 s).
        if ((q->useHttps && !pem) || q->postBody) prev=nil;
        else if ([path containsString:@"phrase=getservercert"])
            prev=[self request:@"GET" path:path server:pem timeout:50 httpStatus:NULL cancelOnStop:NO rawError:NO];
        else prev=[self get:path server:pem];
        if (prev && pem) verified=pem;
        LiFreeHttpRequestData(q);
    }
    LiFreePairingContext(ctx);
    if (!success) { if (!_problem) _problem=@"Сопряжение не удалось. Проверьте PIN на RM10."; return NO; }
    NSMutableDictionary *all=keys.mutableCopy;
    all[@"server.pem"]=verified;
#if TARGET_OS_IOS
    if (!PRSaveProfile(_host,all)) {
        _problem=@"Не удалось сохранить локальный профиль"; return NO;
    }
#else
    NSString *file=[_dir stringByAppendingPathComponent:@"identity.plist"];
    if (![NSFileManager.defaultManager createDirectoryAtPath:_dir withIntermediateDirectories:YES
            attributes:@{NSFilePosixPermissions:@0700} error:NULL] || ![all writeToFile:file atomically:YES]) {
        _problem=@"Не удалось сохранить локальный профиль"; return NO;
    }
    chmod(file.fileSystemRepresentation,0600);
#endif
    _server=verified;
    return YES;
}
- (PRNode *)call:(NSString *)method extra:(NSString *)args {
    if (!self.paired) return nil;
    NSString *path=[NSString stringWithFormat:@"/%@?uniqueid=%@&uuid=%@%@",method,_uid,NSUUID.UUID.UUIDString,args];
#if !TARGET_OS_IOS
    NSData *data=nil;
    BOOL safeRead=[method isEqual:@"serverinfo"] || [method isEqual:@"applist"];
    if (_startupMessage && (safeRead || [method isEqual:@"launch"])) {
        NSString *title=[method isEqual:@"serverinfo"] ? @"Проверяю RM10…" :
            [method isEqual:@"applist"] ? @"Проверяю доступность HDMI…" : @"Запускаю видео…";
        if (!atomic_load(&_aborted)) _startupMessage(title,safeRead);
        for (;;) {
            if (atomic_load(&_aborted)) { _problem=@"Подключение отменено"; return nil; }
            NSInteger code=0;
            _problem=nil;
            data=[self request:@"GET" path:path server:_server timeout:12 httpStatus:&code cancelOnStop:NO rawError:NO];
            if (data) break;
            if (atomic_load(&_aborted)) return nil;
            if (code==NSURLErrorTimedOut) _problem=RNRequestStage(method,_stage);
            if (!safeRead || _didRetry || (code!=NSURLErrorTimedOut && code!=NSURLErrorNetworkConnectionLost) ||
                _sessionExchange.pinMismatch) return nil;
            _didRetry=YES;
            [_session invalidateAndCancel];
            _session=nil;
            _sessionExchange=nil;
            _sessionServer=nil;
            _startupMessage([method isEqual:@"applist"] ? @"Повторно запрашиваю список приложений…" : @"Повторяю проверку RM10…",YES);
        }
    } else data=[self get:path server:_server];
#else
    NSData *data=[self get:path server:_server];
#endif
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
    return [self launchMode:mode mbps:rate fps:RNWireFPS];
}
- (NSDictionary *)launchMode:(NSString *)mode mbps:(unsigned)rate fps:(unsigned)fps {
    NSString *resolved=RNResolution(mode);
    CGSize requested=([resolved isEqual:@"auto"] && fps==120) ? CGSizeMake(1920,1080) : RNSize(resolved);
    unsigned wireFPS=RNWireFPSFor(requested,fps);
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
    NSString *params=[NSString stringWithFormat:@"&appid=%d&mode=%dx%dx%d&additionalStates=1&sops=0&rikey=%@&rikeyid=%u&localAudioPlayMode=0&surroundAudioInfo=196610&corever=1",app,(int)requested.width,(int)requested.height,wireFPS,hex(key,16),kid];
    if (self.wantsDetail422) params=[params stringByAppendingString:@"&prizma422=1"];
    if (self.wantsAudio) params=[params stringByAppendingString:@"&prizmaaudio=1"];
    PRNode *reply=[self call:@"launch" extra:params];
    if (!reply) return nil;
    _ownsLaunch=YES;
    NSString *url=value(reply,@"sessionUrl0");
    if (![url hasPrefix:@"rtsp"]) { _problem=@"RM10 не вернул адрес RTSP"; return nil; }
    return @{@"width":@((int)requested.width),@"height":@((int)requested.height),
             @"fps":@(wireFPS),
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
