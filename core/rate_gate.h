/* The Max Rate gate of one destination: at most `max` sends in any window of sr frames (1 s), with any start.
 *
 * The sender runs once per host block, so a send can go only at a block start. Two rules decide:
 *   1. A schedule (0.3.x): each send moves the next allowed frame on by one interval (sr / max). It keeps the sends
 *      even and the mean rate at the setting. A send later than half an interval (after a hold, or the first one)
 *      starts a new schedule, so no burst follows. A fresh send (the first value after a change of settings, a Reset
 *      or a hold) skips this rule.
 *   2. The hard limit (0.4.1): a ring keeps the frame of each of the last RG_MAX sends. A send may go only if the
 *      max-th send back is at least sr frames old, so max + 1 sends never fit in one window. The schedule alone let a
 *      window hold max + 1 sends, because sends land on the block grid (device check F, 11 at 10/s). Fresh sends
 *      obey this rule too.
 * Frames come from the 64-bit frame counter. No allocation: the ring is part of the struct. Audio thread only. */
#ifndef RATE_GATE_H
#define RATE_GATE_H
#include <stdint.h>

#define RG_MAX 100                      /* the highest Max Rate: the ring keeps this many sends, a rate looks back max */

typedef struct {
    uint64_t t[RG_MAX];                 /* the frames of the last sends: a ring, t[head - 1] the newest */
    int head, n;                        /* the next slot; the sends kept (0 .. RG_MAX) */
    double next_f;                      /* the schedule: the frame from which the next send may go */
} rate_gate_t;

/* 1 if a send at frame `now` keeps every window of sr frames at `max` sends or fewer (rule 2). */
static inline int rg_window_ok(const rate_gate_t *g, uint64_t now, int max, double sr) {
    if (max > RG_MAX) max = RG_MAX;
    if (max < 1) max = 1;
    if (g->n < max) return 1;
    uint64_t old = g->t[(g->head - max + RG_MAX) % RG_MAX];
    return (double)(now - old) >= sr;
}

/* Decides one send at frame `now`. Returns 1 and records the send if it may go, else 0 (try again next block).
 * fresh: the destination's first value after a change (rule 1 does not apply). */
static inline int rg_try(rate_gate_t *g, uint64_t now, int max, double sr, int fresh) {
    if (max > RG_MAX) max = RG_MAX;
    if (max < 1) max = 1;
    double gap = sr / max, f = (double)now;
    if (!fresh && f < g->next_f) return 0;
    if (!rg_window_ok(g, now, max, sr)) return 0;
    int keep = !fresh && f - g->next_f < gap / 2;
    g->next_f = (keep ? g->next_f : f) + gap;
    g->t[g->head] = now;
    g->head = (g->head + 1) % RG_MAX;
    if (g->n < RG_MAX) g->n++;
    return 1;
}

#endif
