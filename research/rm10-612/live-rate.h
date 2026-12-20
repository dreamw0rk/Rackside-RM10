// SPDX-License-Identifier: GPL-2.0
#pragma once
#include <sys/un.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/random.h>
#include <inttypes.h>

// Local only. One request at a complete picture boundary, including the ACK.
// The random generation rejects delayed SSH writes across restarts/lease reuse.
struct live_rate {
    int fd;
    uint32_t cap, current, level;
    int refresh;
    RK_S32 saved[5];
    uint64_t generation;
    char path[108];
};
// v2 reads the exact baseline back from this instance. Never assume
// that the linked MPP uses upstream defaults for I/P quantization.
static const char *const rate_keys[5]={
    "rc:qp_init","rc:qp_min_i","rc:qp_min","rc:max_i_prop","rc:min_i_prop"
};
static void rate_open(struct live_rate *s, int kbps, Encoder *v) {
    struct stat st;
    struct sockaddr_un addr={.sun_family=AF_UNIX};
    if(kbps<1000 || kbps>60000 || lstat("/run/rm10-moonlight/state/hdmi.lease",&st) ||
       !S_ISREG(st.st_mode) || st.st_uid!=geteuid() || (st.st_mode&077) ||
       getrandom(&s->generation,8,GRND_NONBLOCK)!=8 || !s->generation) return;
    if(v->api->control(v->ctx,MPP_ENC_GET_CFG,v->cfg)) return;
    for(unsigned i=0;i<5;i++)
        if(mpp_enc_cfg_get_s32(v->cfg,rate_keys[i],&s->saved[i])) return;
    snprintf(addr.sun_path,sizeof addr.sun_path,"/run/rm10-moonlight/state/rate-%ju.sock",(uintmax_t)st.st_ino);
    int fd=socket(AF_UNIX,SOCK_DGRAM|SOCK_NONBLOCK|SOCK_CLOEXEC,0);
    if(fd<0) return;
    unlink(addr.sun_path);
    if(bind(fd,(struct sockaddr *)&addr,sizeof addr)) { close(fd); return; }
    if(chmod(addr.sun_path,0600)) { unlink(addr.sun_path); close(fd); return; }
    strcpy(s->path,addr.sun_path);
    s->fd=fd;
    s->current=s->cap=kbps;
}
// The split prefix may already be on the wire when the suffix completes.
// Limit I-picture allocation and QP before the job. Never cut a NAL,
// re-encode a published prefix, or drop an encoded reference picture.
static int rate_set(const struct live_rate *s,Encoder *v,uint32_t kbps,uint32_t level,int tune) {
    static const RK_S32 limits[2][5]={{36,36,26,10,2},{48,48,42,4,1}};
    const RK_S32 *params=level ? limits[level-1] : s->saved;
    int rate=(int)kbps*1000;
    RK_S32 value=0;
    if(tune)
        for(unsigned i=0;i<5;i++)
            if(mpp_enc_cfg_set_s32(v->cfg,rate_keys[i],params[i])) return -1;
    if(mpp_enc_cfg_set_s32(v->cfg,"rc:bps_target",rate) ||
       mpp_enc_cfg_set_s32(v->cfg,"rc:bps_max",rate/16*17) ||
       mpp_enc_cfg_set_s32(v->cfg,"rc:bps_min",rate/16) ||
       v->api->control(v->ctx,MPP_ENC_SET_CFG,v->cfg) ||
       v->api->control(v->ctx,MPP_ENC_GET_CFG,v->cfg) ||
       mpp_enc_cfg_get_s32(v->cfg,"rc:bps_target",&value) || value!=rate) return -1;
    if(tune)
        for(unsigned i=0;i<5;i++)
            if(mpp_enc_cfg_get_s32(v->cfg,rate_keys[i],&value) || value!=params[i]) return -1;
    return 0;
}
#define RATE_V2 0x505a2100u
static void rate_boundary(struct live_rate *s,Encoder *v) {
    struct { uint64_t generation; uint32_t kbps, mode; } req, chosen={0};
    struct sockaddr_un addr={0}, chosen_addr={0};
    socklen_t chosen_len=0;
    int have=0;
    for(unsigned i=0;i<8;i++) {
        socklen_t len=sizeof addr;
        ssize_t n=recvfrom(s->fd,&req,sizeof req,MSG_DONTWAIT|MSG_TRUNC,(struct sockaddr *)&addr,&len);
        if(n<0) {
            if(errno==EINTR) continue;
            break;
        }
        if(n!=sizeof req || len!=offsetof(struct sockaddr_un,sun_path)+6 || addr.sun_path[0]) continue;
        if(req.mode && (req.mode<RATE_V2 || req.mode>RATE_V2+2)) continue;
        uint32_t level=req.mode&3u;
        if(!req.generation && !req.kbps) {
            if(level) continue;
        } else {
            uint32_t min_kbps=(level || s->cap<10000u) ? 1000u : 10000u;
            if(req.generation!=s->generation || req.kbps<min_kbps || req.kbps>s->cap) continue;
        }
        chosen=req;
        chosen_addr=addr;
        chosen_len=len;
        have=1;
    }
    if(!have) return;
    req=chosen;
    addr=chosen_addr;
    socklen_t len=chosen_len;
    uint32_t level=req.mode&3u;
    if(req.generation || req.kbps) {
        int tune=level!=s->level;
        if(req.kbps!=s->current || tune) {
            if(rate_set(s,v,req.kbps,level,tune)) {
                int rollback=rate_set(s,v,s->current,s->level,tune);
                fprintf(stderr,"DVBM rate rejected level=%u rollback=%d\n",level,rollback);
                return;
            }
            // Include a complete fresh residual when returning from 4:2:0.
            if(tune) s->refresh=1;
            s->current=req.kbps;
            s->level=level;
            fprintf(stderr,"DVBM rate kbps=%u level=%u\n",s->current,s->level);
        }
    }
    struct { uint64_t generation; uint32_t current,cap,version,level; } ack=
        {s->generation,s->current,s->cap,2,s->level};
    (void)sendto(s->fd,&ack,req.mode?sizeof ack:16,MSG_DONTWAIT|MSG_NOSIGNAL,(struct sockaddr *)&addr,len);
}
