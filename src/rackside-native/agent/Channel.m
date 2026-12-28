// SPDX-License-Identifier: GPL-3.0-or-later
#import "Channel.h"
#import "Local.h"
#import "Tools.h"
#include <sys/file.h>

@implementation PZChannel {
    dispatch_source_t _source;
    int _lock;
    NSString *_path;
    PZCall _handler;
}

static BOOL alive(int fd) {
    char byte;
    ssize_t n=recv(fd,&byte,1,MSG_DONTWAIT|MSG_PEEK);
    return n<0 && (errno==EAGAIN || errno==EWOULDBLOCK);
}
static void serve(int fd,PZChannel * __weak weakChannel,NSString *helper) {
    @autoreleasepool {
        PZLocalOptions(fd,2);
        pid_t pid=PZVerifiedPeer(fd,helper);
        if (!pid) return;
        NSDictionary *data=PZReadObject(fd,PZRequestLimit);
        NSString *instance=data[@"instance"];
        if (![instance isKindOfClass:NSString.class] || instance.length!=36 ||
            ![[NSUUID alloc] initWithUUIDString:instance] || !PZValidCall(data[@"name"],data[@"args"])) return;
        dispatch_semaphore_t finished=dispatch_semaphore_create(0);
        NSObject *guard=[NSObject new];
        __block BOOL ended=NO;
        __block NSDictionary *answer=nil;
        PZConnected connected=^BOOL{
            @synchronized(guard) { return !ended && alive(fd); }
        };
        PZReply reply=^(NSDictionary *body) {
            @synchronized(guard) {
                if (ended) return;
                ended=YES;
                answer=body;
            }
            dispatch_semaphore_signal(finished);
        };
        dispatch_async(dispatch_get_main_queue(),^{
            PZChannel *channel=weakChannel;
            if (!channel || !channel->_handler || !connected()) { reply(nil); return; }
            channel->_handler(pid,instance,data[@"name"],data[@"args"],connected,reply);
        });
        long timeout=dispatch_semaphore_wait(finished,dispatch_time(DISPATCH_TIME_NOW,13*NSEC_PER_SEC));
        @synchronized(guard) { ended=YES; }
        if (!timeout && answer) PZWriteObject(fd,answer,PZReplyLimit);
    }
}
- (instancetype)initWithHandler:(PZCall)handler {
    if (!(self=[super init])) return nil;
    _lock=-1;
    struct sockaddr_un address;
    if (!PZLocalAddress(&address,YES)) return nil;
    NSString *directory=PZAgentDirectory();
    NSString *lockPath=[directory stringByAppendingPathComponent:@"owner.lock"];
    _lock=open(lockPath.fileSystemRepresentation,O_CREAT|O_RDWR|O_CLOEXEC|O_NOFOLLOW,0600);
    if (_lock<0 || flock(_lock,LOCK_EX|LOCK_NB)) return nil;
    struct stat st;
    if (!lstat(address.sun_path,&st)) {
        if (!S_ISSOCK(st.st_mode) || st.st_uid!=geteuid() || unlink(address.sun_path)) return nil;
    } else if (errno!=ENOENT) return nil;
    int listener=socket(AF_UNIX,SOCK_STREAM,0);
    if (listener<0) return nil;
    PZLocalOptions(listener,1);
    if (bind(listener,(struct sockaddr *)&address,sizeof(address))) { close(listener);return nil; }
    _path=[NSString stringWithUTF8String:address.sun_path];
    if (chmod(address.sun_path,0600) || listen(listener,4) || fcntl(listener,F_SETFL,O_NONBLOCK)<0) {
        close(listener); return nil;
    }
    _handler=[handler copy];
    __weak PZChannel *weak=self;
    NSString *helper=[NSBundle.mainBundle.bundlePath stringByAppendingPathComponent:@"Contents/Helpers/prizma-mcp"];
    dispatch_queue_t queue=dispatch_queue_create("Prizma.MCP.accept",DISPATCH_QUEUE_SERIAL);
    dispatch_semaphore_t capacity=dispatch_semaphore_create(4);
    _source=dispatch_source_create(DISPATCH_SOURCE_TYPE_READ,(uintptr_t)listener,0,queue);
    dispatch_source_set_event_handler(_source,^{
        int peer=accept(listener,NULL,NULL);
        if (peer<0) return;
        if (dispatch_semaphore_wait(capacity,DISPATCH_TIME_NOW)) { close(peer);return; }
        if (fcntl(peer,F_SETFL,0)<0) { close(peer);dispatch_semaphore_signal(capacity);return; }
        dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED,0),^{
            serve(peer,weak,helper);
            close(peer);
            dispatch_semaphore_signal(capacity);
        });
    });
    dispatch_source_set_cancel_handler(_source,^{ close(listener); });
    dispatch_resume(_source);
    return self;
}
- (void)stop {
    _handler=nil;
    if (_source) {dispatch_source_cancel(_source); _source=nil;}
    if (_path) {unlink(_path.fileSystemRepresentation);_path=nil;}
    if (_lock>=0) {close(_lock);_lock=-1;}
}
- (void)dealloc { [self stop]; }
@end
