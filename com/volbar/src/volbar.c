/* volbar: shows the volume when HmiMain is told of a change, and keeps the log. A process of its own, so HmiMain is not
 * touched by what goes wrong here. It sleeps until the hook wakes it (volhook.c); only while the bar is up (3 s after the last
 * change) does it look after its layer.
 *
 * The picture is on a hardware layer of its own, one that nobody uses, moved to the front while it is up. HmiMain's menu,
 * CarPlay, films and the camera are on other layers and are never written to. Under the camera and PDC the bar stays away.
 * usage: volbar */
#include "shared.h"
#include "learn.h"
#include "iphone.h"
#include "look.h"

int gf_dev_attach(void **, const char *, void *);
int gf_display_attach(void **, void *, int, void *);
int gf_layer_attach(void **, void *, int, unsigned);
void gf_layer_detach(void *);
int gf_layer_query_state(void *, void *);
void gf_layer_enable(void *);
void gf_layer_disable(void *);
void gf_layer_set_surfaces(void *, void **, int);
void gf_layer_set_src_viewport(void *, int, int, int, int);
void gf_layer_set_dst_viewport(void *, int, int, int, int);
void gf_layer_set_blending(void *, const void *);
void gf_layer_set_chroma(void *, const void *);
int gf_layer_update(void *, unsigned);
int gf_display_get_layer_order(void *, unsigned, unsigned *);
int gf_display_set_layer_order(void *, unsigned *, unsigned);
int gf_surface_create_layer(void **, void **, int, int, int, int, unsigned, void *, unsigned);
void gf_surface_free(void *);
int gf_context_create(void **);
void gf_context_free(void *);
int gf_context_set_surface(void *, void *);
unsigned gf_context_set_fgcolor(void *, unsigned);
int gf_draw_begin(void *);
void gf_draw_end(void *);
int gf_draw_rect(void *, int, int, int, int);
int gf_draw_flush(void *);

#define LAYERS 8
#define GF_TRIES 30                            /* one a second */
#define VIDEO 6                                /* camera, video and CarPlay */
#define BGRA 0x1420
#define PASSIVE 1                              /* layermanager owns the layers */
#define SHOW_MS 3000
#define TICK_MS 15                             /* while it is up: messages; the layer every LOOK_MS */
#define LOOK_MS 50
#define TOP_DEFAULT 60
#ifndef LCD_MS
#define LCD_MS 5000                            /* its messages in the log: not more often */
#endif
#define LEARNED VB_DIR "/learned.txt"
#ifndef CARPLAY_ON
#define CARPLAY_ON "/dev/shmem/cpl.route"      /* the CarPlay plugin: there while it holds the video route */
#endif
#define LOG_FILE VB_LOGS "/bar.log"
#define LOG_MAX 1000000

/* ---------- log ---------- */
static int lg = -1;
static u32 written;
static void line(char *b, u32 n)
{
    static char out[420];
    u32 k = put_u(out, 0, now_ms());
    out[k++] = ' ';
    b[n] = 0;
    k = put_s(out, k, b);
    out[k++] = '\n';
    if (lg >= 0 && written < LOG_MAX) { write(lg, out, k); written += k; }
}
static void say(const char *s) { char b[200]; line(b, put_s(b, 0, s)); }
static void say2(const char *s, int v, const char *t, int w)
{
    char b[200]; u32 n = put_i(b, put_s(b, 0, s), v);
    if (t) n = put_i(b, put_s(b, n, t), w);
    line(b, n);
}

/* ---------- our layer ---------- */
struct state { int on, src[4], dst[4]; };
static void *disp, *peek[LAYERS], *own, *surf, *ctx;
static struct state was;
static int nl, mine = -1, home = -1, shown, bar_y, no_key;
static u32 drawn[BAR_H][BAR_W];                /* what the surface holds */
static const u8 opaque[40] __attribute__((aligned(4))) = {[16] = 0xff};
static const u32 key_off[4] = {0}, key_on[4] = {1, CLEAR};
static int SX = 1280, SY = 480;

