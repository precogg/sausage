/* Keys, joysticks and fingers out of Android's queue, in batches: the one reader that it has. The game's thread says for each whether it was of use, and the others go back to the
 * system, which then does what it does anyway. An event that stays for 5 seconds makes the system end the app. */
#include "android_host.h"
#include <pthread.h>
#include <string.h>

#ifndef __ANDROID__
/* For tests, which play Android's part on the thread of the game. */
static _Thread_local SausageAndroidInput waiting[64];
static _Thread_local uint32_t answers[64], put, taken, answered;
static _Thread_local uint64_t answered_at;
void sausage_android_input_put(const SausageAndroidInput *e, size_t count) {
    if (answered == put) put = taken = answered = 0;
    for (size_t i = 0; i < count && put < 64; i++) {
        waiting[put] = e[i];
        if (!waiting[put].time) waiting[put].time = sausage_android_now();
        put++;
    }
}
/* How many are still in the queue, or have no answer: what Android would wait for. And when the last answer came. */
uint32_t sausage_android_input_left(void) { return put - answered; }
uint64_t sausage_android_input_answered_at(void) { return answered_at; }
/* One more than the answer to the event at `i`, or 0 when there is none yet. */
uint32_t sausage_android_input_answer(uint32_t i) { return i < answered ? answers[i] + 1 : 0; }
uint32_t sausage_android_input_bytes(void) { return sizeof(SausageAndroidInput); }
uint32_t sausage_android_input_take(SausageAndroidInput *out, size_t room) {
    uint32_t n = 0;
    while (n < room && taken < put) out[n++] = waiting[taken++];
    return n;
}
void sausage_android_input_done(const uint32_t *used, size_t count) {
    for (size_t i = 0; i < count && answered < taken; i++) answers[answered++] = used[i];
    answered_at = sausage_android_now();
}
#else
#include <android/input.h>
#include <dlfcn.h>

#define CALLS(X) \
    X(AInputQueue_getEvent) X(AInputQueue_preDispatchEvent) X(AInputQueue_finishEvent) X(AInputEvent_getType) X(AInputEvent_getDeviceId) X(AInputEvent_getSource) \
    X(AKeyEvent_getAction) X(AKeyEvent_getKeyCode) X(AKeyEvent_getRepeatCount) X(AKeyEvent_getFlags) X(AKeyEvent_getEventTime) \
    X(AMotionEvent_getAction) X(AMotionEvent_getAxisValue) X(AMotionEvent_getFlags) X(AMotionEvent_getEventTime) \
    X(AMotionEvent_getPointerCount) X(AMotionEvent_getPointerId) X(AMotionEvent_getToolType) X(AMotionEvent_getX) X(AMotionEvent_getY)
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

/* A finger, or a pen that touches. Not a mouse, nor the fingers on a touchpad, which move one, and nothing that only hovers. */
static int is_touch(const AInputEvent *e, uint32_t source, int32_t action) {
    if (!(source & AINPUT_SOURCE_CLASS_POINTER) || (source & AINPUT_SOURCE_MOUSE) == AINPUT_SOURCE_MOUSE) return 0;
    if (action > AMOTION_EVENT_ACTION_CANCEL && action != AMOTION_EVENT_ACTION_POINTER_DOWN && action != AMOTION_EVENT_ACTION_POINTER_UP) return 0;
    return sys.AMotionEvent_getToolType(e, 0) != AMOTION_EVENT_TOOL_TYPE_MOUSE;
}

static SausageAndroidInput look_at(const AInputEvent *e) {
    SausageAndroidInput o = { .device = sys.AInputEvent_getDeviceId(e), .source = (uint32_t)sys.AInputEvent_getSource(e) };
    int32_t type = sys.AInputEvent_getType(e);
    if (type == AINPUT_EVENT_TYPE_KEY) {
        o.kind = INPUT_KEY;
        o.action = sys.AKeyEvent_getAction(e);
        o.code = sys.AKeyEvent_getKeyCode(e);
        o.repeat = (uint32_t)sys.AKeyEvent_getRepeatCount(e);
        o.flags = (uint32_t)sys.AKeyEvent_getFlags(e);
        o.time = (uint64_t)sys.AKeyEvent_getEventTime(e);
    } else if (type == AINPUT_EVENT_TYPE_MOTION && (o.source & AINPUT_SOURCE_CLASS_JOYSTICK)) {
        /* Older positions in the same event do not matter: the stick is where it is now. */
        o.kind = INPUT_JOYSTICK;
        o.action = sys.AMotionEvent_getAction(e) & AMOTION_EVENT_ACTION_MASK;
        for (int i = 0; i < SAUSAGE_ANDROID_AXES; i++) o.axes[i] = sys.AMotionEvent_getAxisValue(e, AXES[i], 0);
        o.time = (uint64_t)sys.AMotionEvent_getEventTime(e);
    } else if (type == AINPUT_EVENT_TYPE_MOTION) {
        int32_t action = sys.AMotionEvent_getAction(e);
        o.action = action & AMOTION_EVENT_ACTION_MASK;
        if (!is_touch(e, o.source, o.action)) return o;
        o.kind = INPUT_TOUCH;
        o.flags = (uint32_t)sys.AMotionEvent_getFlags(e);
        o.time = (uint64_t)sys.AMotionEvent_getEventTime(e);
        o.changed = (uint32_t)(action & AMOTION_EVENT_ACTION_POINTER_INDEX_MASK) >> AMOTION_EVENT_ACTION_POINTER_INDEX_SHIFT;
        size_t count = sys.AMotionEvent_getPointerCount(e);
        o.count = count < SAUSAGE_ANDROID_POINTERS ? (uint32_t)count : SAUSAGE_ANDROID_POINTERS;
        /* A move may have older places with it, which Android calls its history. A tick has one way, from where the finger was in the tick
         * before to where it is now, so nobody asks for them. */
        for (uint32_t i = 0; i < o.count; i++)
            o.pointers[i] = (SausageAndroidPointer){ sys.AMotionEvent_getPointerId(e, i), sys.AMotionEvent_getX(e, i), sys.AMotionEvent_getY(e, i) };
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
