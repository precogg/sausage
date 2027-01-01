/* Keys and joysticks out of Android's queue, in batches. The game's thread says for each whether it was of use, and the others go back to the
 * system, which then does what it does anyway, such as leaving with Back. An event that stays for 5 seconds makes the system end the app. */
#include "android_host.h"
#include <pthread.h>
#include <string.h>

#ifndef __ANDROID__
/* For tests, which play Android's part on the thread of the game. */
static _Thread_local SausageAndroidInput waiting[64];
static _Thread_local uint32_t answers[64], put, taken, answered;
void sausage_android_input_put(const SausageAndroidInput *e, size_t count) {
    if (answered == put) put = taken = answered = 0;
    for (size_t i = 0; i < count && put < 64; i++) waiting[put++] = e[i];
}
/* One more than the answer to the event at `i`, or 0 when there is none yet. */
uint32_t sausage_android_input_answer(uint32_t i) { return i < answered ? answers[i] + 1 : 0; }
uint32_t sausage_android_input_bytes(void) { return sizeof(SausageAndroidInput); }
uint32_t sausage_android_input_take(SausageAndroidInput *out, size_t room) {
    uint32_t n = 0;
    while (n < room && taken < put) out[n++] = waiting[taken++];
    return n;
}
void sausage_android_input_done(const uint32_t *used, size_t count) { for (size_t i = 0; i < count && answered < taken; i++) answers[answered++] = used[i]; }
#else
#include <android/input.h>
#include <dlfcn.h>

#define CALLS(X) \
    X(AInputQueue_getEvent) X(AInputQueue_preDispatchEvent) X(AInputQueue_finishEvent) X(AInputEvent_getType) X(AInputEvent_getDeviceId) X(AInputEvent_getSource) \
    X(AKeyEvent_getAction) X(AKeyEvent_getKeyCode) X(AKeyEvent_getRepeatCount) X(AMotionEvent_getAction) X(AMotionEvent_getAxisValue)
#define FIELD(name) __typeof__(name) *name;
static struct { CALLS(FIELD) int found; } sys;

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static AInputQueue *queue;
/* The events of one batch, until the game has said what it used. */
enum { BATCH = 32 };
static AInputEvent *held[BATCH];

/* On Android's thread. The queue is gone once this returns, so it waits for a batch that is being looked at, which takes no longer than that. */
void sausage_android_set_input(void *q) {
    if (!sys.found) {
        void *lib = sausage_android_library();
#define FIND(name) if (!(sys.name = (__typeof__(sys.name))dlsym(lib, #name))) sausage_android_stop("libandroid.so has no ", #name);
        CALLS(FIND)
        sys.found = 1;
    }
    pthread_mutex_lock(&lock);
    queue = q;
    pthread_mutex_unlock(&lock);
}

static const int32_t AXES[SAUSAGE_ANDROID_AXES] = SAUSAGE_ANDROID_AXIS_LIST;

static SausageAndroidInput look_at(const AInputEvent *e) {
    SausageAndroidInput o = { .device = sys.AInputEvent_getDeviceId(e), .source = (uint32_t)sys.AInputEvent_getSource(e) };
    int32_t type = sys.AInputEvent_getType(e);
    if (type == AINPUT_EVENT_TYPE_KEY) {
        o.kind = INPUT_KEY;
        o.action = sys.AKeyEvent_getAction(e);
        o.code = sys.AKeyEvent_getKeyCode(e);
        o.repeat = (uint32_t)sys.AKeyEvent_getRepeatCount(e);
    } else if (type == AINPUT_EVENT_TYPE_MOTION && (o.source & AINPUT_SOURCE_CLASS_JOYSTICK)) {
        /* Older positions in the same event do not matter: the stick is where it is now. */
        o.kind = INPUT_JOYSTICK;
        o.action = sys.AMotionEvent_getAction(e) & AMOTION_EVENT_ACTION_MASK;
        for (int i = 0; i < SAUSAGE_ANDROID_AXES; i++) o.axes[i] = sys.AMotionEvent_getAxisValue(e, AXES[i], 0);
    }
    return o;
}

/* Gives a batch and holds the queue until `done`, which has to follow when this was not 0. */
uint32_t sausage_android_input_take(SausageAndroidInput *out, size_t room) {
    uint32_t n = 0;
    AInputEvent *e = NULL;
    pthread_mutex_lock(&lock);
    while (queue && n < room && n < BATCH && sys.AInputQueue_getEvent(queue, &e) >= 0) {
        /* The keyboard on the screen may want it first. Then it comes again later, if that did not use it. */
        if (sys.AInputQueue_preDispatchEvent(queue, e)) continue;
        held[n] = e;
        out[n++] = look_at(e);
    }
    if (!n) pthread_mutex_unlock(&lock);
    return n;
}
void sausage_android_input_done(const uint32_t *used, size_t count) {
    if (!count) return;
    for (size_t i = 0; i < count && i < BATCH; i++) sys.AInputQueue_finishEvent(queue, held[i], used[i] != 0);
    pthread_mutex_unlock(&lock);
}
#endif