static int look_at(int n, struct state *s)
{
    static u32 q[128];
    int i;
    for (i = 0; i < 128; ++i) q[i] = 0;
    if (gf_layer_query_state(peek[n], q) != 0) return -1;
    s->on = q[0] != 0;
    for (i = 0; i < 4; ++i) { s->src[i] = (int)q[4 + i]; s->dst[i] = (int)q[8 + i]; }
    return 0;
}
static int bar_x(void) { return (SX - BAR_W) / 2; }
static int is_ours(const struct state *s)
{
    return s->dst[0] == bar_x() && s->dst[2] == bar_x() + BAR_W - 1 && s->dst[3] - s->dst[1] < BAR_H;
}

static int order(unsigned *o)
{
    int i; unsigned seen = 0;
    if (gf_display_get_layer_order(disp, (unsigned)nl, o) != 0) return -1;
    for (i = 0; i < nl; ++i) { if (o[i] >= (unsigned)nl) return -1; seen |= 1u << o[i]; }
    return seen == (1u << nl) - 1 ? 0 : -1;
}
static int move_to(int to)                     /* our layer to that place, the last one is the front */
{
    unsigned o[LAYERS + 1];
    int i, at = -1;
    if (order(o) != 0) return -1;
    for (i = 0; i < nl; ++i) if (o[i] == (unsigned)mine) at = i;
    if (at < 0) return -1;
    if (at == to) return 0;
    if (home < 0) home = at;
    for (; at < to; ++at) o[at] = o[at + 1];
    for (; at > to; --at) o[at] = o[at - 1];
    o[to] = (unsigned)mine;
    return gf_display_set_layer_order(disp, o, 0) == 0 ? 1 : -1;
}

static void let_go(void)                       /* our things only; the layer is off or somebody else's */
{
    if (mine >= 0 && home >= 0) move_to(home); /* the order as it was, whoever has the layer now */
    if (ctx) gf_context_free(ctx);
    if (surf) gf_surface_free(surf);
    if (own) gf_layer_detach(own);
    ctx = surf = own = 0;
    mine = home = -1;
}

static int claim(void)                         /* a layer nobody uses */
{
    static const int pick[] = {7, 5, 4, 3, 1};
    u32 i;
    int n, a, b, c, x, y;
    struct state s;
    for (i = 0; i < sizeof pick / sizeof pick[0]; ++i) {
        n = pick[i];
        if (n >= nl || look_at(n, &s) != 0 || s.on) continue;
        a = gf_layer_attach(&own, disp, n, PASSIVE);
        if (a) { own = 0; say2("layer ", n, " not attached: ", a); continue; }
        a = gf_surface_create_layer(&surf, &own, 1, 0, BAR_W, BAR_H, BGRA, 0, 1);
        if (a) surf = 0;
        b = a ? -1 : gf_context_create(&ctx);
        if (b) ctx = 0;
        c = b ? -1 : gf_context_set_surface(ctx, surf);
        if (c) { say2("layer ", n, " cannot be drawn on: ", a ? a : b ? b : c); let_go(); continue; }
        mine = n;
        was = s;
        for (y = 0; y < BAR_H; ++y) for (x = 0; x < BAR_W; ++x) drawn[y][x] = 1; /* unknown: draw all of it */
        say2("ours is layer ", n, 0, 0);
        return 0;
    }
    say("no free layer");
    return -1;
}

static void draw(void)                         /* only what is different from the last time, in runs of one colour */
{
    int x, y, from; u32 n = 0;
    if (gf_draw_begin(ctx) != 0) { say("gf_draw_begin failed"); return; }
    for (y = 0; y < BAR_H; ++y)
        for (x = 0; x < BAR_W; ) {
            u32 c = pic[y][x];
            if (drawn[y][x] == c) { ++x; continue; }
            for (from = x; x < BAR_W && pic[y][x] == c && drawn[y][x] != c; ++x) drawn[y][x] = c;
            gf_context_set_fgcolor(ctx, c);
            gf_draw_rect(ctx, from, y, x - 1, y);
            if (++n % 200 == 0) gf_draw_flush(ctx);
        }
    gf_draw_flush(ctx);
    gf_draw_end(ctx);
}

