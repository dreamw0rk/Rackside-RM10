// Exact NV12 tiles. All source and destination buffers are tightly packed.
// The previous frame stays immutable, including on overlapping copy operations.
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <zstd.h>

typedef uint8_t byte;
enum { LITERAL = 0, RECT = 65534, XOR = 65535 };
typedef struct { int w, h, tile; size_t pixels, bytes, limit; byte *buf; ZSTD_CCtx *ctx; } Codec;

void nt_free(Codec *s) {
    if (s) { ZSTD_freeCCtx(s->ctx); free(s->buf); free(s); }
}

Codec *nt_create(int w, int h, int tile) {
    if (w < 2 || h < 2 || (w|h)&1 || w > 3840 || h > 2160 ||
        (tile != 16 && tile != 32 && tile != 64)) return NULL;
    Codec *s = calloc(1, sizeof(*s));
    if (!s) return NULL;
    s->w = w; s->h = h; s->tile = tile;
    s->pixels = (size_t)w*h; s->bytes = s->pixels*3/2;
    s->limit = s->bytes + 4*((w+tile-1)/tile)*((h+tile-1)/tile);
    s->ctx = ZSTD_createCCtx();
    s->buf = malloc(s->limit);
    if (!s->ctx || !s->buf) { nt_free(s); return NULL; }
    return s;
}

size_t nt_bound(const Codec *s) { return ZSTD_compressBound(s->limit); }

static int matches(const Codec *s, const byte *a, const byte *b, int x, int y,
                   int w, int h, int plane, int dx, int dy) {
    int i = (plane ? (int)s->pixels : 0) + x + (y >> plane)*s->w;
    int j = i + dx + (dy/(1<<plane))*s->w;
    for (int r = 0; r < (h >> plane); r++, i += s->w, j += s->w)
        if (memcmp(a+i, b+j, w)) return 0;
    return 1;
}

// Search luma at pixel resolution. Votes only propose candidates, never
// establish equality. Each axis has 65 even offsets and 64 odd offsets,
// with two neighboring chroma positions to try for each odd offset.
enum { RANGE=64, SIDE=2*RANGE+1, AXIS=3*RANGE+1 };
static int motion(const Codec *s, const byte *a, const byte *b, int *dx, int *dy) {
    if (s->w < 64 || s->h < 64) return 0;
    uint16_t votes[SIDE*SIDE] = {0};
    int winner = 0, best = 2;
    for (int iy = 1; iy < 17; ++iy) {
        int y = s->h * iy / 17;
        for (int ix = 1; ix < 17; ++ix) {
            int x = (s->w-16)*ix/17, pos = y*s->w+x;
            if (!memcmp(a+pos,b+pos,16) || !memcmp(a+pos,a+pos+1,15)) continue;
            uint64_t word;
            memcpy(&word,a+pos,8);
            int first = x >= RANGE ? -RANGE : -x;
            int last = s->w-x-16 < RANGE ? s->w-x-16 : RANGE;
            for (int v = -RANGE; v <= RANGE; ++v) {
                if (y+v < 0 || y+v >= s->h) continue;
                const byte *row = b+pos+v*s->w;
                for (int u = first; u <= last; ++u) {
                    uint64_t other;
                    memcpy(&other,row+u,8);
                    if (word != other || memcmp(a+pos+8,row+u+8,8)) continue;
                    int code = (v+RANGE)*SIDE + u+RANGE;
                    int n = ++votes[code];
                    if (n > best) { best = n; winner = code; }
                }
            }
        }
    }
    if (best < 3) return 0;
    *dx = winner%SIDE-RANGE;
    *dy = winner/SIDE-RANGE;
    return 1;
}

static int luma(int code) { return code/3*2 + (code%3 != 0) - RANGE; }
static int chroma(int code) { return code/3*2 + (code%3 == 2 ? 2 : 0) - RANGE; }
static int inside(const Codec *s, int x, int y, int w, int h, int dx, int dy) {
    return x+dx >= 0 && x+w+dx <= s->w && y+dy >= 0 && y+h+dy <= s->h;
}

static int copy_op(const Codec *s, const byte *a, const byte *b, int x, int y,
                   int w, int h, int dx, int dy) {
    if (!inside(s,x,y,w,h,dx,dy) || !matches(s,a,b,x,y,w,h,0,dx,dy)) return 0;
    int x0 = (dx+RANGE)*3/2, y0 = (dy+RANGE)*3/2;
    for (int v = y0; v <= y0+(dy&1); v++) {
        for (int u = x0; u <= x0+(dx&1); u++) {
            int cx = chroma(u), cy = chroma(v);
            if (inside(s,x,y,w,h,cx,cy) && matches(s,a,b,x,y,w,h,1,cx,cy))
                return 1+v*AXIS+u;
        }
    }
    return 0;
}

