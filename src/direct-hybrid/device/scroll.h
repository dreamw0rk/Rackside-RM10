// Vertical CopyRect. Voting only suggests offsets. Every copy must also
// match byte for byte, including the separate interleaved chroma rows.
enum { SCROLL_LIMIT = 256, RECT_LITERAL = 65535 };
static int vertical(const Codec *c, const byte *a, const byte *b) {
    int votes[2*SCROLL_LIMIT+1]={0};
    for (int y=c->h/18; y<c->h; y+=c->h/17) {
        for (int x=c->w/12; x+16<=c->w; x+=c->w/9) {
            int at=y*c->w+x;
            if (!memcmp(a+at,b+at,16) || !memcmp(a+at,a+at+1,15)) continue;
            for (int delta=-SCROLL_LIMIT; delta<=SCROLL_LIMIT; delta++) {
                if (y+delta<0 || y+delta>=c->h || !delta) continue;
                if (!memcmp(a+at,b+at+delta*c->w,16) && ++votes[delta+SCROLL_LIMIT]>=4)
                    return delta;
            }
        }
    }
    return 0;
}

static int rects(Codec *c, const byte *a, const byte *b, const byte *rows,
                 int delta, int left, int right, byte *out, int *plain) {
    int w=c->w, h=c->h, width=right-left;
    if (!delta || width<32 || (left|right)&1) return 0;
    byte *p=c->buf, *run=NULL;
    put16(p,65535); put16(p+2,RECT); p+=4;
    int count=0, literal=0, reused=0, prior=-2, prior_source=-1;
    for (int y=0;y<h+h/2;y++) {
        if (!rows[y]) continue;
        int start=y<h ? 0 : h, end=y<h ? h : h+h/2;
        int dy=y<h ? delta : delta/2;
        int src=RECT_LITERAL;
        const byte *current=a+y*w+left;
        for (int i=0;i<1+(y>=h && (delta&1));i++) {
            int r=y+dy+(i ? (delta>0 ? 1 : -1) : 0);
            if (r!=y && r>=start && r<end && !memcmp(current,b+r*w+left,width)) {
                src=r;
                break;
            }
        }
        if (src==RECT_LITERAL) {
            literal+=width;
            if (literal>512*1024) return 0;
        } else reused+=width;
        if ((size_t)(p-c->buf)+10+width>c->limit) return 0;
        if (y!=prior+1 || y==h ||
            (src==RECT_LITERAL ? prior_source!=RECT_LITERAL : src!=prior_source+1)) {
            run=p;
            put16(p,src); put16(p+2,y); put16(p+4,left); put16(p+6,width);
            count=0; p+=10;
        }
        put16(run+8,++count);
        if (src==RECT_LITERAL) { memcpy(p,current,width); p+=width; }
        prior=y; prior_source=src;
    }
    if (!reused || reused<2*literal) return 0;
    size_t length=p-c->buf;
    *plain=(int)length;
    size_t n=ZSTD_compressCCtx(c->ctx,out,nt_bound(c),c->buf,length,-1);
    if (ZSTD_isError(n) || n>160*1024) return 0;
    return (int)n;
}