static int place(enum look k)
{
    int rc, h = look_h(k);
    bar_y = k == LOOK_IDRIVE ? SY - 24 - h : 18;
    gf_layer_set_surfaces(own, &surf, 1);
    gf_layer_set_src_viewport(own, 0, 0, BAR_W - 1, h - 1);
    gf_layer_set_dst_viewport(own, bar_x(), bar_y, bar_x() + BAR_W - 1, bar_y + h - 1);
    gf_layer_set_blending(own, opaque);
    gf_layer_set_chroma(own, no_key ? key_off : key_on);
    gf_layer_enable(own);
    rc = gf_layer_update(own, 0);
    if (rc && !no_key) { say2("clear corners refused: ", rc, 0, 0); no_key = 1; return place(k); }
    return rc;
}

static void hide(const char *why)
{
    int rc;
    if (!shown) return;
    shown = 0;
    gf_layer_disable(own);
    gf_layer_set_chroma(own, key_off);
    gf_layer_set_src_viewport(own, was.src[0], was.src[1], was.src[2], was.src[3]);
    gf_layer_set_dst_viewport(own, was.dst[0], was.dst[1], was.dst[2], was.dst[3]);
    rc = gf_layer_update(own, 0);
    if (home >= 0) move_to(home);
    home = -1;
    say(why);
    if (rc) say2("  layer off: ", rc, 0, 0);
}

/* The application HmiMain has in front, -1 if not known. Only asked while the bar is up or about to be. */
static struct vb_shared *S;
static int application(void)
{
    static int fd = -1;
    static u32 o[VB_APP / 4 + 1];
    char b[40];
    u32 at = S->app_at, n;
    if (!at) return -1;
    if (fd < 0) {
        n = put_i(b, put_s(b, 0, "/proc/"), (int)S->pid);
        b[put_s(b, n, "/as")] = 0;
        if ((fd = open(b, O_RD)) < 0) return -1;
    }
    if (lseek(fd, (long)at, 0) != (long)at || read(fd, o, sizeof o) != (int)sizeof o || o[0] != S->app_vptr) return -1;
    return (int)o[VB_APP / 4];
}

/* What is on screen: the menus or a film, CarPlay, or a camera (-1: the bar stays away). Camera, film and CarPlay share a
 * layer; the application tells the camera: 11 parking, PDC, rear and top view, 12 side view, 13 night vision. */
static int app = -1;
static const char *scene;
static int screen(void)
{
    struct state s;
    app = application();
    if (app >= 11 && app <= 13) { scene = "camera or PDC"; return -1; }
    scene = "menus";
    if (!peek[VIDEO] || look_at(VIDEO, &s) != 0 || !s.on) return LOOK_IDRIVE;
    if (access(CARPLAY_ON, 0) == 0 && s.dst[0] == 0 && s.dst[1] == 0 && s.dst[2] >= SX - 2 && s.dst[3] >= SY - 2) {
        scene = "CarPlay";
        return access(VB_DIR "/carplay.dark", 0) == 0 ? LOOK_DARK : LOOK_LIGHT;
    }
    scene = app < 0 ? "camera or video, not known which" : "video";
    return app < 0 ? -1 : LOOK_IDRIVE;
}

static int now_look = -2;
static void show(int v, int top)
{
    struct state s;
    int k = screen(), rc;
    static const char *was_scene;
    static int was_app = -2;
    if (scene != was_scene || app != was_app) {
        char b[100];
        u32 n = put_s(b, put_s(b, 0, "screen: "), scene);
        line(b, put_i(b, put_s(b, n, ", application "), app));
        was_scene = scene; was_app = app;
    }
    now_look = k;
    if (k < 0) { hide("hidden: camera"); return; }
    if (mine >= 0 && look_at(mine, &s) == 0 && s.on && !is_ours(&s)) {
        say2("taken by somebody else: layer ", mine, 0, 0);
        shown = 0; let_go();
    }
    if (mine < 0 && claim() != 0) return;
    look_paint((enum look)k, v, top);
    draw();
    rc = place((enum look)k);
    if (rc) { say2("layer not shown: ", rc, 0, 0); gf_layer_disable(own); gf_layer_update(own, 0); shown = 0; let_go(); return; }
    rc = move_to(nl - 1);
    if (!shown) say2("shown, layer ", mine, ", to the front: ", rc);
    shown = 1;
}

static void look_after(int v, int top)         /* while it is up */
{
    struct state s;
    if (screen() != now_look) { show(v, top); return; }
    if (look_at(mine, &s) != 0) return;
    if (!s.on || !is_ours(&s)) { say(s.on ? "layer changed" : "layer was switched off: again"); show(v, top); return; }
    move_to(nl - 1);
}

