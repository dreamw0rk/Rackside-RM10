// SPDX-License-Identifier: GPL-2.0
#pragma once
#include <stdint.h>
// The optional desktop session starts on the moving chart. Only that
// explicitly selected command can leave chart validation. No auto-detection.
typedef struct {
    unsigned consecutive, changes;
    int last;
    uint64_t stamp;
} Qualify4;
static inline int armed4(const Qualify4 *q){
    return q->consecutive>=30 && q->changes>=15;
}
static inline int observe4(Qualify4 *q,int valid,int counter,uint64_t stamp){
    if(!valid || counter<0 || counter>127 || !stamp ||
       (q->consecutive && (stamp<=q->stamp || stamp-q->stamp>50000))){
        *q=(Qualify4){0};
        return 0;
    }
    // Refuse a stationary page and a stalled clock during calibration.
    if(q->consecutive && counter!=q->last)q->changes++;
    q->consecutive++;
    q->stamp=stamp;
    q->last=counter;
    return armed4(q);
}
static inline int cadence4(uint64_t previous,uint64_t current,int gap){
    return current && !gap && (!previous ||
        (current>previous && current-previous>=8000 && current-previous<=30000));
}
