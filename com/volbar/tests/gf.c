/* A stand-in for libgf and the CIC's screen. Layer 2: menus, 6: camera and CarPlay. GF_SCRIPT "ms action ..." */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/ioctl.h>
struct drv { int on, src[4], dst[4], foreign; } D[8];
static unsigned O[8] = {0, 6, 1, 3, 4, 5, 7, 2};
struct lay { int n, on; int src[4], dst[4]; void *s; unsigned key; };
struct surf { int w, h; unsigned *p; }; struct ctx { struct surf *s; unsigned c; };
static int idle, bad, surfaces, shots, updates, queries; static long t0;
static long ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000 + t.tv_nsec / 1000000; }
#define BAD(...) (++bad, fprintf(stderr, "GF BAD " __VA_ARGS__), fputc('\n', stderr))
static void script(void) {
    static const char *p; static int started; if (!started) { started = 1; p = getenv("GF_SCRIPT"); }
    while (p && *p) { char a[20]; long at; int n; if (sscanf(p, "%ld %19s%n", &at, a, &n) != 2 || ms() - t0 < at) return; p += n;
        if (!strcmp(a, "video")) D[6].on = 1; if (!strcmp(a, "novideo")) D[6].on = 0;
        if (!strcmp(a, "small")) D[6].dst[0] = 100; if (!strcmp(a, "steal")) { D[7].foreign = D[7].on = 1; D[7].dst[0] = 0; D[7].dst[2] = 1279; }
        if (!strcmp(a, "alloff")) for (int i = 0; i < 8; ++i) if (!D[i].foreign) D[i].on = 0;
        fprintf(stderr, "GF script %s at %ld\n", a, ms() - t0); }
}
int gf_dev_attach(void **d, const char *n, void *i) { (void)n; (void)i; static int early; if (getenv("EARLY") && ++early < 3) return 5; t0 = ms(); for (int k = 0; k < 8; ++k) { D[k].src[2] = D[k].dst[2] = 1279; D[k].src[3] = D[k].dst[3] = 479; } D[2].on = D[2].foreign = D[6].foreign = 1; *d = D; return 0; }
int gf_display_attach(void **d, void *v, int i, void *s) { (void)v; (void)i; unsigned short wh[2] = {1280, 480}; memcpy((char *)s + 8, wh, 4); *d = D; return 0; }
int gf_layer_attach(void **l, void *d, int i, unsigned f) { (void)d; static int early; if (getenv("EARLY") && i == 4 && !early++) return 6; if (i > 7) return 7; if (!(f & 1)) BAD("active attach"); struct lay *x = calloc(1, sizeof *x); x->n = i; *l = x; return 0; }
void gf_layer_detach(void *l) { free(l); }
int gf_layer_query_state(void *l, void *b) { struct lay *x = l; int *q = b; ++queries; if (!(D[1].on | D[3].on | D[4].on | D[5].on | D[7].on)) ++idle; script(); q[0] = D[x->n].on; memcpy(q + 4, D[x->n].src, 16); memcpy(q + 8, D[x->n].dst, 16); return 0; }
void gf_layer_enable(void *l) { ((struct lay *)l)->on = 1; }
void gf_layer_disable(void *l) { ((struct lay *)l)->on = 0; }
void gf_layer_set_surfaces(void *l, void **s, int n) { if (n != 1 || !*s) BAD("surfaces"); ((struct lay *)l)->s = *s; }
void gf_layer_set_src_viewport(void *l, int a, int b, int c, int d) { int v[4] = {a, b, c, d}; memcpy(((struct lay *)l)->src, v, 16); }
void gf_layer_set_dst_viewport(void *l, int a, int b, int c, int d) { int v[4] = {a, b, c, d}; memcpy(((struct lay *)l)->dst, v, 16); }
void gf_layer_set_blending(void *l, const void *a) { (void)l; if (((const unsigned char *)a)[16] != 0xff) BAD("alpha"); }
void gf_layer_set_chroma(void *l, const void *k) { ((struct lay *)l)->key = *(const unsigned *)k; }
int gf_layer_update(void *l, unsigned f) {
    (void)f; struct lay *x = l; ++updates;
    if (D[x->n].foreign) BAD("layer %d is not the bar's", x->n);
    if (x->key && getenv("NOKEY")) return 22;
    if (x->on) { struct surf *s = x->s; if (x->src[2] - x->src[0] != x->dst[2] - x->dst[0] || x->src[3] - x->src[1] != x->dst[3] - x->dst[1] || x->src[2] >= s->w || x->src[3] >= s->h || x->dst[0] < 0 || x->dst[2] > 1279 || x->dst[1] < 0 || x->dst[3] > 479) BAD("viewports");
        if (getenv("SHOTS")) { char p[200]; sprintf(p, "%s/%03d_%d.ppm", getenv("SHOTS"), shots++, x->dst[1]); FILE *o = fopen(p, "w"); int h = x->src[3] + 1; fprintf(o, "P6 %d %d 255\n", s->w, h); for (int i = 0; i < s->w * h; ++i) { unsigned c = s->p[i]; if (!c) c = x->key ? 0xff00ff : 0; fputc(c >> 16, o); fputc(c >> 8, o); fputc(c, o); } fclose(o); } }
    if (!x->on && D[x->n].on && !x->key && x->s) { struct surf *s = x->s; int n = 0; for (int i = 0; i < s->w; ++i) n += s->p[26 * s->w + i] == 0xff9e8a61; fprintf(stderr, "GF off, gold %d\n", n); }
    D[x->n].on = x->on; memcpy(D[x->n].src, x->src, 32); return 0; }
