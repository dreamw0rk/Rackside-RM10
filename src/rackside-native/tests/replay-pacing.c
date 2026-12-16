// SPDX-License-Identifier: GPL-3.0-or-later
// Feed "id arrival submit observed_flags estimated_jitter" from the offline
// player. Use the recorded feedback bit, never synthesize a display time.
#include "../FramePacer.h"
#include <stdio.h>
#include <inttypes.h>

int main(void) {
    FramePacer state={0};
    uint32_t id;
    unsigned flags,jitter;
    uint64_t arrival,submit;
    size_t total=0;
    while (scanf("%" SCNu32 " %" SCNu64 " %" SCNu64 " %u %u",
                 &id,&arrival,&submit,&flags,&jitter)==5) {
        uint64_t shown=(flags&RNOutstanding) ? 0 : state.lastArrival;
        unsigned plan=decidePace(&state,id,arrival,submit,shown);
        // Serialization in the Objective-C wrapper can override the C plan.
        if (flags&RNOrdered) {
            if (plan&RNAfterGPU) return 2;
            plan|=RNAfterGPU|RNOrdered;
        }
        if (plan!=flags || jitter!=state.jitter) {
            fprintf(stderr,"frame %" PRIu32 " expected %u/%u, got %u/%u\n",
                    id,flags,jitter,plan,state.jitter);
            return 1;
        }
        ++total;
    }
    if (!feof(stdin) || !total) return 3;
    printf("%zu decisions match\n",total);
    return 0;
}
