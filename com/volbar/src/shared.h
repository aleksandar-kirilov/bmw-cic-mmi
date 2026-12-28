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
#define VB_NAMES 48
#define VB_NAME_LEN 40
#define VB_DATA 16
#define VB_PROP 32
#define VB_PROP_AT 116                         /* the property's bytes kept: from here on in HmiMain's object */
#define VB_TABLE "Connections"                 /* the audio connections; its prop[]: count, then id (2 bytes) and state each */
#define VB_LCD "CLCDLuminance"                 /* may change all the time */
#define VB_TABLE_MAX 10
#define VB_MUTED (VB_PROP - 1)                 /* its prop[] there: 1 while HmiMain lists the mute connection */
#define OP_STATUS 12                           /* MOST: the value */

#define VB_APP 60                              /* in the manager: the application in front (CarPlay's camera guard reads it) */

struct vb_event {
    u32 ms, self;
    u16 fn;
    u8 id, block, op, valid;                   /* id: names[]; valid: HmiMain says it has a value */
    u16 len;
    u8 data[VB_DATA], prop[VB_PROP];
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
    char names[VB_NAMES][VB_NAME_LEN];
    struct vb_event ring[VB_RING];
};
#endif