static void put16(byte *p, uint16_t v) { p[0] = v & 255; p[1] = v >> 8; }
static uint16_t get16(const byte *p) { return p[0] | ((unsigned)p[1]<<8); }
static int span(int t, int left) { return left < t ? left : t; }

// Read both images in scanline order. On the RM10 a vertical walk per
// 32-pixel tile was evicting the adjacent half of every cache line.
static int dirty_map(const Codec *s, const byte *a, const byte *b, byte *dirty) {
    const int w = s->w, t = s->tile, cols = (w+t-1)/t;
    memset(dirty,0,cols*((s->h+t-1)/t));
    int found = 0;
    for (int plane = 0; plane < 2; ++plane) {
        const int rows = s->h >> plane, band = t >> plane;
        for (int y = 0; y < rows; ++y, a+=w, b+=w) {
            if (!memcmp(a,b,w)) continue;
            byte *line = dirty + (y/band)*cols;
            for (int x=0, j=0; x<w; x+=t, ++j) {
                if (!line[j] && memcmp(a+x,b+x,span(t,w-x))) {
                    line[j] = 1;
                    found++;
                }
            }
        }
    }
    return found;
}

// counts = dirty tiles, copy tiles, uncompressed payload bytes.
static int encode_marked(Codec *s, const byte *cur, const byte *prev, byte *out, int *counts,
                         const byte *dirty, int changed) {
    int count = 0, copies = 0, id = 0, t = s->tile;
    const byte *body = cur;
    size_t length = s->bytes;
    if (prev) {
        if (!changed) return 0;
        int dx = 0, dy = 0, moved = changed > 8 && motion(s,cur,prev,&dx,&dy);
        body = s->buf;
        byte *p = s->buf;
        for (int y = 0; y < s->h; y += t) {
            int h = span(t,s->h-y);
            for (int x = 0; x < s->w; x += t, id++) {
                int w = span(t,s->w-x);
                if (!dirty[id]) continue;
                count++;
                put16(p,id); p += 2;
                int code = moved ? copy_op(s,cur,prev,x,y,w,h,dx,dy) : 0;
                if (code) {
                    put16(p,(uint16_t)code); p += 2; copies++; continue;
                }
                // XOR efficiently represents small edits on detailed backgrounds.
                int equal = 0, n = 0;
                for (int r = 0; r < h; r += 4) {
                    int i = (y+r)*s->w+x;
                    for (int j = 0; j < w; j += 4) { n++; equal += cur[i+j]==prev[i+j]; }
                }
                int op = equal*4 >= n*3 ? XOR : LITERAL;
                put16(p,(uint16_t)op); p += 2;
                for (int plane = 0; plane < 2; plane++) {
                    size_t i = (plane ? s->pixels : 0) + x + (y>>plane)*s->w;
                    for (int r = 0; r < (h>>plane); r++, i+=s->w, p+=w) {
                        if (op == LITERAL) memcpy(p,cur+i,w);
                        else for (int j=0; j<w; j++) p[j] = cur[i+j]^prev[i+j];
                    }
                }
            }
        }
        length = p-body;
    } else count = ((s->w+t-1)/t)*((s->h+t-1)/t);
    counts[0] = count; counts[1] = copies; counts[2] = (int)length;
    size_t z = ZSTD_compressCCtx(s->ctx,out,nt_bound(s),body,length,1);
    return ZSTD_isError(z) ? -1 : (int)z;
}

int nt_encode(Codec *s, const byte *cur, const byte *prev, byte *out, int *counts) {
    byte dirty[(3840/16)*(2160/16)];
    int changed = prev ? dirty_map(s,cur,prev,dirty) : 0;
    return encode_marked(s,cur,prev,out,counts,dirty,changed);
}

// A reserved tile index introduces a rect list. Immutable reference reads
// make overlapping scroll copies safe. Plane-local, ordered strips cover
// only the affected rows. Literal strips carry tightly packed new pixels.
static int decode_rects(const Codec *s, const byte *p, const byte *end,
                        const byte *prev, byte *dst) {
    int next = 0, copied = 0;
    while (p < end) {
        if (end-p < 10) return -1;
        int src = get16(p), row = get16(p+2), x = get16(p+4);
        int width = get16(p+6), height = get16(p+8);
        p += 10;
        int start = row < s->h ? 0 : s->h;
        int stop = start ? s->h*3/2 : s->h;
        if (row < next || !height || row+height > stop || !width || x+width > s->w ||
            (start && ((x|width)&1))) return -1;
        if (src == 65535) {
            if ((size_t)(end-p) < (size_t)width*height) return -1;
        } else {
            if (src == row || src < start || src+height > stop) return -1;
            copied = 1;
        }
        for (int y=0; y<height; ++y) {
            const byte *from = src == 65535 ? p : prev+(src+y)*s->w+x;
            memcpy(dst+(row+y)*s->w+x,from,width);
            if (src == 65535) p+=width;
        }
        next = row+height;
    }
    return copied ? 0 : -1;
}

