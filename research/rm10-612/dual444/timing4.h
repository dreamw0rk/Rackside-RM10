// SPDX-License-Identifier: GPL-2.0
#pragma once
// Bounded diagnostic counters. One writer per histogram, read after join.
// 0.1 ms buckets, saturating at 100 ms. No frame data or identifiers.
typedef struct {unsigned bucket[1001], count;} Time4;
static Time4 dequeue_time4, sync_time4, submit_time4, encode_time4, tail_time4;
static void sample_time4(Time4 *t,uint64_t us){
    t->bucket[us<100000 ? us/100 : 1000]++;
    t->count++;
}
static unsigned percentile4(Time4 *t,unsigned pct){
    uint64_t n=0;
    for(unsigned i=0;i<1001;i++){
        n+=t->bucket[i];
        if(100*n>=(uint64_t)pct*t->count)return i*100;
    }
    return 100000;
}
static void report_time4(const char *name,Time4 *t){
    if(t->count)fprintf(stderr,"rgb-time %s n=%u p50_us=%u p95_us=%u\n",
        name,t->count,percentile4(t,50),percentile4(t,95));
}
static void report_times4(void){
    report_time4("sof-dq",&dequeue_time4);
    report_time4("sync",&sync_time4);
    report_time4("sof-submit",&submit_time4);
    report_time4("encode",&encode_time4);
    report_time4("post-encode",&tail_time4);
}
