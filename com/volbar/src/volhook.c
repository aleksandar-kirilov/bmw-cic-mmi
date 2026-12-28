/* libvolhook.so, loaded into HmiMain by VolBar.so: is told of the volume and of mute by HmiMain itself.
 *
 * HmiMain has one object per value (CPxyAudioMaster::CVolumeActual and others). A value comes in through entry 8 of the
 * object's vtable. That entry is replaced by hook(), which calls HmiMain's own function first, copies the message into
 * shared memory and wakes the bar. Nothing is polled.
 *
 * No addresses of a build in here: the classes are found by name in HmiMain's own symbol table, and an entry is only
 * replaced when the class has the same base as CPxyVehicle::CDippedBeam (entries 5 and 15 are the base's own).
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
#define LIGHTS 3
#define LIGHT_MARK VB_DIR "/state/light.run"   /* as ASK_MARK, for the car's lights */
#ifndef LIGHT_WAIT_S
#define LIGHT_WAIT_S 10                        /* do their values come unasked? */
#endif
#define LOG_MAX 1000000                        /* hook.log starts anew */

int devctl(int, int, void *, u32, int *);
typedef int (*in_fn)(void *, void *);
typedef int (*notify_fn)(void *);

static struct hooked { u32 vptr; in_fn orig; u32 *slot; u32 object; volatile u32 seen; } H[VB_NAMES + DONORS];
static int nh, ndonor0;                        /* H[ndonor0..nh): only lend the HMI thread, for asking */
static int table = -1;                         /* the connection table's class */
static struct vb_shared *S;
static int (*post)(void *);
static volatile u8 busy;
static int lg = -1, volume = -1;
static volatile int may_ask, asked;            /* set by our thread; set once it worked */
static volatile u32 last_call, last_ask;
static volatile int want;
static int light[LIGHTS], nlight;              /* the car's lights, for the log: is one of them day and night? */
static volatile int light_may, light_asked[LIGHTS], light_rc[LIGHTS];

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
    for (i = 0; i < VB_PROP; ++i) e->prop[i] = 0;
    if (!e->valid || !readable(a) || (a & 3)) { e->valid = 0; return; }
    e->prop[0] = (u8)n;
    for (i = 0; i < n; ++i) {
        c = *(volatile u16 *)(a + 8 * i);
        if (c == MUTE_ID) e->prop[VB_MUTED] = 1;
        if (i >= VB_TABLE_MAX) continue;
        e->prop[1 + 3 * i] = (u8)(c >> 8); e->prop[2 + 3 * i] = (u8)c; e->prop[3 + 3 * i] = (u8)word(a + 8 * i + 4);
    }
}