/* ---------- messages ---------- */
static struct learn L[VB_NAMES];
static int volume = -1, by = -1, top = TOP_DEFAULT;
static int listed = -1, muted = -1;            /* mute in HmiMain's table: the last message, and as shown; -1 unknown */

static void log_event(const struct vb_event *e)
{
    static struct vb_event last[VB_NAMES];
    static u8 have[VB_NAMES];
    static u32 again[VB_NAMES];
    struct vb_event *p = &last[e->id];
    char b[330];
    u32 n, i, m = e->len < VB_DATA ? e->len : VB_DATA;
    int same = have[e->id] && p->fn == e->fn && p->op == e->op && p->len == e->len && p->valid == e->valid;
    for (i = 0; same && i < VB_DATA; ++i) same = p->data[i] == e->data[i];
    /* the object's own bytes: the rest of them is other data, different in each of HmiMain's three objects of a class */
    if (equal(S->names[e->id], VB_TABLE)) for (i = 0; same && i < VB_PROP; ++i) same = p->prop[i] == e->prop[i];
    if (same || (have[e->id] && equal(S->names[e->id], VB_LCD) && e->ms - p->ms < LCD_MS)) { ++again[e->id]; return; }
    n = put_s(b, 0, "message "); n = put_s(b, n, S->names[e->id]);
    n = put_s(b, n, " at "); n = put_u(b, n, e->ms);
    n = put_s(b, n, " block "); n = put_x(b, n, e->block, 2); n = put_s(b, n, " fn "); n = put_x(b, n, e->fn, 3);
    n = put_s(b, n, " op "); n = put_u(b, n, e->op); n = put_s(b, n, " len "); n = put_u(b, n, e->len); b[n++] = ':';
    for (i = 0; i < m; ++i) { b[n++] = ' '; n = put_x(b, n, e->data[i], 2); }
    n = put_s(b, n, " | valid "); n = put_u(b, n, e->valid); n = put_s(b, n, " +116:");
    for (i = 0; i < VB_PROP; ++i) { b[n++] = ' '; n = put_x(b, n, e->prop[i], 2); }
    if (again[e->id]) { n = put_s(b, n, " (not listed before: "); n = put_u(b, n, again[e->id]); b[n++] = ')'; }
    line(b, n);
    again[e->id] = 0; have[e->id] = 1; *p = *e;
}

/* learned.txt: "<class> <length> <byte>" */
static void keep_learned(int id)
{
    char b[80];
    u32 n = put_s(b, 0, S->names[id]);
    int f;
    b[n++] = ' '; n = put_i(b, n, L[id].len); b[n++] = ' '; n = put_i(b, n, L[id].at); b[n++] = '\n';
    if ((f = open(LEARNED, O_WR | O_CREATE | O_TRUNCATE, 0644)) >= 0) { write(f, b, n); fsync(f); close(f); }
    n = put_s(b, 0, "learned: "); n = put_s(b, n, S->names[id]);
    line(b, put_i(b, put_s(b, n, " byte "), L[id].at));
}
static char kept[80];
static int number(const char *s, int *at)      /* -1: none there */
{
    int v = -1;
    while (s[*at] == ' ') ++*at;
    for (; s[*at] >= '0' && s[*at] <= '9' && v < 100000; ++*at) v = (v < 0 ? 0 : v * 10) + s[*at] - '0';
    return v;
}
static int read_file(const char *path, char *to, int room)
{
    int f = open(path, O_RD), n = f < 0 ? 0 : read(f, to, (u32)room - 1);
    if (f >= 0) close(f);
    to[n > 0 ? n : 0] = 0;
    return n > 0;
}
static void use_learned(int id)                /* once the hook has named the class */
{
    int i = 0, len, at;
    while (kept[i] && kept[i] == S->names[id][i]) ++i;
    if (!i || kept[i] != ' ' || S->names[id][i]) return;
    len = number(kept, &i); at = number(kept, &i);
    if (len < 1 || at < 0 || at >= len || at >= VB_DATA) return;
    L[id].settled = 1; L[id].len = len; L[id].at = at;
}

