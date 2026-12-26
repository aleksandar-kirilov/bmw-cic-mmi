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
static pthread_t hmi; static int marked, notified, wrong_thread, handled; static bool wants_ask;
struct EXPORT Base {                           // entry n of the vtable symbol is virtual n - 2
    unsigned char f[180];                      // from +4 on
    virtual void v2() {} virtual void v3() {} virtual void v4() {}
    virtual void add(void *, unsigned) {}      // 5
    virtual void v6() {} virtual void v7() {}
    virtual int in(Msg *) { return 1; }        // 8
    virtual void v9() {} virtual void v10() {} virtual void v11() {} virtual void v12() {} virtual void v13() {} virtual void v14() {}
    virtual int notify() { ++notified; if (getenv("MARK") && access(getenv("MARK"), 0) == 0) ++marked; if (!pthread_equal(pthread_self(), hmi)) ++wrong_thread; return 1; }  // 15
    unsigned &at(int o) { return *(unsigned *)((char *)this + o); }
    int take(Msg *m) { ++handled; if (m->op == 12) { at(100) = 1; memcpy((char *)this + 124, (void *)m->data, m->len); } return 7; }
};
struct EXPORT CPxyVehicle { struct EXPORT CDippedBeam : Base { int in(Msg *m); }; struct EXPORT CCarSpeed : Base { int in(Msg *m); }; };
struct EXPORT CPxyAudioMaster {
    struct EXPORT CVolumeActual : Base { int in(Msg *m); };
    struct EXPORT CAMGenVolume : Base { int in(Msg *m); };
    struct EXPORT CStrange { virtual void a() {} virtual void b() {} int x; };     // another base: must not be hooked
    unsigned head[30];
    void setVolume(int);
};
void CPxyAudioMaster::setVolume(int) {}
int CPxyVehicle::CDippedBeam::in(Msg *m) { return take(m); }
int CPxyVehicle::CCarSpeed::in(Msg *m) { return take(m); }
int CPxyAudioMaster::CVolumeActual::in(Msg *m) { return take(m); }
int CPxyAudioMaster::CAMGenVolume::in(Msg *m) { return take(m) + 1; }
EXPORT const char *build = "CIC_L6_9999_Release TEST Build 1";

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
    *got = 3; return 0;
}

static void *load(void *p) { void *l = dlopen((char *)p, RTLD_NOW); if (!l) { puts(dlerror()); exit(3); } ((void (*)())dlsym(l, "volhook_run"))(); return 0; }

int main(int argc, char **argv)
{
    pthread_t t; int s = atoi(argv[2]), bad = 0, sent = 0, v = 20, i;
    wants_ask = s == 2; hmi = pthread_self();
    heap = (char *)aligned_alloc(4096, HEAP); memset(heap, 0, HEAP);
    CPxyAudioMaster *p = new (heap + 4096) CPxyAudioMaster; memset(p, 0, sizeof *p); p->head[22] = 2; p->head[13] = 1;
    Base *vol = made<CPxyAudioMaster::CVolumeActual>(8192, p, 0x412), *gen = made<CPxyAudioMaster::CAMGenVolume>(8704, p, 0x413);
    Base *speed = made<CPxyVehicle::CCarSpeed>(12288, p, 0x221); new (heap + 16384) CPxyAudioMaster::CStrange;
    pthread_create(&t, 0, load, argv[1]);
    unsigned char d[4]; Msg m; memset(&m, 0, sizeof m); m.op = 12; m.block = 0x22; m.data = (unsigned)d;
    // 20 s of life: the car's speed all the time, the knob in between
    for (i = 0; i < 200; ++i) {
        usleep(100000);
        d[0] = i; m.fn = 0x221; m.len = 1; if (speed->in(&m) != 7) ++bad; ++sent;
        if (i % 50 == 40) for (int k = 0; k < 4; ++k) {
            if (s == 2 && !notified) break;
            v += (i / 50) & 1 ? -1 : 2; d[0] = 1; d[1] = v; m.fn = 0x412; m.len = 2; if (vol->in(&m) != 7) ++bad; ++sent;
            d[0] = v; m.fn = 0x413; m.len = 1; if (gen->in(&m) != 8) ++bad; ++sent;
            usleep(80000);
        }
        if (s == 3 && i == 100) { for (int k = 0; k < 500; ++k) { d[0] = 1; d[1] = k & 63; m.fn = 0x412; m.len = 2; vol->in(&m); ++sent; } v = 51; }
    }
    pthread_join(t, 0);
    printf("sent %d handled %d wrong results %d notified %d marked %d wrong thread %d last volume %d\n", sent, handled, bad, notified, marked, wrong_thread, v);
    return sent != handled || bad || wrong_thread;
}
