// SPDX-License-Identifier: GPL-2.0
#pragma once
#include "queue.h"

// RKCIF has finished writing at DQBUF. VEPU can read the imported fd now,
// but neither NEON reader may dereference the mapping before START|READ.
// The pump acquires the slot gate *before* publishing under the queue lock.
// hold14 retains this generation until both the snapshot and comparisons
// release it. The pump remains the sole owner of END|READ and QBUF.
typedef struct { pthread_mutex_t slot[SLOTS4]; } Visibility4;
static inline void init_visible4(Visibility4 *v){
    for(int i=0;i<SLOTS4;i++)CHECK4(!pthread_mutex_init(&v->slot[i],NULL));
}
static inline void close_visible4(Visibility4 *v){
    for(int i=0;i<SLOTS4;i++)CHECK4(!pthread_mutex_destroy(&v->slot[i]));
}
static inline void begin_visible4(Visibility4 *v,int i){
    CHECK4(!pthread_mutex_lock(&v->slot[i]));
}
static inline void end_visible4(Visibility4 *v,int i){
    CHECK4(!pthread_mutex_unlock(&v->slot[i]));
}
static inline void wait_visible4(Visibility4 *v,int i){
    begin_visible4(v,i);
    end_visible4(v,i);
}