int nt_decode(Codec *s, const byte *src, size_t sz, const byte *prev, byte *dst,
              int count, int copies, int length) {
    const int t = s->tile, cols = (s->w+t-1)/t, cells = cols*((s->h+t-1)/t);
    if (count < 1 || count > cells || copies < 0 || copies > count ||
        length < 1 || (size_t)length > s->limit || sz > nt_bound(s)) return -1;
    if (!prev) {
        if (count != cells || copies || length != (int)s->bytes) return -1;
        // Accept one legacy frame or exactly three independently compressed
        // stripes. Never accept skippable frames, unknown sizes or trailing data.
        size_t stripe=(s->h/32)*16*s->w;
        int parts=ZSTD_findFrameCompressedSize(src,sz)==sz ? 1 : 3;
        if (parts==3 && (!stripe || t!=32)) return -1;
        for (int i=0;i<parts;i++) {
            size_t z=ZSTD_findFrameCompressedSize(src,sz);
            size_t len=i+1==parts ? s->bytes-i*stripe : stripe;
            if (!z || z>sz || ZSTD_getFrameContentSize(src,z)!=len ||
                ZSTD_decompress(dst,len,src,z)!=len) return -1;
            dst+=len; src+=z; sz-=z;
        }
        return sz ? -1 : 0;
    }
    if (ZSTD_findFrameCompressedSize(src,sz)!=sz ||
        ZSTD_getFrameContentSize(src,sz)!=(size_t)length) return -1;
    if (ZSTD_decompress(s->buf,s->limit,src,sz) != (size_t)length) return -1;
    memcpy(dst,prev,s->bytes);
    const byte *p = s->buf, *end = p + length;
    if (length>=4 && count==1 && copies==1 && get16(p)==65535 && get16(p+2)==RECT)
        return decode_rects(s,p+4,end,prev,dst);
    int last = -1;
    for (int k = 0; k < count; k++) {
        if (end-p < 4) return -1;
        int id = get16(p), op = get16(p+2);
        p += 4;
        if (id <= last || id >= cells) return -1;
        last = id;
        int x = id%cols*t, y = id/cols*t;
        int w = span(t,s->w-x), h = span(t,s->h-y);
        int copy = op != LITERAL && op != XOR;
        int dx[2] = {0}, dy[2] = {0};
        if (copy) {
            if (op > AXIS*AXIS || --copies < 0) return -1;
            int u = (op-1)%AXIS, v = (op-1)/AXIS;
            dx[0] = luma(u); dx[1] = chroma(u);
            dy[0] = luma(v); dy[1] = chroma(v);
            if ((!dx[0] && !dy[0]) || !inside(s,x,y,w,h,dx[0],dy[0]) ||
                !inside(s,x,y,w,h,dx[1],dy[1])) return -1;
        } else if (end-p < w*h*3/2) return -1;
        for (int plane = 0; plane < 2; plane++) {
            int i = (plane ? (int)s->pixels : 0) + x + (y>>plane)*s->w;
            for (int r = 0; r < (h>>plane); r++, i+=s->w) {
                if (copy) { memcpy(dst+i,prev+i+dx[plane]+(dy[plane]/(1<<plane))*s->w,w); continue; }
                if (op == LITERAL) memcpy(dst+i,p,w);
                else for (int j = 0; j < w; j++) dst[i+j] = p[j]^prev[i+j];
                p += w;
            }
        }
    }
    return p == end && !copies ? 0 : -1;
}

#if defined(__aarch64__) && defined(__linux__)
#include <sys/auxv.h>
#include <asm/hwcap.h>
#include <arm_acle.h>
int nt_has_crc(void) { return (getauxval(AT_HWCAP) & HWCAP_CRC32) != 0; }
__attribute__((target("crc")))
static uint32_t extend_crc(uint32_t seed, const byte *p, size_t len) {
    uint32_t crc = ~seed;
    while (len >= 8) {
        uint64_t word;
        memcpy(&word, p, 8);
        crc = __crc32d(crc, word);
        p += 8;
        len -= 8;
    }
    while (len--) crc = __crc32b(crc, *p++);
    return ~crc;
}
uint32_t nt_crc(const byte *p, size_t len) {
    return extend_crc(0, p, len);
}
#else
int nt_has_crc(void) { return 0; }
#endif
