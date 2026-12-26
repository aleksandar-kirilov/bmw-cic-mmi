/* Which byte of CVolumeActual's message is the volume? On the first CIC tried it is the only one there is (0..60). A longer
 * message is learned from the knob: the one
 * byte that moves in small steps while everything else in the message stays. Two such steps in a row settle it; the bar keeps
 * it in learned.txt for the next start. */
#ifndef VB_LEARN_H
#define VB_LEARN_H
#include "shared.h"
#define STEP_MAX 8
#define VOLUME_TOP 100
struct learn { int have, at, steps, settled, len; u8 last[VB_DATA]; };

/* The volume, or -1 while it is not known. */
static int learn_take(struct learn *l, const struct vb_event *e)
{
    int i, n = e->len < VB_DATA ? e->len : VB_DATA, moved = -1, many = 0;
    if (e->op != OP_STATUS || !n) return -1;
    if (n == 1 && !l->settled) { l->settled = 1; l->len = 1; l->at = 0; }
    if (l->settled) return n > l->at && e->len == l->len && e->data[l->at] <= VOLUME_TOP ? e->data[l->at] : -1;
    if (l->have && l->len == e->len) {
        for (i = 0; i < n; ++i) if (e->data[i] != l->last[i]) { ++many; moved = i; }
        if (many == 1) {
            int d = e->data[moved] - l->last[moved];
            if (d <= STEP_MAX && d >= -STEP_MAX && e->data[moved] <= VOLUME_TOP) {
                l->steps = moved == l->at ? l->steps + 1 : 1;
                l->at = moved;
            } else l->steps = 0;
        } else if (many) l->steps = 0;
    } else l->steps = 0;
    l->have = 1; l->len = e->len;
    for (i = 0; i < n; ++i) l->last[i] = e->data[i];
    if (l->steps < 2) return -1;
    l->settled = 1;
    return e->data[l->at];
}
#endif
