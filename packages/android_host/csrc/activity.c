/* The part that only exists on Android: the callbacks of a NativeActivity, the game's thread, the log, and what the system says. */
#define _GNU_SOURCE /* pipe2 */
#include "android_host.h"

#ifndef __ANDROID__
/* A desktop has no activity. `Session.open` says so. */
uint64_t sausage_android_queue(void) { return 0; }
void sausage_android_create(uint64_t activity) { (void)activity; }
void sausage_android_system(uint64_t *out, size_t room) { for (size_t i = 0; i < room; i++) out[i] = 0; }
void sausage_android_java(uint64_t *out, size_t room) { for (size_t i = 0; i < room; i++) out[i] = 0; }
uint32_t sausage_android_property(const char *name, char *out, size_t room) { (void)name, (void)out, (void)room; return 0; }
void sausage_android_look(void) {}
#else
#include <android/log.h>
#include <android/looper.h>
#include <android/native_activity.h>
#include <android/native_window.h>
#include <dlfcn.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/eventfd.h>
#include <sys/system_properties.h>
#include <errno.h>
#include <unistd.h>

#if __ANDROID_API__ < 30
/* Blood links for API 28, whose libc has no statx. bgpu asks it about screens without a window system, which no app on Android may use. */
__attribute__((visibility("hidden"))) int statx(int dir, const char *path, int flags, unsigned mask, void *out) {
    (void)dir, (void)path, (void)flags, (void)mask, (void)out;
    errno = ENOSYS;
    return -1;
}
#endif

/* Blood links only what a package names for all systems, and a desktop has neither library. They are in every app's reach. */
#define IN_ANDROID(X) \
    X(ANativeActivity_finish) X(ANativeWindow_getWidth) X(ANativeWindow_getHeight) X(ALooper_forThread) X(ALooper_addFd)
#define FIELD(name) __typeof__(name) *name;
static struct { IN_ANDROID(FIELD) __typeof__(__android_log_write) *log_write; void *android; } sys;

static const char TAG[] = "sausage";
static void tell(const char *line) { if (sys.log_write) sys.log_write(ANDROID_LOG_INFO, TAG, line); }
/* The message ends up in the log and in the system's report of the crash. */
__attribute__((noreturn)) void sausage_android_stop(const char *why, const char *more) {
    char line[1024];
    snprintf(line, sizeof line, "%s%s", why, more);
    if (sys.log_write) sys.log_write(ANDROID_LOG_FATAL, TAG, line);
    void (*note)(const char *) = (void (*)(const char *))dlsym(RTLD_DEFAULT, "android_set_abort_message");
    if (note) note(line);
    abort();
}

#define stop sausage_android_stop
void *sausage_android_library(void) { return sys.android; }

static void find_functions(void) {
    void *log = dlopen("liblog.so", RTLD_NOW), *android = dlopen("libandroid.so", RTLD_NOW);
    sys.android = android;
    if (log) sys.log_write = (__typeof__(sys.log_write))dlsym(log, "__android_log_write");
#define FIND(name) if (!android || !(sys.name = (__typeof__(sys.name))dlsym(android, #name))) stop("libandroid.so has no ", #name);
    IN_ANDROID(FIND)
}

/* What the game exports. It runs on a thread of its own and returns when `Session.pump` says Quit, or when the game wants to end. */
extern void sausage_android_main(void);
/* Of Blood's runtime in the same library. */
extern int32_t blood_last_trap_code(void);
extern const char *blood_last_trap_msg(void);

/* One activity at a time: the manifest says singleTask, and `on_destroy` waits for the game to end. */
static struct {
    ANativeActivity *activity;
    jobject object; /* A global reference, until the game has ended. */
    uint64_t queue;
    pthread_t thread;
    int running;
    /* Only for Android's thread: the window, its size and the screen as the game was told of them. */
    ANativeWindow *window;
    uint32_t width, height;
    SausageAndroidEvent screen;
} g;

/* ---- The log */

static SausageAndroidLines lines;
static int log_out = -1;

static void *read_log(void *p) {
    int from = (int)(intptr_t)p;
    char some[1024];
    ssize_t n;
    while ((n = read(from, some, sizeof some)) > 0) sausage_android_lines_add(&lines, some, (size_t)n);
    return NULL;
}

/* Once for the process, and never taken back: a thread that is left alone may still have something to say. */
static void open_log(void) {
    int ends[2];
    pthread_t t;
    if (log_out >= 0) return;
    if (pipe2(ends, O_CLOEXEC)) { tell("no pipe for stderr: what the game writes there is lost"); return; }
    lines.tell = tell;
    if (pthread_create(&t, NULL, read_log, (void *)(intptr_t)ends[0])) { close(ends[0]), close(ends[1]); tell("no thread for stderr: what the game writes there is lost"); return; }
    pthread_detach(t);
    setvbuf(stdout, NULL, _IOLBF, 0);
    setvbuf(stderr, NULL, _IONBF, 0);
    dup2(ends[1], 1);
    dup2(ends[1], 2);
    log_out = ends[1];
}