int gf_display_get_layer_order(void *d, unsigned n, unsigned *o) { (void)d; if (n != 8) BAD("order size"); memcpy(o, O, 32); return 0; }
int gf_display_set_layer_order(void *d, unsigned *o, unsigned f) { (void)d; (void)f; unsigned s = 0; for (int i = 0; i < 8; ++i) s |= 1u << o[i]; if (s != 255) BAD("order"); memcpy(O, o, 32); return 0; }
int gf_surface_create_layer(void **s, void **l, int n, int i, int w, int h, unsigned f, void *p, unsigned fl) { (void)l; (void)n; (void)i; (void)p; (void)fl; if (f != 0x1420) BAD("format"); struct surf *q = calloc(1, sizeof *q); q->w = w; q->h = h; q->p = malloc(w * h * 4); memset(q->p, 0x55, w * h * 4); *s = q; ++surfaces; return 0; }
void gf_surface_free(void *s) { free(((struct surf *)s)->p); free(s); --surfaces; }
int gf_context_create(void **c) { *c = calloc(1, sizeof(struct ctx)); return 0; }
void gf_context_free(void *c) { free(c); }
int gf_context_set_surface(void *c, void *s) { ((struct ctx *)c)->s = s; return 0; }
unsigned gf_context_set_fgcolor(void *c, unsigned v) { ((struct ctx *)c)->c = v; return 0; }
int gf_draw_begin(void *c) { (void)c; return 0; } void gf_draw_end(void *c) { (void)c; } int gf_draw_flush(void *c) { (void)c; return 0; }
int gf_draw_rect(void *c, int a, int b, int x, int y) { struct ctx *q = c; if (a < 0 || b < 0 || x >= q->s->w || y >= q->s->h || a > x) { BAD("rect"); return 1; } for (int j = b; j <= y; ++j) for (int i = a; i <= x; ++i) q->s->p[j * q->s->w + i] = q->c; return 0; }
/* the end of the test: SIGTERM */
#include <signal.h>
static void end(int s) { (void)s; char b[300]; int n = sprintf(b, "GF end bad %d surfaces %d updates %d queries %d hidden %d on", bad, surfaces, updates, queries, idle); for (int i = 0; i < 8; ++i) n += sprintf(b + n, " %d", D[i].on); n += sprintf(b + n, " order"); for (int i = 0; i < 8; ++i) n += sprintf(b + n, " %u", O[i]); b[n++] = '\n'; write(2, b, n); _exit(0); }
__attribute__((constructor)) static void setup(void) { signal(SIGTERM, end); }
/* plat.h's test names, for the bar's process */
int t_open(const char *p, int f, int m) { int n = strlen(p); if (n > 3 && !strcmp(p + n - 3, "/as")) { char b[60]; sprintf(b, "%.*smem", n - 2, p); return open(b, O_RDONLY); } return open(p, f, m); }
long t_lseek(int f, long o, int w) { return lseek(f, o, w); }
int t_read(int f, void *b, unsigned n) { return read(f, b, n); }
int t_close(int f) { return close(f); }
