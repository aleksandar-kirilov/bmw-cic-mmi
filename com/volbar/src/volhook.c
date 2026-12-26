/* libvolhook.so, loaded into HmiMain by VolBar.so: is told of every message for HmiMain's audio master, by HmiMain itself.
 *
 * HmiMain has one object per value of the audio master (CPxyAudioMaster::CVolumeActual and others). A value comes in through
 * entry 8 of the object's vtable, as for the CarPlay plugin's GPS and button hooks. That entry is replaced by hook(), which
 * calls HmiMain's own function first, copies the message into shared memory and wakes the bar. Nothing is polled.
 *
 * No addresses of a build in here: the classes are found by name in HmiMain's own symbol table, and an entry is only
 * replaced when the class has the same base as CPxyVehicle::CDippedBeam (entries 5 and 15 are the base's own).
 *
 * HmiMain only gets a value it asked for. If CVolumeActual has none 20 s after the start, its object is looked for once
 * and asked to report changes (entry 15, HmiMain's own function), on the HMI thread. */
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
#define ASK_MARK VB_DIR "/state/ask.run"       /* there while asking: found at a start, asking ended badly */
#ifndef WAIT_FOR_VALUE_S
#define WAIT_FOR_VALUE_S 20               /* seconds */
#define ASK_WATCH_S 15
#endif
#define DONORS 6
#define LOG_MAX 1000000                        /* hook.log starts anew */

int devctl(int, int, void *, u32, int *);
typedef int (*in_fn)(void *, void *);
typedef int (*notify_fn)(void *);

static struct hooked { u32 vptr; in_fn orig; u32 *slot; u32 object; volatile u32 seen; int same_base; } H[VB_NAMES + DONORS];
static int nh, ndonor0;                        /* H[ndonor0..nh): only lend the HMI thread, for asking */
static struct vb_shared *S;
static int (*post)(void *);
static volatile u8 busy;
static int lg = -1, volume = -1;
static volatile int ask;                       /* 1 wanted, 2 running, 3 done */
static volatile int ask_rc, ask_why;

/* ---------- on HmiMain's thread: no files, no waiting ---------- */

static int take_lock(void)                     /* 1 = ours */
{
    int was;
    __asm__ __volatile__("tas.b @%1\n\tmovt %0" : "=r"(was) : "r"(&busy) : "t", "memory");
    return was;
}

static int readable(u32 a) { return a >= 0x07000000u && a < 0x70000000u; }
static u32 word(u32 a) { return *(volatile u32 *)a; }

static void note(int id, u32 self, struct vb_event *e)
{
    u32 i, n;
    if (!take_lock()) { ++S->dropped; return; }
    e->id = (u8)id;
    e->self = self;
    e->ms = now_ms();
    e->valid = word(self + AT_VALID) != 0;
    for (i = 0; i < VB_PROP; ++i) e->prop[i] = ((volatile u8 *)self)[VB_PROP_AT + i];
    n = S->head;
    S->ring[n & (VB_RING - 1)] = *e;
    __asm__ __volatile__("" : : : "memory");
    S->head = n + 1;
    busy = 0;
    post(S->sem);
}

static void do_ask(void)
{
    u32 o = H[volume].object, p;
    ask = 2;
    ask_why = 1;
    if (o && word(o) == H[volume].vptr && readable(p = word(o + AT_PROXY)) && !(p & 3)) {
        ask_why = 2;
        if (word(p + PROXY_STATE) == 2 && word(p + PROXY_LINK)) {
            ask_why = 0;
            ask_rc = ((notify_fn)((u32 *)(H[volume].vptr - 8))[E_NOTIFY])((void *)o);
        }
    }
    ask = 3;
}