/* ---- The game's thread */

static void *play(void *unused) {
    (void)unused;
    JavaVM *vm = g.activity->vm;
    JNIEnv *env = NULL;
    JavaVMAttachArgs as = { JNI_VERSION_1_6, "sausage game", NULL };
    if ((*vm)->AttachCurrentThread(vm, &env, &as) != JNI_OK) stop("the game's thread cannot be attached to the Java VM", "");
    sausage_android_main();
    if (blood_last_trap_code()) {
        /* What the game held is in no known state, so the process ends too. */
        stop("the game stopped with a fault: ", blood_last_trap_msg());
    }
    (*vm)->DetachCurrentThread(vm);
    /* Android may be waiting in a callback already. This one only leaves a note for its thread. */
    sys.ANativeActivity_finish(g.activity);
    sausage_android_end(g.queue);
    return NULL;
}

/* ---- The callbacks, on Android's thread */

/* After 5 seconds the system says that the app does not answer. A game that needs longer for its saves goes on writing. */
enum { PAUSE_MS = 3000 };

static void put(uint32_t kind, uint32_t value, uint32_t wait_ms) {
    sausage_android_put(g.queue, (SausageAndroidEvent){ .kind = kind, .value = value }, wait_ms);
}
static void put_window(uint32_t kind, ANativeWindow *w, uint32_t wait_ms) {
    int32_t width = sys.ANativeWindow_getWidth(w), height = sys.ANativeWindow_getHeight(w);
    g.width = width > 0 ? (uint32_t)width : 0, g.height = height > 0 ? (uint32_t)height : 0;
    sausage_android_put(g.queue, (SausageAndroidEvent){ .kind = kind, .window = (uint64_t)(uintptr_t)w, .width = g.width, .height = g.height }, wait_ms);
}

/* Tells of the screen if it is another one than the game knows, and first of the window's size: there are devices on which that changes
 * without a word, and a phone that is turned over keeps its size while the camera goes to the other side. */
static void look(void) {
    SausageAndroidEvent now = { .kind = EV_SCREEN };
    if (!g.activity) return;
    if (g.window) {
        int32_t width = sys.ANativeWindow_getWidth(g.window), height = sys.ANativeWindow_getHeight(g.window);
        if (width > 0 && height > 0 && ((uint32_t)width != g.width || (uint32_t)height != g.height)) put_window(EV_RESIZE, g.window, 0);
    }
    sausage_android_read_screen(&now);
    if (g.screen.kind && g.screen.dpi == now.dpi && g.screen.touch == now.touch && !memcmp(g.screen.insets, now.insets, sizeof now.insets)) return;
    g.screen = now;
    sausage_android_put(g.queue, now, 0);
}

/* The game's thread asks for a look by this, twice a second. Nothing in Android tells a NativeActivity of new insets alone. */
static int asks = -1;
static int asked_to_look(int fd, int events, void *unused) {
    uint64_t n;
    (void)events, (void)unused;
    if (read(fd, &n, sizeof n) > 0) look();
    return 1;
}
/* Once for the process: its thread and that one's looper stay. */
static void open_looks(void) {
    if (asks >= 0) return;
    ALooper *looper = sys.ALooper_forThread();
    int fd = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
    if (!looper || fd < 0 || sys.ALooper_addFd(looper, fd, ALOOPER_POLL_CALLBACK, ALOOPER_EVENT_INPUT, asked_to_look, NULL) != 1) {
        if (fd >= 0) close(fd);
        tell("no word from the game to Android's thread: new insets are seen only when the window changes");
        return;
    }
    asks = fd;
}

static void on_start(ANativeActivity *a) { (void)a; put(EV_START, 0, 0); }
static void on_resume(ANativeActivity *a) { (void)a; put(EV_RESUME, 0, 0); }
static void on_pause(ANativeActivity *a) { (void)a; put(EV_PAUSE, 0, PAUSE_MS); }
static void on_stop(ANativeActivity *a) { (void)a; put(EV_STOP, 0, 0); }
static void on_focus(ANativeActivity *a, int focused) {
    (void)a;
    put(EV_FOCUS, focused != 0, 0);
    /* Older systems show the bars again when another window was in front. */
    if (focused) sausage_android_fill_screen(0);
    look();
}
static void on_low_memory(ANativeActivity *a) { (void)a; put(EV_LOW_MEMORY, 0, 0); }
static void on_window(ANativeActivity *a, ANativeWindow *w) {
    (void)a;
    /* The screen first, so that whoever waits for the window has its insets too. */
    look();
    g.window = w;
    put_window(EV_WINDOW, w, 0);
}
static void on_resized(ANativeActivity *a, ANativeWindow *w) { (void)a; put_window(EV_RESIZE, w, 0); look(); }
static void on_content_rect(ANativeActivity *a, const ARect *r) { (void)a, (void)r; look(); }
static void on_configuration(ANativeActivity *a) { (void)a; look(); }
/* The window is gone once this returns, so it waits for as long as the game draws there. */
static void on_window_gone(ANativeActivity *a, ANativeWindow *w) { (void)a; g.window = NULL; put_window(EV_WINDOW_GONE, w, SAUSAGE_ANDROID_FOREVER); }

