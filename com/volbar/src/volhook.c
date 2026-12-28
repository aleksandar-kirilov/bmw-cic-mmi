/* libvolhook.so, loaded into HmiMain by VolBar.so: is told of the volume and of mute by HmiMain itself.
 *
 * HmiMain has one object per value (CPxyAudioMaster::CVolumeActual and others). A value comes in through entry 8 of the
 * object's vtable. That entry is replaced by hook(), which calls HmiMain's own function first, copies the message into
 * shared memory and wakes the bar. Nothing is polled.
 *
 * No addresses of a build in here: the classes are found by name in HmiMain's own symbol table, and an entry is only
 * replaced when the class has the same base as CPxyVehicle::CDippedBeam (entries 5 and 15 are the base's own). That one is
 * only read: CarPlay's "Dark mode" (from 2026.12.19 on) needs its entry 8, and CDayNight_ChangeOver's, as HmiMain made them.
 *
 * HmiMain does not ask the car for the volume (seen on a CIC: no message until asked, then each step within a few ms). So
 * its object is looked for once and asked to report changes (entry 15, HmiMain's own function), on the HMI thread: hook()
 * does it when some value comes in, the car's speed for one. It asks again when the values were silent for a while or the
 * proxy was not connected, as after the car slept. */
#include "shared.h"

#define E_ADD 5
#define E_IN 8
#define E_NOTIFY 15
#define VT_BYTES ((E_NOTIFY + 1) * 4)
#define AT_PROXY 20                            /* in the object: the proxy it was added to */
#define AT_FN 28
#define AT_VALID 100
#define PROXY_LINK 52
#define PROXY_STATE 88                         /* 2 = connected */
#define ASK_MARK VB_DIR "/state/ask.run"       /* there while asking: found at two starts, asking ends badly */
#ifndef ASK_WATCH_S
#define ASK_WATCH_S 15                         /* the mark stays that long after the first time */
#endif
#define SILENT_MS 5000                         /* no value for so long: the car may have slept, ask again */
#define ASK_GAP_MS 3000
#define EARLY_GAP_MS 1000                      /* until it was asked once: the proxy may not be connected yet */
#define NO_ANSWER_MS 8000                      /* asked, and never a value: again (it comes within some ms) */
#define MUTE_ID 0x08                           /* listed next to the source while muted; seen on a CIC, and 0x12 never was */
#define TABLE_COUNT 116                        /* the connection table's object: how many, and where */
#define TABLE_ENTRIES 132
#define DONORS 4
#define LOG_MAX 1000000                        /* hook.log starts anew */

int devctl(int, int, void *, u32, int *);
typedef int (*in_fn)(void *, void *);
typedef int (*notify_fn)(void *);

static struct hooked { u32 vptr; in_fn orig; u32 *slot; u32 object; volatile u32 seen; } H[VB_KINDS + DONORS];
static int nh = VB_KINDS;                      /* H[VB_KINDS..nh): only lend the HMI thread, for asking */
static struct vb_shared *S;
static int (*post)(void *);
static volatile u8 busy;
static int lg = -1;
static volatile int may_ask, asked;            /* set by our thread; set once it worked */
static volatile u32 last_call, last_ask;
static volatile int want;

/* ---------- on HmiMain's thread: no files, no waiting ---------- */

static int take_lock(void)                     /* 1 = ours */
{
    int was;
    __asm__ __volatile__("tas.b @%1\n\tmovt %0" : "=r"(was) : "r"(&busy) : "t", "memory");
    return was;
}

static int readable(u32 a) { return a >= 0x07000000u && a < 0x70000000u; }
static u32 word(u32 a) { return *(volatile u32 *)a; }

static void table_of(u32 self, struct vb_event *e) /* 8 bytes an entry: id, state */
{
    u32 n = *(volatile u8 *)(self + TABLE_COUNT), a = word(self + TABLE_ENTRIES), i, c;
    e->valid = word(self + AT_VALID) != 0 && readable(a) && !(a & 3);
    e->count = e->valid ? (u8)n : 0;
    e->value = 0;
    for (i = 0; i < e->count; ++i) {
        c = *(volatile u16 *)(a + 8 * i);
        if (c == MUTE_ID) e->value = 1;
        if (i < VB_TABLE_MAX) { e->table[i].id = (u16)c; e->table[i].state = (u8)word(a + 8 * i + 4); }
    }
}

static void note(int kind, u32 self, struct vb_event *e)
{
    u32 n;
    if (!take_lock()) { ++S->dropped; return; }
    e->kind = (u8)kind;
    e->self = self;
    e->ms = now_ms();
    if (kind == VB_TABLE) table_of(self, e);
    n = S->head;
    S->ring[n & (VB_RING - 1)] = *e;
    __asm__ __volatile__("" : : : "memory");
    S->head = n + 1;
    busy = 0;
    post(S->sem);
}