static int hook(void *self, void *message)
{
    u32 v = *(u32 *)self, m = (u32)message, i, d;
    struct vb_event e;
    int id, rc;
    for (id = 0; id < nh && H[id].vptr != v; ++id) ;
    if (id == nh) return 0;                    /* cannot be: only tables listed in H lead here */
    H[id].object = (u32)self;
    if (id < ndonor0 && m) {                   /* before HmiMain's function: the message is whole then */
        e.block = *(u8 *)(m + 4); e.fn = *(u16 *)(m + 6); e.op = *(u8 *)(m + 8);
        d = word(m + 16); i = word(m + 24);
        e.len = i > 0xffff ? 0xffff : (u16)i;
        for (i = 0; i < VB_DATA; ++i) e.data[i] = i < e.len && e.len < 4096 && readable(d) ? ((u8 *)d)[i] : 0;
    }
    rc = H[id].orig(self, message);
    if (id < ndonor0 && m) { ++H[id].seen; note(id, (u32)self, &e); }
    if (ask == 1) do_ask();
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

static int add(u32 *vt, u32 bytes, const char *name, int donor)
{
    char b[200];
    u32 n = put_s(b, 0, donor ? "donor " : "class "), i;
    struct hooked *h = &H[nh];
    int same = bytes >= VT_BYTES && vt[E_ADD] == ref_add && vt[E_NOTIFY] == ref_notify;
    n = put_i(b, n, nh); b[n++] = ' ';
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
    ++nh;
    return 1;
}

static void find_classes(void)
{
    static const char master[] = "_ZTVN15CPxyAudioMaster";
    static const char *const donor[DONORS] = {
        "_ZTVN11CPxyVehicle9CCarSpeedE", "_ZTVN11CPxyVehicle10CCarSpeed2E", "_ZTVN11CPxyVehicle7CDimmerE",
        "_ZTVN11CPxyVehicle13CLCDLuminanceE", "_ZTVN11CPxyVehicle13CEngineStatusE", "_ZTVN11CPxyVehicle8CMileageE"};
    char b[260];
    u32 i, n, told = 0;
    int k;
    for (i = 1; i < nsyms; ++i) {
        const struct sym *y = &syms[i];
        const char *s = strings + y->name;
        if (!y->section || !y->value) continue;
        if ((y->info & 15) == 2) {             /* functions: only their names, for later */
            if (told < 300 && has(s, "AudioMaster") && has(s, "olume") && starts(s, "_Z")) {
                for (n = 0; s[n] && n < 200; ++n) ;
                if (n == 200) continue;
                n = put_s(b, 0, "function "); n = put_x(b, n, abs_of(y->value), 8); b[n++] = ' ';
                line(b, put_s(b, n, s)); ++told;
            }
            continue;
        }
        if (!starts(s, "_ZTVN")) continue;
        if (!starts(s, master)) {
            if (told < 300 && (has(s, "Volume") || has(s, "Mute"))) {
                for (n = 0; s[n] && n < 200; ++n) ;
                if (n == 200) continue;
                line(b, put_s(b, put_s(b, 0, "other class "), s)); ++told;
            }
            continue;
        }
        if (nh >= VB_NAMES) { say("more classes than there is room for"); break; }
        s += sizeof master - 1;
        while (*s >= '0' && *s <= '9') ++s;    /* the length in front of the name */
        if (add((u32 *)abs_of(y->value), y->size, s, 0)) {
            k = nh - 1;
            for (n = 0; s[n] && s[n + 1] && n < VB_NAME_LEN - 1; ++n) S->names[k][n] = s[n];
            S->names[k][n] = 0;
            if (equal(S->names[k], "CVolumeActual")) volume = k;
        }
    }
    ndonor0 = nh;
    for (i = 1; i < nsyms; ++i)
        for (k = 0; k < DONORS; ++k)
            if (syms[i].section && syms[i].value && equal(strings + syms[i].name, donor[k]))
                add((u32 *)abs_of(syms[i].value), syms[i].size, donor[k] + 5, 1);
}

static void describe(int id, u32 at, const u32 *o) /* one object, as it is now (a copy) */
{
    char b[260];
    u32 n = put_s(b, 0, "object "), i;
    n = put_i(b, n, id); b[n++] = ' ';
    n = put_s(b, n, S->names[id]); n = put_s(b, n, " at "); n = put_x(b, n, at, 8);
    n = put_s(b, n, " proxy "); n = put_x(b, n, o[AT_PROXY / 4], 8);
    n = put_s(b, n, " fn "); n = put_x(b, n, o[AT_FN / 4] & 0xffff, 4);
    n = put_s(b, n, " valid "); n = put_u(b, n, o[AT_VALID / 4]);
    n = put_s(b, n, " +116:");
    for (i = 0; i < VB_PROP; ++i) { b[n++] = ' '; n = put_x(b, n, ((const u8 *)o)[VB_PROP_AT + i], 2); }
    line(b, n);
}

/* Once: HmiMain's own data (never devices or stacks), read through /proc so that nothing can fault. */
#define MAPS 1200
#define CHUNK 32768
static u32 maps[MAPS * 12], chunk[CHUNK / 4], one[(VB_PROP_AT + VB_PROP) / 4];
static int proc_open(void)
{
    char b[40];
    u32 n = put_s(b, 0, "/proc/");
    n = put_i(b, n, getpid());
    b[put_s(b, n, "/as")] = 0;
    return open(b, O_RD);
}
static void search(int objects)                /* 1: the classes' objects, 0: the build's name */
{
    int fd = proc_open(), n = 0, i, k, found = 0;
    u32 kb = 0, at, o, w, lo = ~0u, hi = 0, end;
    char b[160];
    if (fd < 0 || devctl(fd, 0x40300802 /* DCMD_PROC_MAPINFO */, maps, sizeof maps, &n) != 0) {
        say("no list of HmiMain's memory");
        if (fd >= 0) close(fd);
        return;
    }
    if (n > MAPS) n = MAPS;
    for (k = 0; k < ndonor0; ++k) { if (H[k].vptr < lo) lo = H[k].vptr; if (H[k].vptr > hi) hi = H[k].vptr; }
    for (i = 0; i < n && kb < 98304 && !(found && !objects); ++i) {
        const u32 *m = maps + i * 12;          /* address (64 bit), size (64 bit), flags */
        if (m[1] || m[3] || (m[4] & 0x11000)) continue;            /* MAP_PHYS, MAP_STACK */
        if (objects ? (m[4] & 0x303) != 0x302 : (m[4] & 0x100) == 0 || m[0] < 0x08000000u || m[0] >= 0x0a000000u) continue;
        for (at = m[0], end = m[0] + m[2]; at < end; at += CHUNK) {
            u32 want = end - at < CHUNK ? end - at : CHUNK;
            if (lseek(fd, (long)at, 0) != (long)at || read(fd, chunk, want) != (int)want) continue;
            kb += want >> 10;
            for (o = 0; o + 4 <= want; o += 4) {
                w = chunk[o >> 2];
                if (!objects) {                /* "CIC_L6_1107_Release B1107-..." */
                    if (w != 0x5f434943u || ((u8 *)chunk)[o + 4] != 'L' || o + 100 > want) continue;
                    k = (int)put_s(b, 0, "HmiMain ");
                    for (w = 0; w < 90; ++w) { char c = ((char *)chunk)[o + w]; if (c < ' ' || c > '~') break; b[k++] = c; }
                    line(b, (u32)k);
                    found = 1;
                    break;
                }
                if (w < lo || w > hi) continue;
                for (k = 0; k < ndonor0 && H[k].vptr != w; ++k) ;
                w = at + o;
                if (k == ndonor0 || found >= 100) continue;
                if ((w >= (u32)H && w < (u32)(H + VB_NAMES + DONORS)) || (w >= (u32)chunk && w < (u32)chunk + CHUNK)) continue;
                /* the copy may be old by now: read again, and still not touched directly */
                if (lseek(fd, (long)w, 0) != (long)w || read(fd, one, sizeof one) != (int)sizeof one || one[0] != H[k].vptr) continue;
                if ((one[AT_PROXY / 4] && !readable(one[AT_PROXY / 4])) || (one[AT_PROXY / 4] & 3)) continue;
                ++found;
                describe(k, w, one);
                if (!H[k].object) H[k].object = w;
            }
            if (found && !objects) break;
            usleep(3000);
        }
    }
    close(fd);
    i = (int)put_s(b, 0, "searched KB "); i = (int)put_u(b, (u32)i, kb);
    i = (int)put_s(b, (u32)i, " found "); line(b, put_i(b, (u32)i, found));
}

static void ask_for_changes(void)
{
    char b[80];
    int fd, i;
    u32 n;
    if (volume < 0) { say("no CVolumeActual to ask"); return; }
    if (!H[volume].object) { say("CVolumeActual has no object: not asked"); return; }
    if (word(H[volume].object + AT_VALID)) { say("CVolumeActual has a value: HmiMain is told already"); return; }
    if (!word(H[volume].object + AT_PROXY)) { say("CVolumeActual was not added to its proxy: not asked"); return; }
    if (access(ASK_MARK, 0) == 0) { say("asking ended badly at an earlier start: not asked"); return; }
    if ((fd = open(ASK_MARK, O_WR | O_CREATE | O_TRUNCATE, 0644)) < 0) { say("no mark, not asked"); return; }
    write(fd, "1\n", 2); fsync(fd); close(fd);
    ask = 1;
    for (i = 0; i < 1200 && ask != 3; ++i) usleep(100000);          /* the car speaks up within seconds */
    if (ask != 3) { ask = 0; usleep(200000); }
    if (ask != 3) say("asking: no message came to lend HmiMain's thread");
    else {
        n = put_s(b, 0, ask_why ? "asking: not possible, reason " : "asked to be told of changes, answer ");
        line(b, put_i(b, n, ask_why ? ask_why : ask_rc));
        usleep(ASK_WATCH_S * 1000000);         /* still alive: it was fine */
    }
    unlink(ASK_MARK);
    say("asking is over");
}

static void drop_donors(void)
{
    int k;
    for (k = ndonor0; k < nh; ++k) if (*H[k].slot == (u32)hook) *H[k].slot = (u32)H[k].orig;
}

__attribute__((visibility("default"))) void volhook_run(void)
{
    void *self = dlopen(0, NOW), *libc = dlopen(VB_LIBC, NOW);
    u32 *ref;
    int fd, k, i;
    char b[80];
    if (nh) return;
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
    for (k = 0; k < nh; ++k) *H[k].slot = (u32)hook;                /* one aligned store each */
    k = (int)put_s(b, 0, "hooked "); line(b, put_i(b, (u32)k, nh));
    if (lg >= 0) fsync(lg);
    search(0);
    for (i = 0; i < WAIT_FOR_VALUE_S && !(volume >= 0 && H[volume].seen); ++i) usleep(1000000);
    search(1);
    if (volume >= 0 && H[volume].seen) say("CVolumeActual comes by itself"); else ask_for_changes();
    drop_donors();
    say("start done");
out:
    if (lg >= 0) { fsync(lg); close(lg); lg = -1; }
}
__attribute__((visibility("hidden"))) void on_load(void) {}
