// SPDX-License-Identifier: GPL-3.0-or-later
// Feed decisions and delayed callbacks in chronological order. For old
// traces Q approximates commit and P is presentedTime on the receive clock.
// Never infer the effect of moving a call from a recording.
#include "../PresentPredictor.h"
#include <inttypes.h>
#include <stdio.h>
enum { Count=2048 };
static RNPresentPlan plans[Count];
int main(void) {
    RNPresentHistory h={0};
    unsigned i;
    uint64_t time,shown;
    char event;
    while (scanf(" %c %u %"SCNu64" %"SCNu64,&event,&i,&time,&shown)==4) {
        if (i>=Count) return 1;
        if (event=='Q') {
            plans[i]=rnPlanPresent(&h,time);
            printf("%u %"PRIu64" %"PRIu64" %u\n",i,plans[i].forecast,plans[i].call,plans[i].rescue);
        } else if (event=='p' && plans[i].id) rnPresented(&h,plans[i],shown);
        else return 2;
    }
    return 0;
}
