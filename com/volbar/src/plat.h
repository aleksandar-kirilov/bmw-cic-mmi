/* The few libc calls used, declared by hand: there are no QNX 6.3 headers here. QNX's own values, except in the host
 * tests (VB_TEST: SH4 Linux under qemu). */
#ifndef VB_PLAT_H
#define VB_PLAT_H
typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;

int open(const char *, int, ...);
int close(int);
int read(int, void *, u32);
int write(int, const void *, u32);
long lseek(int, long, int);
int fsync(int);
int access(const char *, int);
int unlink(const char *);
int rename(const char *, const char *);
int getpid(void);
int usleep(u32);
int ftruncate(int, long);
int shm_open(const char *, int, ...);
void *mmap(void *, u32, int, int, int, long);
void *dlopen(const char *, int);
void *dlsym(void *, const char *);
struct vb_time { long sec, nsec; };
int clock_gettime(int, struct vb_time *);

#ifdef VB_TEST
#define O_WR 1
#define O_RW 2
#define O_CREATE 0100
#define O_TRUNCATE 01000
#define O_APPENDING 02000
#define MAP_RW 3
#define CLOCK_MONO 1
#define VB_LIBC "libc.so.6"
#define open t_open                            /* tests/hmi.cpp: /proc/<pid>/as from the test's own memory */
#define lseek t_lseek
#define read t_read
#define close t_close
int t_open(const char *, int, ...);
long t_lseek(int, long, int);
int t_read(int, void *, u32);
int t_close(int);
#else
#define O_WR 1
#define O_RW 2
#define O_CREATE 0x100
#define O_TRUNCATE 0x200
#define O_APPENDING 8
#define MAP_RW 0x300                           /* PROT_READ | PROT_WRITE */
#define CLOCK_MONO 2
#define VB_LIBC "libc.so.2"
#endif
#define O_RD 0
#define MAP_SHARE 1
#define NOW 2                                  /* RTLD_NOW */

static inline u32 now_ms(void)
{
    struct vb_time t;
    clock_gettime(CLOCK_MONO, &t);
    return (u32)t.sec * 1000u + (u32)t.nsec / 1000000u;
}
static inline u32 put_s(char *b, u32 n, const char *s) { while (*s) b[n++] = *s++; return n; }
static inline u32 put_u(char *b, u32 n, u32 v)
{
    char t[12]; u32 k = 0;
    do { t[k++] = (char)('0' + v % 10u); v /= 10u; } while (v);
    while (k) b[n++] = t[--k];
    return n;
}
static inline u32 put_i(char *b, u32 n, int v)
{
    if (v < 0) { b[n++] = '-'; return put_u(b, n, 0u - (u32)v); }
    return put_u(b, n, (u32)v);
}
static inline u32 put_x(char *b, u32 n, u32 v, int digits)
{
    int s;
    for (s = 4 * (digits - 1); s >= 0; s -= 4) b[n++] = "0123456789abcdef"[v >> s & 15];
    return n;
}
static inline int starts(const char *s, const char *with) { while (*with) if (*s++ != *with++) return 0; return 1; }
static inline int equal(const char *a, const char *b) { while (*a && *a == *b) ++a, ++b; return *a == *b; }
static inline int has(const char *s, const char *in) { for (; *s; ++s) if (starts(s, in)) return 1; return 0; }
#endif