static int connected(int id)                   /* the object's proxy; -1: the object is not what it was */
{
    u32 o = H[id].object, p;
    if (!o || word(o) != H[id].vptr || !readable(p = word(o + AT_PROXY)) || (p & 3)) return -1;
    return word(p + PROXY_STATE) == 2 && word(p + PROXY_LINK);
}

static int ask(int id) { return ((notify_fn)((u32 *)(H[id].vptr - 8))[E_NOTIFY])((void *)H[id].object); }

static void ask_if_due(void)
{
    u32 t = now_ms();
    int c = connected(VB_VOLUME);
    if (t - last_call > SILENT_MS || c != 1) want = 1;
    last_call = t;
    if (asked && !H[VB_VOLUME].seen && t - last_ask > NO_ANSWER_MS) want = 1;
    if (!want || t - last_ask < (asked ? ASK_GAP_MS : EARLY_GAP_MS) || !take_lock()) return;
    last_ask = t;
    S->ask_why = 1 - c;
    if (c == 1) want = 0;
    busy = 0;                                  /* before the call: the value may come from within it */
    if (c != 1) return;
    S->ask_ms = t;                             /* before: what comes now is the answer, not the knob */
    S->ask_rc = ask(VB_VOLUME);
    asked = 1;
    ++S->asks;
    post(S->sem);
}

static int hook(void *self, void *message)
{
    u32 v = *(u32 *)self, m = (u32)message, d;
    struct vb_event e;
    int id, rc;
    for (id = 0; id < nh && H[id].vptr != v; ++id) ;
    if (id == nh) return 0;                    /* cannot be: only tables listed in H lead here */
    H[id].object = (u32)self;
    if (id < VB_KINDS && m) {                  /* before HmiMain's function: the message is whole then */
        e.op = *(u8 *)(m + 8);
        d = word(m + 16);
        e.len = word(m + 24) > 0xffff ? 0xffff : (u16)word(m + 24);
        e.value = e.len && readable(d) ? *(u8 *)d : 0;
        e.count = 0; e.valid = 1;
    }
    rc = H[id].orig(self, message);
    if (id < VB_KINDS && m) { ++H[id].seen; note(id, (u32)self, &e); }
    if (may_ask) ask_if_due();
    return rc;
}

/* ---------- on our own thread ---------- */

static void line(char *b, u32 n)
{
    static char out[420];
    u32 k = put_u(out, 0, now_ms());
    out[k++] = ' ';
    b[n] = 0;
    k = put_s(out, k, b);
    out[k++] = '\n';
    if (lg >= 0) write(lg, out, k);
}
static void say(const char *s) { char b[200]; line(b, put_s(b, 0, s)); }

struct link { u32 base; const char *name; const u32 *dyn; struct link *next; };
struct sym { u32 name, value, size; u8 info, other; u16 section; };
static const struct sym *syms;
static const char *strings;
static u32 nsyms, base;

static u32 abs_of(u32 v) { return v < base ? base + v : v; } /* QNX: HmiMain's are absolute already */

static int find_symbols(void *self)            /* HmiMain's own table: the first module */
{
    const u32 *dbg = (const u32 *)dlsym(self, "_r_debug"), *d, *hash = 0;
    const struct link *l = dbg ? (const struct link *)dbg[1] : 0;
    int i;
    if (!l || !l->dyn) return 0;
    base = l->base;
    for (d = l->dyn, i = 0; d[0] && i < 200; d += 2, ++i) {
        if (d[0] == 4) hash = (const u32 *)abs_of(d[1]);
        if (d[0] == 5) strings = (const char *)abs_of(d[1]);
        if (d[0] == 6) syms = (const struct sym *)abs_of(d[1]);
    }
    if (!hash || !strings || !syms || hash[1] > 500000u) return 0;
    nsyms = hash[1];
    return 1;
}

static u32 ref_add, ref_notify;                /* the base class's entries */

static int code(u32 a) { return a >= 0x08000000u && a < 0x0a000000u && !(a & 1); }

