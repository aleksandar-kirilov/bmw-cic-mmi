// A stand-in for HmiMain (SH4 Linux, run by qemu): the same class names, vtable places and object fields, one HMI thread
// that delivers messages. usage: hmi LIB SCENARIO
#include <dlfcn.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#define EXPORT __attribute__((visibility("default")))
struct Msg { unsigned a; unsigned char block, x; unsigned short fn; unsigned char op, pad[7]; unsigned data; unsigned b; unsigned len; };
static pthread_t hmi; static int beam_asked, asked_since, marked, notified, wrong_thread, handled; static bool wants_ask;
struct EXPORT Base {                           // entry n of the vtable symbol is virtual n - 2
    unsigned char f[180];                      // from +4 on
    virtual void v2() {} virtual void v3() {} virtual void v4() {}
    virtual void add(void *, unsigned) {}      // 5
    virtual void v6() {} virtual void v7() {}
    virtual int in(Msg *) { return 1; }        // 8
    virtual void v9() {} virtual void v10() {} virtual void v11() {} virtual void v12() {} virtual void v13() {} virtual void v14() {}
    virtual int notify() { if (at(28) == 0x301) { ++beam_asked; if (!pthread_equal(pthread_self(), hmi)) ++wrong_thread; return 1; } ++notified; asked_since = 1; if (getenv("MARK") && access(getenv("MARK"), 0) == 0) ++marked; if (!pthread_equal(pthread_self(), hmi)) ++wrong_thread; return 1; }  // 15
    unsigned &at(int o) { return *(unsigned *)((char *)this + o); }
    int take(Msg *m) { ++handled; if (m->op == 12) { at(100) = 1; memcpy((char *)this + 124, (void *)m->data, m->len); } return 7; }
};
struct EXPORT CPxyVehicle { struct EXPORT CDippedBeam : Base { int in(Msg *m); }; struct EXPORT CCarSpeed : Base { int in(Msg *m); };
    struct EXPORT CDimmer : Base { int in(Msg *m); }; struct EXPORT CLCDLuminance : Base { int in(Msg *m); }; };
struct EXPORT CPxyAudioMaster {
    struct EXPORT CVolumeActual : Base { int in(Msg *m); };
    struct EXPORT CAMGenVolume : Base { int in(Msg *m); };
    struct EXPORT CAudioMasterControl { virtual void a() {} virtual void b() {} int x; };     // another base: must not be hooked
    unsigned head[30];
    void setVolume(int);
};
void CPxyAudioMaster::setVolume(int) {}
struct Entry { unsigned short id, x; unsigned state; };
struct EXPORT CPxyConnectionMaster { struct EXPORT CHighSyncConnectionTableExt : Base { int in(Msg *m); }; };
// decodes into the count at +116 and the entries' address at +132, as HmiMain
int CPxyConnectionMaster::CHighSyncConnectionTableExt::in(Msg *m) { ++handled; at(100) = 1; *((unsigned char *)this + 116) = m->len / 8; at(132) = m->data; return 9; }
int CPxyVehicle::CDippedBeam::in(Msg *m) { return take(m); }
int CPxyVehicle::CCarSpeed::in(Msg *m) { return take(m); }
int CPxyVehicle::CDimmer::in(Msg *m) { return take(m); }
int CPxyVehicle::CLCDLuminance::in(Msg *m) { return take(m); }
int CPxyAudioMaster::CVolumeActual::in(Msg *m) { return take(m); }
int CPxyAudioMaster::CAMGenVolume::in(Msg *m) { return take(m) + 1; }
EXPORT const char *build = "CIC_L6_9999_Release TEST Build 1";

struct EXPORT CHmiApplicationManager { virtual void a() {} unsigned w[20]; };       // the application in front: +60
void *operator new(size_t, char *);
static char appmem[8192]; static char *app_page; static CHmiApplicationManager *mgr; static volatile unsigned *in_front;
static char *heap; enum { HEAP = 1 << 20 };
template <class T> static T *made(unsigned at, void *proxy, unsigned fn)
{
    T *t = new (heap + at) T; t->at(20) = (unsigned)proxy; *(unsigned short *)((char *)t + 28) = fn; t->at(100) = 0; return t;
}
inline void *operator new(size_t, char *p) { return p; }

