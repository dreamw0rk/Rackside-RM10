// SPDX-License-Identifier: GPL-2.0
// Lab only. Authenticated native receiver and synthetic HEVC file.
// No capture ioctls and no kernel or hardware timings in this trace.
#define main unused_picture_main
#include "../picture-probe.c"
#undef main
int main(int argc,char **argv) {
    struct rlimit limit={0,0};
    CHECK(!setrlimit(RLIMIT_CORE,&limit) && getuid()!=0);
    CHECK(argc==4 && !strcmp(argv[1],"23") && !strcmp(argv[2],"0") &&
          !strcmp(argv[3],"direct") && getenv("RM10_SESSION_TRACE"));
    FILE *f=fopen(RM10_SYNTHETIC_LOOP,"rb");
    CHECK(f && signal(SIGPIPE,SIG_IGN)!=SIG_ERR);
    uint8_t *data=malloc(9375000);
    unsigned lengths[180],keys[180],offsets[180],total=0;
    CHECK(data);
    for(int i=0;i<180;i++) {
        offsets[i]=total;
        CHECK(fread(&lengths[i],4,1,f)==1 && fread(&keys[i],4,1,f)==1);
        unsigned n=lengths[i];
        CHECK(n>6 && n<=FULL && n<=9375000-total && keys[i]<=1);
        CHECK(fread(data+total,1,n,f)==n && !memcmp(data+total,sc,4));
        total+=n;
    }
    CHECK(keys[0] && total==9375000 && fgetc(f)==EOF);
    fclose(f);
    wire=native_connect();
    int64_t start=ns();
    for(int i=0;i<2400 && wire>=0;i++) {
        uint8_t cmd[64];
        ssize_t rc=recv(wire,cmd,sizeof(cmd),MSG_DONTWAIT);
        if(!rc || (rc<0 && errno!=EINTR && errno!=EAGAIN)) break;
        int j=i%180;
        int64_t stamp=start+(int64_t)i*1000000000LL/60;
        struct timespec ts={stamp/1000000000,stamp%1000000000};
        CHECK(!clock_nanosleep(CLOCK_MONOTONIC,TIMER_ABSTIME,&ts,NULL));
        int64_t sent=ns();
        printf("s %d %" PRId64 " %u %u\n",i+1,sent/1000,lengths[j],(unsigned)(rc>0));
        publish(i+1,sent,sent+1,data+offsets[j],lengths[j],keys[j],NULL,0);
    }
    free(data);
    puts("done");
    return 0;
}