static void on_input(ANativeActivity *a, AInputQueue *q) { (void)a; sausage_android_set_input(q); }
static void on_input_gone(ANativeActivity *a, AInputQueue *q) { (void)a, (void)q; sausage_android_set_input(NULL); }

static void on_destroy(ANativeActivity *a) {
    put(EV_DESTROY, 0, 0);
    if (g.running) pthread_join(g.thread, NULL);
    g.running = 0;
    (*a->env)->DeleteGlobalRef(a->env, g.object);
    g.object = NULL, g.activity = NULL, g.window = NULL;
    memset(&g.screen, 0, sizeof g.screen);
}

/* `ANativeActivity_onCreate` in src/entry.blood. */
void sausage_android_create(uint64_t activity) {
    static _Alignas(16) char room[8192];
    ANativeActivity *a = (ANativeActivity *)(uintptr_t)activity;
    if (!sys.ANativeActivity_finish) find_functions();
    open_log();
    if (g.running || sausage_android_queue_bytes() > sizeof room) stop("another activity of this game still runs", "");
    g.activity = a;
    g.object = (*a->env)->NewGlobalRef(a->env, a->clazz);
    g.queue = (uint64_t)(uintptr_t)room;
    sausage_android_queue_init(g.queue);
    a->callbacks->onStart = on_start;
    a->callbacks->onResume = on_resume;
    a->callbacks->onPause = on_pause;
    a->callbacks->onStop = on_stop;
    a->callbacks->onDestroy = on_destroy;
    a->callbacks->onWindowFocusChanged = on_focus;
    a->callbacks->onLowMemory = on_low_memory;
    a->callbacks->onNativeWindowCreated = on_window;
    a->callbacks->onNativeWindowResized = on_resized;
    a->callbacks->onNativeWindowRedrawNeeded = on_resized;
    a->callbacks->onNativeWindowDestroyed = on_window_gone;
    a->callbacks->onInputQueueCreated = on_input;
    a->callbacks->onInputQueueDestroyed = on_input_gone;
    a->callbacks->onContentRectChanged = on_content_rect;
    a->callbacks->onConfigurationChanged = on_configuration;
    sausage_android_fill_screen(1);
    open_looks();
    /* Blood's own threads get as much as on a desktop, and Android's get 1 MB. */
    pthread_attr_t as;
    pthread_attr_init(&as);
    pthread_attr_setstacksize(&as, 8u << 20);
    if (pthread_create(&g.thread, &as, play, NULL)) stop("no thread for the game", "");
    pthread_attr_destroy(&as);
    g.running = 1;
}

/* ---- For the game's thread */

uint64_t sausage_android_queue(void) { return g.queue; }

/* Asks Android's thread to look at the screen. */
void sausage_android_look(void) {
    uint64_t one = 1;
    if (asks >= 0 && write(asks, &one, sizeof one) < 0) { /* It has not looked since the last time, and will. */ }
}

/* The callbacks wait for the game to end before it goes. */
ANativeActivity *sausage_android_activity(void) { return g.activity; }

/* Bytes of memory in use, the thermal status and 1 when it is known, and lines in the log. */
void sausage_android_system(uint64_t *out, size_t room) {
    if (room < 4) return;
    char text[64] = { 0 };
    int f = open("/proc/self/statm", O_RDONLY | O_CLOEXEC);
    unsigned long long all = 0, here = 0;
    if (f >= 0) {
        if (read(f, text, sizeof text - 1) > 0) sscanf(text, "%llu %llu", &all, &here);
        close(f);
    }
    out[0] = here * (uint64_t)sysconf(_SC_PAGESIZE);
    /* Since Android 11. */
    static void *(*acquire)(void);
    static int (*status)(void *);
    static void *manager;
    static int asked;
    if (!asked) {
        asked = 1;
        *(void **)&acquire = dlsym(sys.android, "AThermal_acquireManager");
        *(void **)&status = dlsym(sys.android, "AThermal_getCurrentThermalStatus");
        if (acquire && status) manager = acquire();
    }
    int now = manager ? status(manager) : -1;
    out[1] = now > 0 ? (uint64_t)now : 0;
    out[2] = now >= 0;
    out[3] = __atomic_load_n(&lines.lines, __ATOMIC_RELAXED);
}

/* The `JavaVM` and the activity, for what has to call Java. */
void sausage_android_java(uint64_t *out, size_t room) {
    if (room < 2) return;
    out[0] = g.activity ? (uint64_t)(uintptr_t)g.activity->vm : 0;
    out[1] = (uint64_t)(uintptr_t)g.object;
}

uint32_t sausage_android_property(const char *name, char *out, size_t room) {
    char value[PROP_VALUE_MAX] = { 0 };
    int n = __system_property_get(name, value);
    if (n <= 0 || (size_t)n > room) return 0;
    memcpy(out, value, (size_t)n);
    return (uint32_t)n;
}
#endif
