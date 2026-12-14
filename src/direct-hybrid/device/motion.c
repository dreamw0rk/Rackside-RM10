#include <stdint.h>
#include <string.h>

// Sample eight luma and eight interleaved chroma bytes per 16x16 area.
// This classifier only selects the codec. Exact mode always checks every byte.
int nt_motion(const uint8_t *a, const uint8_t *b, int width, int height) {
    int total = 0, changed = 0;
    for (int y=4; y<height; y+=16) {
        for (int x=0; x+8<=width; x+=16) {
            int i = y*width+x, j = (height+y/2)*width+x;
            changed += memcmp(a+i,b+i,8) != 0 || memcmp(a+j,b+j,8) != 0;
            total++;
        }
    }
    return total ? changed*1000/total : 0;
}