/* Turned on at 0 or at the top, the car sends the same value again, to each of HmiMain's objects (seen in a drive's log:
 * more than one round there, one round everywhere else). So an object that gets the value a second time means the knob,
 * unless we have just asked. */
#define OBJECTS 8
#define ANSWER_MS 2000
static int turned_on(const struct vb_event *e, int changed)
{
    static u32 had[OBJECTS];
    static int n;
    int i;
    if (changed) n = 0;
    for (i = 0; i < n && had[i] != e->self; ++i) ;
    if (i == n) { if (n < OBJECTS) had[n++] = e->self; return 0; }
    had[0] = e->self; n = 1;                   /* a new round */
    if ((volume != 0 && volume != top) || (S->asks && e->ms - S->ask_ms < ANSWER_MS)) return 0;
    say2("turned on at ", volume, 0, 0);
    return 1;
}

static int take(const struct vb_event *e)      /* 1: the volume changed; 2: it cannot, but the knob was turned */
{
    static u8 asked[VB_NAMES];
    int v, before, rank;
    if (e->id >= VB_NAMES) return 0;
    log_event(e);
    if (equal(S->names[e->id], VB_TABLE)) {
        if (e->valid) listed = e->prop[VB_MUTED];
        return 0;
    }
    rank = equal(S->names[e->id], "CVolumeActual") ? 2 : equal(S->names[e->id], "CAMGenVolume") ? 1 : 0;
    if (!rank) return 0;
    if (!asked[e->id]) { asked[e->id] = 1; use_learned(e->id); }
    before = L[e->id].settled || e->len == 1;  /* nothing to learn from one byte */
    v = learn_take(&L[e->id], e);
    if (v < 0) return 0;
    if (!before) keep_learned(e->id);
    if (by >= 0 && by != e->id && rank == 1) return 0;             /* CVolumeActual is the one, once it is understood */
    if (by == e->id && v == volume) return turned_on(e, 0) ? 2 : 0;
    if (by < 0 && before) {                    /* the first after a start is what it was, not a change */
        by = e->id; volume = v;
        turned_on(e, 1);
        say2("volume at the start ", v, 0, 0);
        return 0;
    }
    by = e->id; volume = v;
    if (v > top) top = v;
    say2("volume ", v, " of ", top);
    turned_on(e, 1);
    return 1;
}

static int mute_changed(void)                  /* 1: it has just been muted or unmuted */
{
    int before = muted;
    if (listed == muted) return 0;
    muted = listed;
    say(muted ? "muted" : "not muted");
    return before >= 0;                        /* the first is what it was */
}

static int make_shared(void)
{
    void *libc = dlopen(VB_LIBC, NOW);
    int (*init)(void *, int, unsigned) = libc ? (int (*)(void *, int, unsigned))dlsym(libc, "sem_init") : 0;
    int fd = shm_open(VB_SHM, O_RW | O_CREATE, 0666);
    u32 i;
    if (!init || fd < 0 || ftruncate(fd, sizeof *S) != 0) return -1;
    S = (struct vb_shared *)mmap(0, sizeof *S, MAP_RW, MAP_SHARE, fd, 0);
    close(fd);
    if (S == (void *)-1) return -1;
    for (i = 0; i < sizeof *S / 4; ++i) ((volatile u32 *)S)[i] = 0;
    if (init(S->sem, 1, 0) != 0) return -1;
    S->magic = VB_MAGIC;
    return 0;
}

static void old_logs(void)                     /* bar.log.1 .. .5: the last starts */
{
    char a[80], b[80]; int i; u32 n;
    for (i = 4; i >= 0; --i) {
        n = put_s(a, 0, LOG_FILE);
        if (i) { a[n++] = '.'; n = put_i(a, n, i); }
        a[n] = 0;
        n = put_s(b, 0, LOG_FILE "."); b[put_i(b, n, i + 1)] = 0;
        rename(a, b);
    }
}