static int add(int id, u32 *vt, u32 bytes, const char *name) /* 1: H[id] is this class */
{
    char b[200];
    u32 n = put_s(b, 0, id < VB_KINDS ? "class " : "donor "), i;
    struct hooked *h = &H[id];
    int same = bytes >= VT_BYTES && vt[E_ADD] == ref_add && vt[E_NOTIFY] == ref_notify;
    n = put_s(b, n, name);
    n = put_s(b, n, " vtable "); n = put_x(b, n, (u32)vt, 8);
    n = put_s(b, n, " bytes "); n = put_u(b, n, bytes);
    if (!same || !code(vt[E_IN])) {
        n = put_s(b, n, " NOT hooked:");
        for (i = 0; i < bytes / 4 && i < 18; ++i) { b[n++] = ' '; n = put_x(b, n, vt[i], 8); }
        line(b, n);
        return 0;
    }
    n = put_s(b, n, " in "); n = put_x(b, n, vt[E_IN], 8);
    line(b, n);
    h->vptr = (u32)(vt + 2);
    h->orig = (in_fn)vt[E_IN];
    h->slot = vt + E_IN;
    return 1;
}

static void find_classes(void)
{
    static const char *const wanted[VB_KINDS + DONORS] = {
        "_ZTVN15CPxyAudioMaster13CVolumeActualE", "_ZTVN20CPxyConnectionMaster27CHighSyncConnectionTableExtE",
        "_ZTVN11CPxyVehicle9CCarSpeedE", "_ZTVN11CPxyVehicle10CCarSpeed2E",
        "_ZTVN11CPxyVehicle13CEngineStatusE", "_ZTVN11CPxyVehicle8CMileageE"};
    u32 i, k;
    for (i = 1; i < nsyms; ++i) {
        const char *s = strings + syms[i].name;
        if (!syms[i].section || !syms[i].value || !starts(s, "_ZTVN")) continue;
        for (k = 0; k < VB_KINDS + DONORS && !equal(s, wanted[k]); ++k) ;
        if (k < VB_KINDS || (k < VB_KINDS + DONORS && nh < VB_KINDS + DONORS))
            nh += add(k < VB_KINDS ? (int)k : nh, (u32 *)abs_of(syms[i].value), syms[i].size, s + 5) && k >= VB_KINDS;
    }
}

/* Once: HmiMain's own data (never devices or stacks), read through /proc so that nothing can fault. */
#define MAPS 1200
#define CHUNK 32768
static u32 maps[MAPS * 12], chunk[CHUNK / 4], one[AT_VALID / 4 + 1]; /* one: an object, up to its last word used */
static int proc_open(void)
{
    char b[40];
    u32 n = put_s(b, 0, "/proc/");
    n = put_i(b, n, getpid());
    b[put_s(b, n, "/as")] = 0;
    return open(b, O_RD);
}
static int within(u32 a, const void *p, u32 bytes) { return a - (u32)p < bytes; }

/* The object that begins with vptr, 0 if there is none: the application manager is one of HmiMain's own variables, a value's
 * object is on its heap. */
static u32 find(u32 vptr, int app)
{
    int fd = proc_open(), n = 0, i;
    u32 kb = 0, at, o, w, end, found = 0;
    char b[120];
    if (fd < 0 || devctl(fd, 0x40300802 /* DCMD_PROC_MAPINFO */, maps, sizeof maps, &n) != 0) {
        say("no list of HmiMain's memory");
        if (fd >= 0) close(fd);
        return 0;
    }
    if (n > MAPS) n = MAPS;
    for (i = 0; i < n && kb < 98304 && !found; ++i) {
        const u32 *m = maps + i * 12;          /* address (64 bit), size (64 bit), flags */
        if (m[1] || m[3] || (m[4] & 0x11000)) continue;            /* MAP_PHYS, MAP_STACK */
        if (app ? (m[4] & 0x300) != 0x300 || m[0] < 0x08000000u || m[0] >= 0x0a000000u : (m[4] & 0x303) != 0x302) continue;
        for (at = m[0], end = m[0] + m[2]; at < end && !found; at += CHUNK) {
            u32 want = end - at < CHUNK ? end - at : CHUNK;
            if (lseek(fd, (long)at, 0) != (long)at || read(fd, chunk, want) != (int)want) continue;
            kb += want >> 10;
            for (o = 0; o + 4 <= want && !found; o += 4) {
                w = at + o;
                if (chunk[o >> 2] != vptr || within(w, H, sizeof H) || within(w, chunk, CHUNK) || within(w, one, sizeof one)) continue;
                /* the copy may be old by now: read again, and still not touched directly */
                if (lseek(fd, (long)w, 0) != (long)w || read(fd, one, sizeof one) != (int)sizeof one || one[0] != vptr) continue;
                /* copies of old objects are on stacks and in freed memory */
                if (app ? one[VB_APP / 4] > 63 : !readable(one[AT_PROXY / 4]) || (one[AT_PROXY / 4] & 3) || one[AT_VALID / 4] > 1 ||
                    (one[AT_FN / 4] & 0xf000)) continue;
                found = w;
            }
            usleep(3000);
        }
    }
    close(fd);
    n = (int)put_s(b, 0, app ? "application manager at " : "CVolumeActual at ");
    n = (int)put_x(b, (u32)n, found, 8);
    n = (int)put_s(b, (u32)n, ", searched KB "); line(b, put_u(b, (u32)n, kb));
    return found;
}
static void find_app(void) { if (S->app_vptr && !S->app_at) S->app_at = find(S->app_vptr, 1); }

