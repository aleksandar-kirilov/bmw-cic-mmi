/* VolBar.so: the HMI plugin on the NOR flash, as small as can be. HmiMain calls create() at its start; that starts
 * start.sh (the crash guard and the bar) and, once start.sh allows it, loads the hook from the hard disk. It has no page:
 * HmiMain gets no app from it. */
#include "shared.h"
#define SCRIPT VB_DIR "/start.sh"
#define HOOK VB_DIR "/libvolhook.so"
#define GO "/tmp/volbar.go"                    /* start.sh: the hook may be loaded */
#define WAIT_S 180

int spawnl(int, const char *, const char *, ...);
int waitpid(int, int *, int);
int pthread_create(int *, const void *, void *(*)(void *), void *);
int pthread_detach(int);

static int started;
__attribute__((visibility("hidden"))) void on_load(void) {}

static void *run(void *unused)
{
    int pid, s, rc;
    (void)unused;
    for (s = 0; s < 30 && access(SCRIPT, 4) != 0; ++s) usleep(1000000);        /* the hard disk comes up late */
    if (access(SCRIPT, 4) != 0) return 0;
    pid = spawnl(1 /* P_NOWAIT */, "/bin/ksh", "ksh", SCRIPT, (char *)0);
    if (pid <= 0) return 0;
    for (s = 0; s < WAIT_S && access(GO, 0) != 0; ++s) usleep(1000000);
    if (access(GO, 0) == 0) {
        void *lib = dlopen(HOOK, NOW);
        void (*go)(void) = lib ? (void (*)(void))dlsym(lib, "volhook_run") : 0;
        if (go) go();
    }
    waitpid(pid, &rc, 0);
    return 0;
}

static void *create(void *dispatcher, const char *name, const void *dependencies, const void *parameters)
{
    int t;
    (void)dispatcher; (void)name; (void)dependencies; (void)parameters;
    if (!started) {
        started = 1;
        if (pthread_create(&t, 0, run, 0) == 0) pthread_detach(t);
    }
    return 0;
}
static void destroy(void *app) { (void)app; }

/* what HmiMain looks up by name */
__attribute__((visibility("default"))) const struct {
    u32 none[3];
    void *(*create)(void *, const char *, const void *, const void *);
    void (*destroy)(void *);
} pluginAppInfo = {{0, 0, 0}, create, destroy};