static int graphics(void)                      /* 0: ready; -1: not yet; 1: never */
{
    static u32 info[128];
    static void *dev;
    static int sized;
    unsigned o[LAYERS];
    char b[200];
    u32 n;
    int i, rc;
    if (!dev && (rc = gf_dev_attach(&dev, 0, info)) != 0) { dev = 0; say2("no graphics yet: ", rc, 0, 0); return -1; }
    for (i = 0; i < 128; ++i) info[i] = 0;
    if (!disp && (rc = gf_display_attach(&disp, dev, 0, info)) != 0) { disp = 0; say2("no display yet: ", rc, 0, 0); return -1; }
    if (!sized) {
        sized = 1;
        SX = (int)(info[2] & 0xffff); SY = (int)(info[2] >> 16);
        say2("screen ", SX, " x ", SY);
        if (SX < 640 || SX > 1280 || SY < 200 || SY > 1024) { say("unexpected size: only logging"); return 1; }
    }
    while (nl < LAYERS && gf_layer_attach(&peek[nl], disp, nl, PASSIVE) == 0) ++nl;
    if (nl < LAYERS || order(o) != 0) { say2("layers not ready: ", nl, 0, 0); return -1; }
    n = put_s(b, 0, "layers:");
    for (i = 0; i < nl; ++i) { struct state s; b[n++] = ' '; n = put_i(b, n, i); n = put_s(b, n, look_at(i, &s) ? "?" : s.on ? " on" : " off"); }
    line(b, n);
    n = put_s(b, 0, "order:");
    for (i = 0; i < nl; ++i) { b[n++] = ' '; n = put_i(b, n, (int)o[i]); }
    line(b, n);
    return 0;
}

int main(int argc, char **argv)
{
    void *libc;
    int (*wait)(void *);
    char b[200];
    u32 done = 0, until = 0, lost = 0, looked = 0, asks = 0;
    int i, rc, level = 0;                      /* what the bar shows */
    if (argc == 4 && equal(argv[1], "-p")) return iphone_lines(argv[2], argv[3]);
    for (i = 3; i < 200; ++i) close(i);        /* HmiMain's, come down through the shell */
    old_logs();
    lg = open(LOG_FILE, O_WR | O_CREATE | O_TRUNCATE, 0644);
    say("=== volbar " VB_VERSION);
    if (make_shared() != 0) { say("no shared memory"); return 1; }
    libc = dlopen(VB_LIBC, NOW);
    wait = libc ? (int (*)(void *))dlsym(libc, "sem_wait") : 0;
    if (!wait) { say("no semaphores"); return 1; }
    if ((i = open(VB_READY, O_WR | O_CREATE | O_TRUNCATE, 0644)) >= 0) close(i);
    read_file(LEARNED, kept, sizeof kept);
    if (read_file(VB_DIR "/max.txt", b, 16)) { i = 0; rc = number(b, &i); if (rc >= 10 && rc <= VOLUME_TOP) top = rc; }

    for (i = 0; (rc = graphics()) < 0 && i < GF_TRIES; ++i) usleep(1000000); /* early in the CIC's start */
    if (rc < 0) say("no graphics: only logging");
    if (!rc && access(VB_DIR "/demo.on", 0) == 0) { /* the picture alone, to see that it can be shown on this CIC */
        say("demo");
        for (i = 0; i <= 40; ++i) { show(top * i / 40, top); usleep(100000); }
        hide("hidden: demo over");
    }

    for (;;) {
        if (!shown) {
            if (lg >= 0) fsync(lg);
            while (S->head == done && S->asks == asks) wait(S->sem); /* asleep here nearly all of the time */
        }
        if (S->head - done > VB_RING) { say2("messages lost: ", (int)(S->head - done - VB_RING), 0, 0); done = S->head - VB_RING; }
        for (i = 0; S->head != done; ++done) i |= take(&S->ring[done & (VB_RING - 1)]);
        if (S->dropped != lost) { lost = S->dropped; say2("messages dropped: ", (int)lost, 0, 0); }
        if (S->asks != asks) { asks = S->asks; say2("asked for changes, time ", (int)asks, ", answer ", S->ask_rc); }
        if (i) level = i == 2 && muted == 1 ? 0 : volume;
        if (mute_changed() && volume >= 0) { level = muted ? 0 : volume; i = 1; }
        if (i && !rc) { show(level, top); looked = now_ms(); until = looked + SHOW_MS; }
        if (shown && (int)(now_ms() - until) >= 0) hide("hidden");
        if (shown) usleep(TICK_MS * 1000);
        if (shown && S->head == done && now_ms() - looked >= LOOK_MS) { looked = now_ms(); look_after(level, top); }
    }
}