static int mark(const char *path)              /* 0: do not ask */
{
    char was = 0;
    int fd;
    if ((fd = open(path, O_RD)) >= 0) { read(fd, &was, 1); close(fd); }
    if (was == '2') { say("asking ended badly at two earlier starts: not asked"); return 0; }
    if ((fd = open(path, O_WR | O_CREATE | O_TRUNCATE, 0644)) < 0) { say("no mark, not asked"); return 0; }
    write(fd, was ? "2\n" : "1\n", 2); fsync(fd); close(fd);
    return 1;
}

static void let_ask(void)                      /* hook() may ask as soon as this is through */
{
    int i;
    if (!H[VB_VOLUME].slot) { say("no CVolumeActual to ask"); return; }
    for (i = 0; i < 30 && !H[VB_VOLUME].object; ++i) { /* made late: look again */
        if (i) usleep(2000000);
        H[VB_VOLUME].object = find(H[VB_VOLUME].vptr, 0);
    }
    if (!H[VB_VOLUME].object) { say("CVolumeActual has no object: not asked"); return; }
    if (!mark(ASK_MARK)) return;
    last_ask = now_ms() - ASK_GAP_MS;
    want = 1;
    may_ask = 1;                               /* from now on hook() asks, now and whenever it is due */
}

static void see_it_asked(void)
{
    char b[80];
    int i;
    if (!may_ask) return;
    for (i = 0; i < 1200 && !asked; ++i) usleep(100000);
    if (!asked) line(b, put_i(b, put_s(b, 0, "asking: not yet, reason "), S->ask_why));
    else {
        line(b, put_i(b, put_s(b, 0, "asked to be told of changes, answer "), S->ask_rc));
        usleep(ASK_WATCH_S * 1000000);         /* still alive: it was fine */
    }
    unlink(ASK_MARK);
    say("asking is over");
}

__attribute__((visibility("default"))) void volhook_run(void)
{
    void *self = dlopen(0, NOW), *libc = dlopen(VB_LIBC, NOW);
    u32 *ref;
    int fd, k, n;
    char b[80];
    if (S) return;
    lg = open(VB_LOGS "/hook.log", O_WR | O_CREATE | O_APPENDING, 0644);
    if (lg >= 0 && lseek(lg, 0, 2) > LOG_MAX) { close(lg); lg = open(VB_LOGS "/hook.log", O_WR | O_CREATE | O_TRUNCATE, 0644); }
    say("=== hook " VB_VERSION);
    fd = shm_open(VB_SHM, O_RW, 0666);
    S = fd < 0 ? 0 : (struct vb_shared *)mmap(0, sizeof *S, MAP_RW, MAP_SHARE, fd, 0);
    if (fd >= 0) close(fd);
    post = libc ? (int (*)(void *))dlsym(libc, "sem_post") : 0;
    if (!S || S == (void *)-1 || S->magic != VB_MAGIC || !post) { say("the bar is not there: nothing hooked"); goto out; }
    ref = self ? (u32 *)dlsym(self, "_ZTVN11CPxyVehicle11CDippedBeamE") : 0;
    if (!ref || !find_symbols(self)) { say("HmiMain's symbols not found: nothing hooked"); goto out; }
    ref_add = ref[E_ADD];
    ref_notify = ref[E_NOTIFY];
    if (!code(ref_add) || !code(ref_notify)) { say("HmiMain's base class not recognised: nothing hooked"); goto out; }
    find_classes();
    for (k = n = 0; k < nh; ++k) if (H[k].slot) { *H[k].slot = (u32)hook; ++n; } /* one aligned store each */
    line(b, put_i(b, put_s(b, 0, "hooked "), n));
    if (lg >= 0) fsync(lg);
    ref = (u32 *)dlsym(self, "_ZTV22CHmiApplicationManager");
    if (ref) { S->pid = (u32)getpid(); S->app_vptr = (u32)(ref + 2); }
    find_app();
    let_ask();
    find_app();
    see_it_asked();
    find_app();
    if (!S->app_at) say("no application manager: the bar stays away from any video");
    say("start done");
out:
    if (lg >= 0) { fsync(lg); close(lg); lg = -1; }
}
__attribute__((visibility("hidden"))) void on_load(void) {}
