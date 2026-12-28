// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#import <Foundation/Foundation.h>
#import <Security/Security.h>
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <libproc.h>
#include <mach/message.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

// The client executable and the UI are siblings inside the same signed
// bundle. Verify both directions before sending arguments or image bytes.
enum { PZRequestLimit=64*1024, PZReplyLimit=8*1024*1024 };
static inline NSString *PZAgentDirectory(void) {
#if PZ_AGENT_FIXTURE
    return NSProcessInfo.processInfo.environment[@"PZ_TEST_ROOT"];
#else
    return [NSHomeDirectory() stringByAppendingPathComponent:@"Library/Application Support/Prizma/MCP"];
#endif
}
static inline BOOL PZLocalAddress(struct sockaddr_un *addr,BOOL create) {
    NSString *directory=PZAgentDirectory();
    if (!directory.isAbsolutePath) return NO;
    if (create && ![NSFileManager.defaultManager createDirectoryAtPath:directory withIntermediateDirectories:YES
        attributes:@{NSFilePosixPermissions:@0700} error:NULL]) return NO;
    struct stat st;
    if (lstat(directory.fileSystemRepresentation,&st) || !S_ISDIR(st.st_mode) ||
        st.st_uid!=geteuid() || (st.st_mode&077)) return NO;
    NSString *socketPath=[directory stringByAppendingPathComponent:@"session.sock"];
    *addr=(struct sockaddr_un){.sun_family=AF_UNIX,.sun_len=sizeof(*addr)};
    return [socketPath getFileSystemRepresentation:addr->sun_path maxLength:sizeof(addr->sun_path)];
}
static inline void PZLocalOptions(int fd,int seconds) {
    int yes=1;
    struct timeval timeout={.tv_sec=seconds};
    fcntl(fd,F_SETFD,FD_CLOEXEC);
    setsockopt(fd,SOL_SOCKET,SO_NOSIGPIPE,&yes,sizeof(yes));
    setsockopt(fd,SOL_SOCKET,SO_SNDTIMEO,&timeout,sizeof(timeout));
    setsockopt(fd,SOL_SOCKET,SO_RCVTIMEO,&timeout,sizeof(timeout));
}
static inline pid_t PZVerifiedPeer(int fd,NSString *expected) {
    uid_t uid; gid_t gid;
    pid_t pid=0;
    socklen_t n=sizeof(pid);
    char path[PROC_PIDPATHINFO_MAXSIZE];
    if (!expected.length || getpeereid(fd,&uid,&gid) || uid!=geteuid() ||
        getsockopt(fd,SOL_LOCAL,LOCAL_PEERPID,&pid,&n) || pid<=1 ||
        proc_pidpath(pid,path,sizeof(path))<=0) return 0;
    // Foundation may present /private/var as /var. Compare canonical
    // filesystem paths on both sides before checking the signed code.
    char expectedPath[PATH_MAX],actualPath[PATH_MAX];
    if (!realpath(expected.fileSystemRepresentation,expectedPath) ||
        !realpath(path,actualPath) || strcmp(expectedPath,actualPath)) return 0;
    NSString *resolved=[NSString stringWithUTF8String:expectedPath];
    if (!resolved) return 0;
    SecCodeRef peer=NULL;
    SecStaticCodeRef file=NULL,live=NULL;
    CFDictionaryRef a=NULL,b=NULL;
    // Bind the signature to the process that opened this connection,
    // not simply to a PID which might already have been reused.
    audit_token_t token={0};
    n=sizeof(token);
    if (getsockopt(fd,SOL_LOCAL,LOCAL_PEERTOKEN,&token,&n) || n!=sizeof(token)) return 0;
    NSData *audit=[NSData dataWithBytes:&token length:sizeof(token)];
    NSDictionary *attributes=@{(__bridge id)kSecGuestAttributeAudit:audit};
    BOOL ok=SecCodeCopyGuestWithAttributes(NULL,(__bridge CFDictionaryRef)attributes,kSecCSDefaultFlags,&peer)==errSecSuccess &&
        SecCodeCheckValidity(peer,kSecCSDefaultFlags,NULL)==errSecSuccess &&
        SecCodeCopyStaticCode(peer,kSecCSDefaultFlags,&live)==errSecSuccess &&
        SecStaticCodeCreateWithPath((__bridge CFURLRef)[NSURL fileURLWithPath:resolved],kSecCSDefaultFlags,&file)==errSecSuccess &&
        SecCodeCopySigningInformation(file,kSecCSSigningInformation,&a)==errSecSuccess &&
        SecCodeCopySigningInformation(live,kSecCSSigningInformation,&b)==errSecSuccess;
    if (ok) {
        NSData *x=(__bridge NSData *)CFDictionaryGetValue(a,kSecCodeInfoUnique);
        NSData *y=(__bridge NSData *)CFDictionaryGetValue(b,kSecCodeInfoUnique);
        ok=x.length && [x isEqualToData:y];
    }
    if (a) CFRelease(a);
    if (b) CFRelease(b);
    if (live) CFRelease(live);
    if (peer) CFRelease(peer);
    if (file) CFRelease(file);
    return ok ? pid : 0;
}
static inline BOOL PZTransfer(int fd,void *p,size_t size,BOOL writing) {
    size_t pos=0;
    while (pos<size) {
        ssize_t n=writing ? write(fd,(char *)p+pos,size-pos) : read(fd,(char *)p+pos,size-pos);
        if (n<0 && errno==EINTR) continue;
        if (n<=0) return NO;
        pos+=(size_t)n;
    }
    return YES;
}
static inline BOOL PZWriteObject(int fd,NSDictionary *obj,uint32_t cap) {
    NSData *bytes=[NSJSONSerialization dataWithJSONObject:obj options:0 error:NULL];
    if (!bytes.length || bytes.length>cap) return NO;
    uint32_t len=htonl((uint32_t)bytes.length);
    return PZTransfer(fd,&len,4,YES) && PZTransfer(fd,(void *)bytes.bytes,bytes.length,YES);
}
static inline NSDictionary *PZReadObject(int fd,uint32_t cap) {
    uint32_t len;
    if (!PZTransfer(fd,&len,4,NO)) return nil;
    len=ntohl(len);
    if (!len || len>cap) return nil;
    NSMutableData *data=[NSMutableData dataWithLength:len];
    if (!PZTransfer(fd,data.mutableBytes,len,NO)) return nil;
    id msg=[NSJSONSerialization JSONObjectWithData:data options:0 error:NULL];
    return [msg isKindOfClass:NSDictionary.class] ? msg : nil;
}