// /proc/<pid>/as and devctl: the heap, the constant data; everything else is refused
enum { AS = 9999 }; static long as_at;
extern "C" EXPORT int t_open(const char *p, int f, ...) { va_list a; va_start(a, f); int m = va_arg(a, int); va_end(a); size_t n = strlen(p); if (!strncmp(p, "/proc/", 6) && !strcmp(p + n - 3, "/as")) return AS; return open(p, f, m); }
extern "C" EXPORT long t_lseek(int fd, long o, int w) { return fd == AS ? as_at = o : lseek(fd, o, w); }
extern "C" EXPORT int t_read(int fd, void *b, unsigned n)
{
    if (fd != AS) return read(fd, b, n);
    if (as_at >= (long)heap && as_at + n <= (unsigned long)heap + HEAP) { memcpy(b, (void *)as_at, n); return n; }
    if (as_at >= (long)app_page && as_at + n <= (unsigned long)app_page + 4096) { memcpy(b, (void *)as_at, n); return n; }
    long s = (long)build & ~4095L;
    if (as_at >= s && as_at + n <= (unsigned long)s + 4096) { memcpy(b, (void *)as_at, n); return n; }
    fprintf(stderr, "BAD read of %lx\n", as_at); return -1;
}
extern "C" EXPORT int t_close(int fd) { return fd == AS ? 0 : close(fd); }
extern "C" EXPORT int devctl(int, int c, void *p, unsigned n, int *got)
{
    if (c != 0x40300802) return 1;
    unsigned *m = (unsigned *)p; memset(p, 0, n);
    m[0] = (unsigned)heap; m[2] = HEAP; m[4] = 0x80302;
    m[12] = (unsigned)build & ~4095u; m[14] = 4096; m[16] = 0x502;
    m[24] = 0x50000000; m[26] = 4096; m[28] = 0x10302;     // a device
    m[36] = (unsigned)app_page; m[38] = 4096; m[40] = 0x302;
    *got = 4; return 0;
}

static void *load(void *p) { void *l = dlopen((char *)p, RTLD_NOW); if (!l) { puts(dlerror()); exit(3); } ((void (*)())dlsym(l, "volhook_run"))(); return 0; }

