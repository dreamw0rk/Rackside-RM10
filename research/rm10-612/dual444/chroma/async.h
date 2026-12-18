// SPDX-License-Identifier: GPL-2.0
// A delayed residual is eligible only when *every* RGB byte in the tile
// still matches its capture. One submitted and one active slot can be pinned.
#pragma once
static int compare_rgb14;
static int current14;
static void compare14(const uint8_t *rgb,const uint8_t *prior,uint8_t *dirty,int first,int end){
    for(int y=first;y<end;y++){
        const size_t row=y*FW4*3;
        for(int x=0;x<FW4;x+=TW4){
            unsigned i=(y/TH4)*NX4+x/TW4;
            if(!dirty[i] && memcmp(rgb+row+x*3,prior+row+x*3,TW4*3))
                dirty[i]=1;
        }
    }
}
