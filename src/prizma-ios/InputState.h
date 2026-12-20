// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <stdbool.h>
#include <math.h>
#include <stdint.h>
typedef struct {
    bool keys[256], buttons[6];
    double x,y,scroll,scrollX;
} PRInputState;

// Keep fractional motion between events. Drop implausibly large deltas.
static inline short PRDelta(double *carry, double value) {
    if (!isfinite(value) || fabs(value)>32767) return 0;
    double sum=*carry+value;
    short integer=(short)trunc(sum);
    *carry=sum-integer;
    return integer;
}
static inline bool PRTransition(bool *states, unsigned limit, unsigned code, bool down) {
    if (!code || code>=limit || states[code]==down) return false;
    states[code]=down;
    return true;
}
static inline unsigned PRModifiers(const PRInputState *s) {
    return (s->keys[0xa0] || s->keys[0xa1] ? 1 : 0) |
           (s->keys[0xa2] || s->keys[0xa3] ? 2 : 0) |
           (s->keys[0xa4] || s->keys[0xa5] ? 4 : 0);
}

// The local hardware check is a separate destination, selected once on
// creation. Its output contains counts and a normalized pointer, never text.
typedef enum { PRMove, PRButton, PRKey, PRWheel } PREvent;
typedef struct {
    double x,y;
    unsigned keys,clicks[4],moves,scrolls,modifiers;
} PRProbe;
static inline bool PRInspect(PRProbe *out,PREvent event,int a,int b,unsigned modifiers) {
    if (!out) return false;
    switch (event) {
        case PRMove:
            out->x=fmin(1,fmax(0,out->x+a/1200.));
            out->y=fmin(1,fmax(0,out->y+b/750.));
            out->moves++;
            break;
        case PRKey:
            if (b) out->keys++;
            out->modifiers=modifiers;
            break;
        case PRButton:
            if (a>=1 && a<=3 && b) out->clicks[a]++;
            break;
        case PRWheel:out->scrolls++;break;
    }
    return true;
}
static inline bool PRUseMonitor(bool available,bool preferLocal) {
    return available && !preferLocal;
}
