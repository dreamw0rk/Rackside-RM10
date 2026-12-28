// SPDX-License-Identifier: GPL-3.0-or-later
#import "DeviceProfiles.h"
#include <stdio.h>
#include <sys/stat.h>
#include <sys/resource.h>
#include <unistd.h>
atomic_bool stopping=false;
int main(int argc,char **argv) {
 @autoreleasepool {
    struct stat a,b;
    struct rlimit noCore={0,0};
    if ((argc!=3 && argc!=4) || setrlimit(RLIMIT_CORE,&noCore) ||
        fstat(STDIN_FILENO,&a) || !S_ISFIFO(a.st_mode) ||
        fstat(STDOUT_FILENO,&b) || !S_ISFIFO(b.st_mode)) return 2;
    int seconds=atoi(argv[1]);
    unsigned reqFPS=(unsigned)atoi(argv[2]);
    NSString *mode=(argc==4 && argv[3][0]) ? [NSString stringWithUTF8String:argv[3]] : @"auto";
    if (!mode || seconds<10 || seconds>700 || (reqFPS!=60 && reqFPS!=120)) return 2;
    [NSApplication sharedApplication];
    [NSApp setActivationPolicy:NSApplicationActivationPolicyAccessory];
    [NSApp finishLaunching];
    NSData *data=[NSData dataWithContentsOfFile:[PZSupport() stringByAppendingPathComponent:@"Prizma Admin/device.json"]];
    if (!data) { fprintf(stderr,"RGB probe: missing device.json\n"); return 3; }
    NSString *host=[NSJSONSerialization JSONObjectWithData:data options:0 error:NULL][@"address"];
    NSUserDefaults *prefs=[[NSUserDefaults alloc] initWithSuiteName:@"local.mindw0rk.Prizma.unified"];
    if (![Control valid:host] || !PZUsesOS(prefs,PZSupport(),host)) {
        fprintf(stderr,"RGB probe: invalid host or OS pref disabled\n");
        return 4;
    }
    Control *client=PZControl(host,prefs);
    if (!client.paired) { fprintf(stderr,"RGB probe: client not paired\n"); return 5; }
    client.wantsAudio=NO;
    client.wantsDetail422=YES;
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED,0),^{
        @autoreleasepool {
            if (![client check] || client.occupied) {
                fprintf(stderr,"RGB probe unavailable or occupied\n");
                fflush(stderr);
                exit(6);
            }
            NSMutableDictionary *cfg=[[client launchMode:mode mbps:150 fps:reqFPS] mutableCopy];
            if (!cfg || [cfg[@"mbps"] intValue]!=150 || [cfg[@"audio"] boolValue]) {
                fprintf(stderr,"RGB probe launch failed\n");
                fflush(stderr);
                exit(7);
            }
            cfg[@"seconds"]=@(seconds);
            cfg[@"displayFPS"]=@(reqFPS);
            NSData *payload=[NSJSONSerialization dataWithJSONObject:cfg options:0 error:NULL];
            if (!payload.length || payload.length>=4096) exit(8);
            if(write(STDOUT_FILENO,payload.bytes,payload.length)!=(ssize_t)payload.length ||
                write(STDOUT_FILENO,"\n",1)!=1) exit(9);
            char done=0;
            if (read(STDIN_FILENO,&done,1)==1 && done=='C') [client close];
            exit(0);
        }
    });
    [NSApp run];
 }
}
