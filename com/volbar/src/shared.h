/* What the hook (inside HmiMain) and the bar (its own process) share: a ring of messages in shared memory and a
 * semaphore. The hook only copies and posts; everything slow is done by the bar. The bar makes it. */
#ifndef VB_SHARED_H
#define VB_SHARED_H
#include "plat.h"
#ifndef VB_DIR
#define VB_DIR "/mnt/hbdebug/volbar"
#endif
#define VB_LOGS VB_DIR "/logs"
#ifndef VB_SHM
#define VB_SHM "/volbar"
#endif
#ifndef VB_READY
#define VB_READY "/tmp/volbar.ready"          /* the bar has made it: start.sh lets the hook in */
#endif
#define VB_MAGIC 0x31424c56u
#define VB_RING 128                            /* a power of two */
#define VB_TABLE_MAX 10
#define VOLUME_TOP 100
#define OP_STATUS 12                           /* MOST: the value */

#define VB_APP 60                              /* in the manager: the application in front (CarPlay's camera guard reads it) */

enum { VB_VOLUME, VB_TABLE, VB_KINDS };        /* CVolumeActual; the audio connections */
struct vb_event {
    u32 ms, self;                              /* self: which of HmiMain's objects of the class */
    u16 len;                                   /* the message's */
    u8 kind, op, value;                        /* value: the first byte (volume); 1 = muted (connections) */
    u8 count, valid;                           /* connections: how many; HmiMain says that it has them */
    struct { u16 id; u8 state; } table[VB_TABLE_MAX];
};
struct vb_shared {
    volatile u32 magic;
    u32 sem[8];                                /* sem_t: 8 bytes on QNX, 16 in the tests */
    volatile u32 head;                         /* events ever written */
    volatile u32 dropped;
    volatile u32 asks;                         /* how often CVolumeActual was asked to report changes */
    volatile u32 ask_ms;                       /* when, the last time */
    volatile int ask_why, ask_rc;              /* the last one: 0 or why not; HmiMain's answer */
    volatile u32 pid, app_at, app_vptr;        /* HmiMain's application manager, for the bar to read; app_at 0: not found */
    struct vb_event ring[VB_RING];
};
#endif