static void note(int id, u32 self, struct vb_event *e)
{
    u32 i, n;
    if (!take_lock()) { ++S->dropped; return; }
    e->id = (u8)id;
    e->self = self;
    e->ms = now_ms();
    e->valid = word(self + AT_VALID) != 0;
    if (id == table) table_of(self, e);
    else for (i = 0; i < VB_PROP; ++i) e->prop[i] = ((volatile u8 *)self)[VB_PROP_AT + i];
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

static void ask_a_light(void)                  /* one at a time; those that came unasked are left alone */
{
    int i;
    for (i = 0; i < nlight; ++i) {
        if (light_asked[i] || connected(light[i]) != 1 || !take_lock()) continue;
        light_asked[i] = 1;
        busy = 0;
        light_rc[i] = ask(light[i]);
        return;
    }
}

static void ask_if_due(void)
{
    u32 t = now_ms();
    int c = connected(volume), i;
    if (t - last_call > SILENT_MS || c != 1) want = 1;
    last_call = t;
    if (asked && !H[volume].seen && t - last_ask > NO_ANSWER_MS) want = 1;
    if (!want || t - last_ask < (asked ? ASK_GAP_MS : EARLY_GAP_MS) || !take_lock()) return;
    last_ask = t;
    S->ask_why = 1 - c;
    if (c == 1) want = 0;
    busy = 0;                                  /* before the call: the value may come from within it */
    if (c != 1) return;
    S->ask_ms = t;                             /* before: what comes now is the answer, not the knob */
    S->ask_rc = ask(volume);
    for (i = 0; i < nlight; ++i) if (light_asked[i] == 1) light_asked[i] = 0; /* they were silent as well */
    asked = 1;
    ++S->asks;
    post(S->sem);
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
    if (may_ask) ask_if_due();
    if (light_may) ask_a_light();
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

#define FIRST_LIGHT 7
static void find_classes(void)
{
    static const struct { const char *symbol, *name; } wanted[] = {
        {"_ZTVN15CPxyAudioMaster13CVolumeActualE", "CVolumeActual"},
        {"_ZTVN15CPxyAudioMaster12CAMGenVolumeE", "CAMGenVolume"},
        {"_ZTVN20CPxyConnectionMaster27CHighSyncConnectionTableExtE", VB_TABLE},
        /* only for the log: who else is told when the volume knob is pushed? */
        {"_ZTVN15CPxyAudioMaster19CAudioMasterControlE", "CAudioMasterControl"},
        {"_ZTVN15CPxyAudioMaster30CAudioMasterComfortMuteControlE", "CAudioMasterComfortMuteControl"},
        {"_ZTVN17CPxyCECenterStack20CAudioVolumeButtonCSE", "CAudioVolumeButtonCS"},
        {"_ZTVN22CPxyControlElementsMFL18CAudioVolumeButtonE", "CAudioVolumeButtonMFL"},
        /* only for the log: the car's lights (FIRST_LIGHT) */
        {"_ZTVN11CPxyVehicle11CDippedBeamE", "CDippedBeam"},
        {"_ZTVN11CPxyVehicle7CDimmerE", "CDimmer"},
        {"_ZTVN11CPxyVehicle13CLCDLuminanceE", VB_LCD}};
    static const char *const donor[DONORS] = {
        "_ZTVN11CPxyVehicle9CCarSpeedE", "_ZTVN11CPxyVehicle10CCarSpeed2E",
        "_ZTVN11CPxyVehicle13CEngineStatusE", "_ZTVN11CPxyVehicle8CMileageE"};
    u32 i, k;
    int v;
    for (k = 0; k < sizeof wanted / sizeof wanted[0]; ++k)
        for (i = 1; i < nsyms; ++i) {
            if (!syms[i].section || !syms[i].value || !equal(strings + syms[i].name, wanted[k].symbol)) continue;
            v = nh;
            if (add((u32 *)abs_of(syms[i].value), syms[i].size, wanted[k].name, 0)) {
                S->names[v][put_s(S->names[v], 0, wanted[k].name)] = 0;
                if (k == 0) volume = v;
                if (k == 2) table = v;
                if (k >= FIRST_LIGHT) light[nlight++] = v;
            }
            break;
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
enum { A_BUILD, A_OBJECT, A_APP };             /* the build's name; an object of class id; the application manager */
static void search(int what, int id)
{
    int fd = proc_open(), n = 0, i, k, found = 0;
    u32 kb = 0, at, o, w, end;
    char b[160];
    if (fd < 0 || devctl(fd, 0x40300802 /* DCMD_PROC_MAPINFO */, maps, sizeof maps, &n) != 0) {
        say("no list of HmiMain's memory");
        if (fd >= 0) close(fd);
        return;
    }
    if (n > MAPS) n = MAPS;
    for (i = 0; i < n && kb < 98304 && !found; ++i) {
        const u32 *m = maps + i * 12;          /* address (64 bit), size (64 bit), flags */
        if (m[1] || m[3] || (m[4] & 0x11000)) continue;            /* MAP_PHYS, MAP_STACK */
        if (what == A_OBJECT ? (m[4] & 0x303) != 0x302 : (m[4] & 0x100) == 0 || m[0] < 0x08000000u || m[0] >= 0x0a000000u) continue;
        if (what == A_APP && !(m[4] & 0x200)) continue;            /* it is one of HmiMain's own variables */
        for (at = m[0], end = m[0] + m[2]; at < end; at += CHUNK) {
            u32 want = end - at < CHUNK ? end - at : CHUNK;
            if (lseek(fd, (long)at, 0) != (long)at || read(fd, chunk, want) != (int)want) continue;
            kb += want >> 10;
            for (o = 0; o + 4 <= want; o += 4) {
                w = chunk[o >> 2];
                if (what == A_BUILD) {                /* "CIC_L6_1107_Release B1107-..." */
                    if (w != 0x5f434943u || ((u8 *)chunk)[o + 4] != 'L' || ((u8 *)chunk)[o + 5] > '9' || o + 100 > want) continue;
                    k = (int)put_s(b, 0, "HmiMain ");
                    for (w = 0; w < 90; ++w) { char c = ((char *)chunk)[o + w]; if (c < ' ' || c > '~') break; b[k++] = c; }
                    line(b, (u32)k);
                    found = 1;
                    break;
                }
                if (what == A_APP) {
                    w = at + o;
                    if (chunk[o >> 2] != S->app_vptr || (w >= (u32)chunk && w < (u32)chunk + CHUNK) || (w >= (u32)one && w < (u32)one + sizeof one)) continue;
                    if (lseek(fd, (long)w, 0) != (long)w || read(fd, one, sizeof one) != (int)sizeof one) continue;
                    if (one[0] != S->app_vptr || one[VB_APP / 4] > 63) continue;
                    k = (int)put_s(b, 0, "application manager at "); k = (int)put_x(b, (u32)k, w, 8);
                    k = (int)put_s(b, (u32)k, " in front "); line(b, put_u(b, (u32)k, one[VB_APP / 4]));
                    S->app_at = w;
                    found = 1;
                    break;
                }
                if (w != H[id].vptr) continue;
                w = at + o;
                if ((w >= (u32)H && w < (u32)(H + VB_NAMES + DONORS)) || (w >= (u32)chunk && w < (u32)chunk + CHUNK)) continue;
                /* the copy may be old by now: read again, and still not touched directly */
                if (lseek(fd, (long)w, 0) != (long)w || read(fd, one, sizeof one) != (int)sizeof one || one[0] != H[id].vptr) continue;
                /* copies of old objects are on stacks and in freed memory */
                if (!readable(one[AT_PROXY / 4]) || (one[AT_PROXY / 4] & 3) || one[AT_VALID / 4] > 1 || (one[AT_FN / 4] & 0xf000)) continue;
                found = 1;
                describe(id, w, one);
                H[id].object = w;
                break;
            }
            if (found) break;
            usleep(3000);
        }
    }
    close(fd);
    i = (int)put_s(b, 0, "searched KB "); i = (int)put_u(b, (u32)i, kb);
    i = (int)put_s(b, (u32)i, " found "); line(b, put_i(b, (u32)i, found));
}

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
    if (volume < 0) { say("no CVolumeActual to ask"); return; }
    for (i = 0; i < 30 && !H[volume].object; ++i) { if (i) usleep(2000000); search(A_OBJECT, volume); } /* made late: look again */
    if (!H[volume].object) { say("CVolumeActual has no object: not asked"); return; }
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

static void see_the_lights(void)               /* last of all, and only for the log */
{
    static const char *const about[] = {"Light", "Lamp", "Beam", "Dim", "Lumin", "Night", "Brightness"};
    char b[200];
    u32 i, k, n;
    int j, due = 0;
    for (i = 1; i < nsyms; ++i) {
        const char *s = strings + syms[i].name;
        if (!syms[i].section || !has(s, "_ZTVN") || !has(s, "CPxy")) continue;
        for (k = 0; k < sizeof about / sizeof about[0] && !has(s, about[k]); ++k) ;
        if (k == sizeof about / sizeof about[0]) continue;
        for (n = put_s(b, 0, "about light: "); *s && n < 190; ++s) b[n++] = *s;
        line(b, n);
    }
    if (!asked) return;                        /* asking works for the volume: only then for these */
    usleep(LIGHT_WAIT_S * 1000000);
    for (j = 0; j < nlight; ++j) {
        light_asked[j] = 2;                    /* comes unasked, or has no object: never asked */
        n = put_s(b, 0, S->names[light[j]]); n = put_s(b, n, " came unasked: "); line(b, put_u(b, n, H[light[j]].seen));
        if (H[light[j]].seen) continue;
        search(A_OBJECT, light[j]);
        if (H[light[j]].object) { light_asked[j] = 0; ++due; }
    }
    if (!due || !mark(LIGHT_MARK)) return;
    light_may = 1;
    usleep(ASK_WATCH_S * 1000000);
    for (j = 0; j < nlight; ++j) {
        if (light_asked[j] == 2) continue;
        n = put_s(b, 0, S->names[light[j]]); n = put_s(b, n, light_asked[j] ? " asked, answer " : " not asked yet, ");
        n = put_i(b, n, light_rc[j]); n = put_s(b, n, " came since: "); line(b, put_u(b, n, H[light[j]].seen));
    }
    unlink(LIGHT_MARK);
}

__attribute__((visibility("default"))) void volhook_run(void)
{
    void *self = dlopen(0, NOW), *libc = dlopen(VB_LIBC, NOW);
    u32 *ref;
    int fd, k;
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
    ref = (u32 *)dlsym(self, "_ZTV22CHmiApplicationManager");
    if (ref) { S->pid = (u32)getpid(); S->app_vptr = (u32)(ref + 2); search(A_APP, 0); }
    let_ask();
    search(A_BUILD, 0);                           /* only for the log, and slow: after what the bar waits for */
    if (ref && !S->app_at) search(A_APP, 0);
    see_it_asked();
    if (ref && !S->app_at) search(A_APP, 0);
    if (!S->app_at) say("no application manager: the bar stays away from any video");
    see_the_lights();
    say("start done");
out:
    if (lg >= 0) { fsync(lg); close(lg); lg = -1; }
}
__attribute__((visibility("hidden"))) void on_load(void) {}
