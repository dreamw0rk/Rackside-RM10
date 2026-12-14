// The browser builds the exact same tile decoder as the native verifier.
// Buffers stay in WebAssembly memory, no filesystem or external JS library.
#include "tiles.c"

static Codec *codec;
static byte *input, *reference, *output;
static uint32_t seq, table[256];

static uint32_t crc32_update(uint32_t crc, const byte *p, size_t size) {
    while (size--) crc = table[(crc ^ *p++) & 255] ^ (crc >> 8);
    return crc;
}

static uint32_t u32(const byte *p) {
    return (uint32_t)get16(p) | ((uint32_t)get16(p+2) << 16);
}

byte *prepare(int w, int h) {
    if (codec && codec->w == w && codec->h == h) return input;
    nt_free(codec);
    free(input); free(reference); free(output);
    input = reference = output = NULL;
    seq = 0;
    codec = nt_create(w,h,32);
    if (!codec) return NULL;
    for (unsigned i=0; i<256; ++i) {
        uint32_t n = i;
        for (int j=0; j<8; ++j) n = (n>>1) ^ ((n&1) ? 0xedb88320U : 0);
        table[i] = n;
    }
    reference = malloc(codec->bytes);
    output = malloc(codec->bytes);
    input = malloc(nt_bound(codec)+42);
    if (!reference || !output || !input) {
        nt_free(codec); codec = NULL;
        return NULL;
    }
    return input;
}

size_t capacity(void) { return codec ? nt_bound(codec)+42 : 0; }

byte *reconstruct(size_t size, int key) {
    const byte *p = input;
    if (!codec || size<43 || size>capacity() || memcmp(p,"NVT3",4) ||
        p[4]!=key || p[5]!=32 || get16(p+6)!=codec->w || get16(p+8)!=codec->h ||
        u32(p+22)!=size-42 || u32(p+14)!=(key ? 1 : seq+1) || (!key && !seq)) return NULL;
    uint32_t crc=crc32_update(~0U,p,38);
    if (~crc32_update(crc,p+42,size-42)!=u32(p+38)) return NULL;
    if (nt_decode(codec,p+42,size-42,key ? NULL : reference,output,get16(p+10),
                  get16(p+12),u32(p+18))) return NULL;
    if (~crc32_update(~0U,output,codec->bytes)!=u32(p+34)) return NULL;
    byte *swap = reference; reference = output; output = swap;
    seq = u32(p+14);
    return reference;
}
