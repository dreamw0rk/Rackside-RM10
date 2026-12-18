// SPDX-License-Identifier: GPL-2.0
// Unprivileged, isolated NPU process. RGA bridges scatter-gather RGB to
// contiguous input. No CPU reads or writes the video input in this process.
#define _GNU_SOURCE
#include "link.h"
#include <dlfcn.h>
#include <signal.h>
#include "im2d.h"
#include "rknn_api.h"
#define ASSERT14(c) do{ if(!(c)){fprintf(stderr,"worker failed at %d errno=%d\n",__LINE__,errno);exit(5);} }while(0)
static rknn_context ctx;
static rknn_tensor_mem *dma[12];
static rknn_tensor_attr ia,oa;
static int contiguous;
static Result14 stats;
static unsigned bands;
static __typeof__(&wrapbuffer_fd_t) wrap;
static __typeof__(&imcopy_t) blit;
static void init14(const char *model){
    void *lib=dlopen(C14DIR "/librga.so",RTLD_NOW|RTLD_LOCAL);
    ASSERT14(lib);
    wrap=dlsym(lib,"wrapbuffer_fd_t");blit=dlsym(lib,"imcopy_t");
    ASSERT14(wrap && blit);
    contiguous=alloc14("/dev/dma_heap/system");
    ASSERT14(contiguous>=0);
    void *ptr=mmap(NULL,INPUT14,PROT_READ|PROT_WRITE,MAP_SHARED,contiguous,0);
    ASSERT14(ptr!=MAP_FAILED);
    ASSERT14(!rknn_init(&ctx,(void*)model,0,RKNN_FLAG_PRIOR_LOW,NULL));
    ASSERT14(!rknn_query(ctx,RKNN_QUERY_INPUT_ATTR,&ia,sizeof(ia)));
    ASSERT14(!rknn_query(ctx,RKNN_QUERY_OUTPUT_ATTR,&oa,sizeof(oa)));
    fprintf(stderr,"in %u %u %u %u fmt=%u size=%u stride=%u zp=%d scale=%g out %u %u %u %u fmt=%u size=%u stride=%u zp=%d scale=%g\n",
        ia.dims[0],ia.dims[1],ia.dims[2],ia.dims[3],ia.fmt,ia.size,ia.size_with_stride,ia.zp,ia.scale,
        oa.dims[0],oa.dims[1],oa.dims[2],oa.dims[3],oa.fmt,oa.size,oa.size_with_stride,oa.zp,oa.scale);
    ASSERT14(ia.n_dims==4 && ia.fmt==RKNN_TENSOR_NHWC && ia.dims[2]==WIDTH14 && ia.dims[3]==3 &&
        ia.size==ia.n_elems && ia.size && !(INPUT14%ia.size) && ia.size_with_stride<=ia.size);
    stats.rows=ia.dims[1];bands=INPUT14/ia.size;
    ASSERT14(stats.rows*bands==HEIGHT14 && bands<=12 && !(stats.rows%2));
    ASSERT14(oa.type==RKNN_TENSOR_INT8 && oa.size*bands==OUT14 && oa.size==oa.n_elems);
    ASSERT14(oa.fmt==RKNN_TENSOR_NCHW && oa.dims[1]==6 && oa.dims[2]==stats.rows/2 && oa.dims[3]==WIDTH14/2);
    stats.zp=oa.zp;stats.scale=oa.scale;
    ia.type=RKNN_TENSOR_UINT8;ia.fmt=RKNN_TENSOR_NHWC;ia.pass_through=0;
    for(unsigned i=0;i<bands;i++){
        int off=i*ia.size;
        dma[i]=rknn_create_mem_from_fd(ctx,contiguous,(uint8_t*)ptr+off,ia.size,off);
        ASSERT14(dma[i]);
    }
    ASSERT14(!rknn_set_io_mem(ctx,dma[0],&ia));
    fprintf(stderr,"ready bands=%u\n",bands);
}
static int compute14(int source, int8_t *dst){
    struct stat st;
    if(fstat(source,&st) || st.st_size!=INPUT14 || (st.st_mode&S_IFMT))return -1;
    uint64_t a=us14();
    rga_buffer_t x=wrap(source,WIDTH14,HEIGHT14,WIDTH14,HEIGHT14,RK_FORMAT_RGB_888);
    rga_buffer_t y=wrap(contiguous,WIDTH14,HEIGHT14,WIDTH14,HEIGHT14,RK_FORMAT_RGB_888);
    int res=blit(x,y,1);
    if(res!=IM_STATUS_SUCCESS){fprintf(stderr,"rga failed %d\n",res);return -1;}
    stats.rga=us14()-a;
    stats.run=stats.export_us=0;
    for(unsigned i=0;i<bands;i++){
        uint64_t start=us14();
        if(bands>1 && rknn_set_io_mem(ctx,dma[i],&ia))return -1;
        if(rknn_run(ctx,NULL))return -1;
        uint64_t t=us14();
        rknn_output out={.index=0,.want_float=0,.is_prealloc=1,.buf=dst+oa.size*i,.size=oa.size};
        if(rknn_outputs_get(ctx,1,&out,NULL) || out.size!=oa.size)return -1;
        if(rknn_outputs_release(ctx,1,&out))return -1;
        stats.run+=t-start;stats.export_us+=us14()-t;
    }
    return 0;
}
static void connection(int sock){
    struct ucred u;socklen_t n=sizeof(u);
    if(getsockopt(sock,SOL_SOCKET,SO_PEERCRED,&u,&n) || u.uid!=getuid())return;
    int fd=memfd_create("chroma14",MFD_CLOEXEC|MFD_ALLOW_SEALING);
    ASSERT14(fd>=0 && !ftruncate(fd,OUT14));
    int8_t *dst=mmap(NULL,OUT14,PROT_READ|PROT_WRITE,MAP_SHARED,fd,0);
    ASSERT14(dst!=MAP_FAILED);
    ASSERT14(!fcntl(fd,F_ADD_SEALS,F_SEAL_GROW|F_SEAL_SHRINK|F_SEAL_FUTURE_WRITE|F_SEAL_SEAL));
    stats.seq=0;
    if(!pass14(sock,1,fd,&stats,sizeof(stats))){
        unsigned id;
        while(1){
            int source=pass14(sock,0,-1,&id,sizeof(id));
            if(source<0)break;
            alarm(4);
            int rc=compute14(source,dst);
            close(source);alarm(0);
            if(rc || id!=++stats.seq || send(sock,&stats,sizeof(stats),MSG_NOSIGNAL)!=sizeof(stats))break;
        }
    }
    fprintf(stderr,"closed jobs=%u\n",stats.seq);
    munmap(dst,OUT14);close(fd);
}
int main(int argc,char **argv){
    if(argc!=2||getuid()==0)return 2;
    alarm(10);init14(argv[1]);alarm(0);
    for(;;){
        int sock=accept4(3,NULL,NULL,SOCK_CLOEXEC);
        if(sock<0)return 3;
        connection(sock);close(sock);
    }
}
