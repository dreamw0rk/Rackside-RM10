// Linux ARM64, matching MPP headers, no hardware. Stub the blocking submit
// while using the exact single-session buffer and worker lifetime machinery.
#include <assert.h>
#define VE_FIXED_DMA
#include "../nv12/stream/venc.c"

static int imports, releases, submits;
static pthread_t last;
static int handle;

MPP_RET mpp_buffer_import_with_tag(MppBufferGroup g, MppBufferInfo *i, MppBuffer *b,
                                  const char *tag, const char *caller) {
    assert(!g && i->fd==10 && i->size==4976640 && i->type==MPP_BUFFER_TYPE_EXT_DMA);
    (void)tag; (void)caller;
    *b=&handle;
    imports++;
    return MPP_OK;
}
MPP_RET mpp_buffer_put_with_caller(MppBuffer b,const char *caller) {
    (void)caller;
    assert(b==&handle);
    releases++;
    return MPP_OK;
}
MPP_RET mpp_buffer_group_put(MppBufferGroup g) {
    (void)g;
    abort();
}
static MPP_RET submit(MppCtx ctx,MppFrame f) {
    (void)ctx;
    assert((uintptr_t)f==(uintptr_t)submits+1);
    if (submits) assert(pthread_equal(last,pthread_self()));
    last=pthread_self();
    submits++;
    return submits%257==0 ? MPP_NOK : MPP_OK;
}
int main(void) {
    MppApi api={.encode_put_frame=submit};
    for(int j=0;j<10;j++) {
        Encoder enc={.parts=1,.api=&api};
        assert(ve_pin(&enc,-1,4976640)<0);
        assert(!ve_pin(&enc,10,4976640));
        assert(ve_pin(&enc,10,4976640)<0);
        submits=0;
        for(uintptr_t i=1;i<=10000;i++) {
            VeSubmit job={.v=&enc,.f=(MppFrame)i};
            pthread_t thread;
            assert(!ve_start(&enc,&thread,&job));
            ve_join(&enc,&thread);
            assert(job.result==(i%257==0 ? MPP_NOK : MPP_OK));
        }
        assert(submits==10000);
        ve_unpin(&enc);
        ve_unpin(&enc);
        assert(!enc.fixed && imports==j+1 && releases==imports);
    }
    puts("100000 ordered submissions, 10 imports, 10 releases, single worker per session");
}
