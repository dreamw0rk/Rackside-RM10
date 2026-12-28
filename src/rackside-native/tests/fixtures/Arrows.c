// SPDX-License-Identifier: GPL-3.0-or-later
// Two studio-range NV12 cursor sequences. Only geometry and constant backgrounds.
// The sample order matches the 0.37.1 alternate and held replay fixtures.
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

enum { W=320, H=192 };
static uint8_t luma[H][W], chroma[H/2][W];

static void draw(int x, int y, float scale, int effect, int tone, bool held) {
    const float slope=held ? .81f : .92f, stem=held ? .37f : .45f;
    const int ink=held ? 222 : 16, border=held ? 30 : 235;
    memset(luma,tone,sizeof(luma));
    for (int j=-5; j<52; j++) for (int i=-5; i<41; i++) {
        int solid=0, edge=0, shadow=0;
        for (int r=0; r<4; r++) for (int c=0; c<4; c++) {
            float px=(i+(c+.5)/4.)/scale, py=(j+(r+.5)/4.)/scale;
            float p=(py-9)*stem+3;
            bool tip=(px>=0 && py>=0 && px<=py*slope && py<12 && (px<5.4f || py<=11.3)) ||
                     (px>=0 && py>11 && py<16-px && px<5);
            bool handle=py>=10 && py<=18 && px>=p && px<=p+3.3f;
            if (tip || handle) {
                if ((tip && (px<1 || px>py*slope-(held ? 1.1 : 1.3) || py>10.3f)) ||
                    (handle && (px<p+.95f || px>p+2.35f || py>17))) edge++;
                else solid++;
            }
            if (py>0 && py<20 && px>0 && px<=py*slope+1.5 && (py<=14 || fabsf(px-p-1.5f)<3)) shadow++;
        }
        float bg=tone+(16-tone)*(effect*shadow/(16.f*12));
        luma[y+j][x+i]=(uint8_t)lrintf((bg*(16-solid-edge)+ink*solid+border*edge)/16.f);
    }
}

int main(int argc, char **argv) {
    if (argc!=2 || (strcmp(argv[1],"alternate") && strcmp(argv[1],"held"))) {
        fputs("usage: Arrows alternate|held\n",stderr);
        return 2;
    }
    bool held=!strcmp(argv[1],"held");
    memset(chroma,128,sizeof(chroma));
    for (int k=0; k<5; k++) for (int zoom=1; zoom<=2; zoom++) {
        int tone=held ? 33+50*k : 27+52*k;
        float scale=held ? (zoom==1 ? 1.15f : 1.6f) : zoom;
        for (int blur=0; blur<=4; blur++) for (int n=0; n<25; n++) {
            int x=n%2 ? 124 : 208;
            draw(x+n%5-2,58+n/5-2,scale,blur,tone,held);
            if (fwrite(luma,1,sizeof(luma),stdout)!=sizeof(luma) ||
                fwrite(chroma,1,sizeof(chroma),stdout)!=sizeof(chroma)) return 1;
        }
    }
    return fflush(stdout)!=0;
}