int main(int argc, char **argv)
{
    pthread_t t; int s = atoi(argv[2]), bad = 0, sent = 0, v = 20, i;
    app_page = (char *)(((unsigned)appmem + 4095) & ~4095u);
    if (s != 9) { mgr = new (app_page + 256) CHmiApplicationManager; in_front = (volatile unsigned *)((char *)mgr + 60); *in_front = s == 6 || s == 8 ? 4 : s == 7 ? 11 : 15; }
    wants_ask = s == 2 || s == 10; hmi = pthread_self();
    heap = (char *)aligned_alloc(4096, HEAP); memset(heap, 0, HEAP);
    CPxyAudioMaster *p = new (heap + 4096) CPxyAudioMaster; memset(p, 0, sizeof *p); p->head[22] = 2; p->head[13] = 1;
    if (s == 10) { p->head[22] = 1; pthread_create(&t, 0, load, argv[1]); usleep(5000000); }     // loaded before the objects are made
    Base *vol = made<CPxyAudioMaster::CVolumeActual>(8192, p, 0x412), *gen = made<CPxyAudioMaster::CAMGenVolume>(8704, p, 0x413);
    Base *speed = made<CPxyVehicle::CCarSpeed>(12288, p, 0x221); new (heap + 16384) CPxyAudioMaster::CAudioMasterControl;
    Base *tab = made<CPxyConnectionMaster::CHighSyncConnectionTableExt>(20480, p, 0x500);
    // the car's lights are CarPlay's: their entry 8 stays HmiMain's, and nobody here asks for them
    Base *beam = 0, *dimmer = 0;
    if (s == 11) { beam = made<CPxyVehicle::CDippedBeam>(24576, p, 0x301); dimmer = made<CPxyVehicle::CDimmer>(28672, p, 0x302); }
    // as a CIC told it: CarPlay (80), radio (01), CarPlay with 84 on top, muted from 100 to 130
    static struct { int at, n; Entry e[2]; } told[] = {{30, 1, {{0x80, 0, 0}}}, {60, 0, {}}, {62, 1, {{1, 0, 0}}}, {68, 0, {}}, {70, 1, {{0x80, 0, 0}}},
        {73, 2, {{0x80, 0, 0}, {0x84, 0, 0}}}, {78, 1, {{0x80, 0, 0}}}, {100, 2, {{0x80, 0, 0}, {8, 0, 0}}}, {102, 2, {{0x80, 0, 1}, {8, 0, 0}}},
        {130, 1, {{0x80, 0, 1}}}, {133, 1, {{0x80, 0, 0}}}};
    unsigned *beam_vt = (unsigned *)dlsym(dlopen(0, RTLD_NOW), "_ZTVN11CPxyVehicle11CDippedBeamE"), beam_in = beam_vt[8];
    if (s != 10) pthread_create(&t, 0, load, argv[1]);
    unsigned char d[4]; Msg m; memset(&m, 0, sizeof m); m.op = 12; m.block = 0x22; m.data = (unsigned)d;
    // 20 s of life: the car's speed all the time, the knob in between
    for (i = 0; i < 200; ++i) {
        usleep(100000);
        if (s == 10 && i == 30) p->head[22] = 2;    // connected only now
        if (s == 8 && i == 52) *in_front = 11;      // the camera comes while the bar is up
        if (s == 5 && i == 100) { asked_since = 0; usleep(6000000); }       // the car slept: nobody is told any more
        if (s == 4) for (unsigned k = 0; k < sizeof told / sizeof told[0]; ++k) if (told[k].at == i) { // unasked
            Msg q; memset(&q, 0, sizeof q); q.op = 12; q.data = (unsigned)told[k].e; q.len = 8 * told[k].n;
            if (tab->in(&q) != 9) ++bad; ++sent;
        }
        d[0] = i; m.fn = 0x221; m.len = 1; if (speed->in(&m) != 7) ++bad; ++sent;
        if (dimmer && i % 20 == 5) { d[0] = i < 100 ? 0xfe : 0x40; m.fn = 0x302; m.len = 1; if (dimmer->in(&m) != 7) ++bad; ++sent; }
        if (beam && i % 20 == 6) { d[0] = i / 20 & 1; m.fn = 0x301; m.len = 1; if (beam->in(&m) != 7) ++bad; ++sent; }
        // to 0; turned on there when the bar is gone again; up to 5; the same value once more there: not the knob
        if (s == 12) { static const signed char knob[] = {2, 1, 0, 0, 0, 5, 5}; static const unsigned char when[] = {60, 61, 62, 110, 111, 150, 195};
            for (unsigned k = 0; k < sizeof when; ++k) if (when[k] == i) { v = knob[k]; d[0] = 1; d[1] = v; m.fn = 0x412; m.len = 2; if (vol->in(&m) != 7) ++bad; ++sent; } }
        else if (i % 50 == 40) for (int k = 0; k < 4; ++k) {
            if ((s == 2 || s == 5 || s == 10) && !asked_since) break;
            v += (i / 50) & 1 ? -1 : 2; d[0] = 1; d[1] = v; m.fn = 0x412; m.len = 2; if (vol->in(&m) != 7) ++bad; ++sent;
            d[0] = v; m.fn = 0x413; m.len = 1; if (gen->in(&m) != 8) ++bad; ++sent;
            usleep(80000);
        }
        if (s == 3 && i == 100) { for (int k = 0; k < 500; ++k) { d[0] = 1; d[1] = k & 63; m.fn = 0x412; m.len = 2; vol->in(&m); ++sent; } v = 51; }
    }
    pthread_join(t, 0);
    printf("beam asked %d entry %s\n", beam_asked, beam_vt[8] == beam_in ? "untouched" : "CHANGED");
    printf("sent %d handled %d wrong results %d notified %d marked %d wrong thread %d last volume %d\n", sent, handled, bad, notified, marked, wrong_thread, v);
    return sent != handled || bad || wrong_thread;
}
