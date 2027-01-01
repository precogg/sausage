/* Android's part, played on a desktop: three activities in one process, whose windows go and come ten times each while the game runs.
 * tools/android_proof.ts builds it with csrc/activity.c compiled as for Android. With an argument the game ends in a fault. */
#define _GNU_SOURCE /* off64_t */
#include "android_host.h"
#include "java.h"
#include <android/configuration.h>
#include <android/looper.h>
#include <android/native_activity.h>
#include <poll.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

extern void sausage_android_create(uint64_t activity);
extern uint64_t sausage_android_queue(void);
extern uint32_t sausage_android_take(uint64_t queue, SausageAndroidEvent *out, size_t room, uint32_t wait_ms);
extern void sausage_android_done(uint64_t queue, uint64_t seq);
extern uint32_t sausage_android_input_take(SausageAndroidInput *out, size_t room);
extern void sausage_android_input_done(const uint32_t *used, size_t count);
extern uint32_t sausage_android_devices(int32_t *out, size_t room);
extern void sausage_android_pad(int32_t id, SausageAndroidPad *out, size_t room);
extern uint32_t sausage_android_focus(uint32_t want);
extern void sausage_android_facts(uint32_t *out, size_t room);
extern void sausage_android_look(void);
extern void sausage_android_system(uint64_t *out, size_t room);

static atomic_int finished, window_alive, used_late, attached, references, inputs, said, used_inputs, finished_inputs;
static int fault;
/* The last that the game was told of its screen, and how dense it is. */
static atomic_int insets_seen[4], dpi_seen, touch_seen, screens, turned, density = 420;

/* Android's events: a pad's button, fingers, a pad's sticks, Back from the system, a mouse and a pen that hovers, in turns. Their number is their
 * address. Of the fingers the one in the middle is taken away while the two others stay, and the motion has older places with it. */
enum { PAD_KEY, FINGER, STICKS, BACK, MOUSE, HOVER, KINDS };
static int which(const AInputEvent *e) { return (int)((uintptr_t)e - 1) % KINDS; }
static const int IDS[3] = { 4, 0, 2 };

static void read_input(void) {
    SausageAndroidInput in[8];
    uint32_t used[8], n;
    while ((n = sausage_android_input_take(in, 8))) {
        for (uint32_t i = 0; i < n; i++) {
            if (in[i].kind == INPUT_KEY) CHECK((in[i].device == 5 && in[i].code == 96 && in[i].action == 0) || (in[i].device == -1 && in[i].code == 4));
            if (in[i].kind == INPUT_JOYSTICK) for (int a = 0; a < SAUSAGE_ANDROID_AXES; a++) CHECK(in[i].axes[a] == (float)((int[])SAUSAGE_ANDROID_AXIS_LIST)[a] / 32.0f);
            CHECK(in[i].time == (in[i].kind == INPUT_OTHER ? 0 : 123456789012u));
            if (in[i].kind == INPUT_TOUCH) {
                CHECK(in[i].device == 4 && in[i].action == 6 && in[i].changed == 1 && in[i].count == 3 && in[i].flags == 0x20);
                for (int p = 0; p < 3; p++) CHECK(in[i].pointers[p].id == IDS[p] && in[i].pointers[p].x == 100.0f * (float)p + 7.0f && in[i].pointers[p].y == 50.0f + (float)p);
            }
            if (in[i].kind == INPUT_KEY && in[i].code == 4) CHECK(in[i].flags == 0x48);
            used[i] = in[i].kind != INPUT_OTHER;
        }
        sausage_android_input_done(used, n);
    }
}

/* All that is asked of Java, as it should go. */
static void ask_java(void) {
    int32_t ids[32];
    SausageAndroidPad pad;
    CHECK(sausage_android_devices(ids, 32) == 3 && ids[0] == 3 && ids[2] == 6);
    CHECK(sausage_android_devices(ids, 2) == 2);
    sausage_android_pad(3, &pad, 1);
    CHECK(!pad.id);
    sausage_android_pad(9, &pad, 1);
    CHECK(!pad.id);
    sausage_android_pad(5, &pad, 1);
    CHECK(pad.id == 5 && pad.vendor == 0x045e && pad.product == 0x0b12 && pad.axes == 0xfe7 && pad.fingerprint);
    uint64_t five = pad.fingerprint;
    sausage_android_pad(6, &pad, 1);
    CHECK(pad.id == 6 && pad.fingerprint && pad.fingerprint != five);
    int asked = java.asked, given = java.given;
    java.answer = 0;
    CHECK(sausage_android_focus(1) == 0);
    java.answer = 1;
    CHECK(sausage_android_focus(1) == 1 && java.asked == asked + 2 && sausage_android_focus(0) == 1 && java.given == given + 1 && java.usage == 14);
    uint32_t facts[3];
    sausage_android_facts(facts, 3);
    CHECK(facts[0] == 7 && facts[1] == 600 && facts[2] == (1 | 8));
    CHECK(!here.frames && !here.thrown);
}
/* Any call may throw. Then the answers are poorer, and nothing is called with an exception on its way. */
static void ask_failing_java(void) {
    int32_t ids[32];
    SausageAndroidPad pad;
    for (int at = 1;; at++) {
        here.calls = 0, here.throw_at = at;
        sausage_android_devices(ids, 32), sausage_android_pad(5, &pad, 1), sausage_android_focus(1), sausage_android_focus(0);
        SausageAndroidEvent screen = { 0 };
        sausage_android_fill_screen(1), sausage_android_read_screen(&screen);
        CHECK(screen.dpi && screen.touch);
        CHECK(!here.frames && !here.thrown);
        if (here.calls < at) { CHECK(at > 30); break; }
    }
    here.throw_at = 0;
}

/* ---- Blood's runtime and the game */
int32_t blood_last_trap_code(void) { return fault; }
const char *blood_last_trap_msg(void) { return "made on purpose"; }
void sausage_android_main(void) {
    SausageAndroidEvent e[32];
    uint64_t queue = sausage_android_queue();
    int shown = 0;
    fprintf(stderr, "game starts\n");
    /* First, so that the request for the sound is made while calls fail. */
    ask_failing_java();
    ask_java();
    for (;;) {
        read_input();
        sausage_android_look();
        uint32_t n = sausage_android_take(queue, e, 32, 5);
        uint64_t seq = 0;
        for (uint32_t i = 0; i < n; i++) {
            seq = e[i].seq;
            CHECK(e[i].at);
            if (e[i].kind == EV_SCREEN) {
                for (int k = 0; k < 4; k++) insets_seen[k] = (int)e[i].insets[k];
                dpi_seen = (int)e[i].dpi, touch_seen = (int)e[i].touch, screens++;
            }
            if (e[i].kind == EV_RESIZE && e[i].width == 48) { CHECK(e[i].height == 64); turned = 1; }
            if (e[i].kind == EV_WINDOW) { CHECK(e[i].width == 64 && e[i].height == 48 && e[i].window == 77); shown = 1; }
            /* The GPU takes its time to let go of it. */
            if (e[i].kind == EV_WINDOW_GONE) { usleep(3000); if (!window_alive) used_late++; shown = 0; }
            if (e[i].kind == EV_DESTROY) { fprintf(stderr, "game ends\n"); return; }
        }
        if (shown && !window_alive) used_late++;
        if (seq) sausage_android_done(queue, seq);
    }
}

/* ---- What libandroid, liblog and the Java VM have */
void ANativeActivity_finish(ANativeActivity *a) { (void)a; finished++; }
static atomic_int upright;
int32_t ANativeWindow_getWidth(ANativeWindow *w) { CHECK(w == (ANativeWindow *)77 && window_alive); return upright ? 48 : 64; }
int32_t ANativeWindow_getHeight(ANativeWindow *w) { CHECK(w == (ANativeWindow *)77 && window_alive); return upright ? 64 : 48; }
/* The looper of Android's thread, which is main. */
static struct { int fd; ALooper_callbackFunc call; } looper = { -1, NULL };
ALooper *ALooper_forThread(void) { return (ALooper *)9; }
int ALooper_addFd(ALooper *l, int fd, int ident, int events, ALooper_callbackFunc call, void *data) { CHECK(l == (ALooper *)9 && looper.fd < 0 && ident == ALOOPER_POLL_CALLBACK && events == ALOOPER_EVENT_INPUT && !data); looper.fd = fd, looper.call = call; return 1; }
static void loop(int ms) { struct pollfd p = { looper.fd, POLLIN, 0 }; if (poll(&p, 1, ms) > 0) CHECK(looper.call(p.fd, ALOOPER_EVENT_INPUT, NULL) == 1); }
static int got;
int32_t AInputQueue_getEvent(AInputQueue *q, AInputEvent **e) { (void)q; if (got >= inputs) return -1; *e = (AInputEvent *)(uintptr_t)(++got); return 0; }
int32_t AInputQueue_preDispatchEvent(AInputQueue *q, AInputEvent *e) { (void)q, (void)e; return 0; }
void AInputQueue_finishEvent(AInputQueue *q, AInputEvent *e, int handled) { CHECK(q == (AInputQueue *)5); CHECK(handled == (which(e) < MOUSE)); used_inputs += handled; finished_inputs++; }
int32_t AInputEvent_getType(const AInputEvent *e) { return which(e) == PAD_KEY || which(e) == BACK ? AINPUT_EVENT_TYPE_KEY : AINPUT_EVENT_TYPE_MOTION; }
int32_t AInputEvent_getDeviceId(const AInputEvent *e) { return (int[]){ 5, 4, 5, -1, 7, 4 }[which(e)]; }
int32_t AInputEvent_getSource(const AInputEvent *e) { return (int[]){ 0x501, 0x1002, 0x1000010, 0x101, 0x2002, 0x5002 }[which(e)]; }
int32_t AKeyEvent_getAction(const AInputEvent *e) { (void)e; return 0; }
int32_t AKeyEvent_getKeyCode(const AInputEvent *e) { return which(e) == BACK ? 4 : 96; }
int32_t AKeyEvent_getRepeatCount(const AInputEvent *e) { (void)e; return 0; }
int32_t AKeyEvent_getFlags(const AInputEvent *e) { return which(e) == BACK ? 0x48 : 8; }
int64_t AKeyEvent_getEventTime(const AInputEvent *e) { (void)e; return 123456789012; }
int32_t AMotionEvent_getAction(const AInputEvent *e) { return (int[]){ 0, 6 | 1 << 8, 2, 0, 0, 9 }[which(e)]; }
int32_t AMotionEvent_getFlags(const AInputEvent *e) { CHECK(which(e) == FINGER); return 0x20; }
int64_t AMotionEvent_getEventTime(const AInputEvent *e) { CHECK(which(e) == FINGER || which(e) == STICKS); return 123456789012; }
size_t AMotionEvent_getPointerCount(const AInputEvent *e) { CHECK(which(e) == FINGER); return 3; }
int32_t AMotionEvent_getPointerId(const AInputEvent *e, size_t i) { CHECK(which(e) == FINGER && i < 3); return IDS[i]; }
int32_t AMotionEvent_getToolType(const AInputEvent *e, size_t i) { CHECK(which(e) == FINGER && !i); return 1; }
/* Where it is now. The older places are 5 pixels away, each. */
static float place(const AInputEvent *e, size_t i, int y) { CHECK(which(e) == FINGER && i < 3); return y ? 50.0f + (float)i : 100.0f * (float)i + 7.0f; }
float AMotionEvent_getX(const AInputEvent *e, size_t i) { return place(e, i, 0); }
float AMotionEvent_getY(const AInputEvent *e, size_t i) { return place(e, i, 1); }
size_t AMotionEvent_getHistorySize(const AInputEvent *e) { CHECK(which(e) == FINGER); return 2; }
float AMotionEvent_getHistoricalX(const AInputEvent *e, size_t i, size_t h) { return place(e, i, 0) - 5.0f * (float)(2 - h); }
float AMotionEvent_getHistoricalY(const AInputEvent *e, size_t i, size_t h) { return place(e, i, 1) - 5.0f * (float)(2 - h); }
float AMotionEvent_getAxisValue(const AInputEvent *e, int32_t axis, size_t pointer) { CHECK(which(e) == STICKS && !pointer); return (float)axis / 32.0f; }
struct AConfiguration { int filled; };
AConfiguration *AConfiguration_new(void) { return calloc(1, sizeof(AConfiguration)); }
void AConfiguration_delete(AConfiguration *c) { free(c); }
void AConfiguration_fromAssetManager(AConfiguration *c, AAssetManager *m) { c->filled = m == (AAssetManager *)3; }
int32_t AConfiguration_getUiModeType(AConfiguration *c) { return c->filled ? 7 : 0; }
int32_t AConfiguration_getSmallestScreenWidthDp(AConfiguration *c) { return c->filled ? 600 : 0; }
int32_t AConfiguration_getDensity(AConfiguration *c) { return c->filled ? density : 0; }
int32_t AConfiguration_getTouchscreen(AConfiguration *c) { return c->filled ? 3 : 1; }
int __android_log_write(int level, const char *tag, const char *text) { said++; dprintf(9, "%d %s: %s\n", level, tag, text); return 1; }
int __system_property_get(const char *name, char *out) { if (strcmp(name, "ro.product.manufacturer")) return 0; strcpy(out, "Oculus"); return 6; }
static struct JNINativeInterface env_has;
static const struct JNINativeInterface *env = &env_has;
static _Thread_local int is_attached;
static jint j_get_env(JavaVM *vm, void **out, jint version) { (void)vm; CHECK(version == JNI_VERSION_1_6); *out = is_attached ? (void *)&env : NULL; return is_attached ? JNI_OK : JNI_EDETACHED; }
static jint attach(JavaVM *vm, JNIEnv **out, void *args) { (void)vm, (void)args; *out = (JNIEnv *)&env; is_attached = 1; attached++; return 0; }
static jint detach(JavaVM *vm) { (void)vm; is_attached = 0; attached--; return 0; }
static int has_insets(int left, int top, int right, int bottom) { return insets_seen[0] == left && insets_seen[1] == top && insets_seen[2] == right && insets_seen[3] == bottom; }
static jobject new_reference(JNIEnv *env, jobject o) { (void)env; references++; return o; }
static void delete_reference(JNIEnv *env, jobject o) { (void)env, (void)o; references--; }

int main(int argc, char **argv) {
    (void)argv;
    dup2(1, 9);
    /* This is Android's thread, which Java made. */
    is_attached = 1;
    static struct JNIInvokeInterface vm_has;
    static const struct JNIInvokeInterface *vm = &vm_has;
    vm_has.AttachCurrentThread = attach, vm_has.DetachCurrentThread = detach;
    env_has.NewGlobalRef = new_reference, env_has.DeleteGlobalRef = delete_reference;
    vm_has.GetEnv = j_get_env;
    java_fill(&env_has);
    static Object activity = { "android/app/NativeActivity", 0 };
    fault = argc > 1;
    for (int round = 1; round <= 3; round++) {
        ANativeActivityCallbacks call;
        ANativeActivity a;
        memset(&call, 0, sizeof call), memset(&a, 0, sizeof a);
        a.callbacks = &call, a.vm = (JavaVM *)&vm, a.env = (JNIEnv *)&env, a.clazz = (jobject)&activity, a.assetManager = (AAssetManager *)3, a.sdkVersion = (int[]){ 34, 28, 36 }[round - 1];
        java.cutout_mode = java.hidden = java.flags = 0, turned = upright = 0, density = 420;
        for (int k = 0; k < 4; k++) java.bars[k] = java.camera[k] = 0;
        java.camera[0] = 90, java.bars[3] = 40;
        got = finished_inputs = used_inputs = 0;
        sausage_android_create((uint64_t)(uintptr_t)&a);
        CHECK(java.cutout_mode == (round == 2 ? 1 : 3) && java.hidden == (round == 2 ? 0 : 519) && java.flags == (round == 2 ? 0x1706 : 0));
        ANativeWindow *window = (ANativeWindow *)77;
        AInputQueue *input = (AInputQueue *)5;
        call.onStart(&a);
        call.onInputQueueCreated(&a, input);
        inputs = 30;
        for (int i = 0; i < 10; i++) {
            call.onResume(&a);
            window_alive = 1;
            call.onNativeWindowCreated(&a, window);
            call.onWindowFocusChanged(&a, 1);
            usleep(2000);
            call.onPause(&a);
            call.onNativeWindowDestroyed(&a, window);
            window_alive = 0;
            call.onStop(&a);
            call.onStart(&a);
        }
        for (int i = 0; finished_inputs < 30 && i < 200; i++) usleep(10000);
        CHECK(finished_inputs == 30 && used_inputs == 20);
        /* A phone that is turned over: the camera is at the other side, and nobody says so. The game asks. */
        window_alive = 1;
        call.onNativeWindowCreated(&a, window);
        for (int i = 0; !has_insets(90, 0, 0, 40) && i < 200; i++) loop(10);
        CHECK(has_insets(90, 0, 0, 40) && dpi_seen == 420 && touch_seen == 1);
        java.camera[0] = 0, java.camera[2] = 90;
        for (int i = 0; !has_insets(0, 0, 90, 40) && i < 200; i++) loop(10);
        CHECK(has_insets(0, 0, 90, 40));
        /* What has not changed is not told again. */
        int told = screens;
        for (int i = 0; i < 20; i++) loop(5), call.onContentRectChanged(&a, NULL);
        CHECK(screens == told);
        /* Turned to the side, also without a word of it, and onto a denser screen. */
        upright = 1, java.camera[2] = 0, java.camera[1] = 90, density = 560;
        if (round == 2) call.onConfigurationChanged(&a);
        for (int i = 0; !(turned && has_insets(0, 90, 0, 40)) && i < 200; i++) loop(10);
        CHECK(turned && has_insets(0, 90, 0, 40) && dpi_seen == 560);
        call.onNativeWindowDestroyed(&a, window);
        window_alive = 0;
        loop(0);
        call.onInputQueueDestroyed(&a, input);
        call.onDestroy(&a);
        CHECK(!used_late && !attached && references == 1 && finished == round);
    }
    for (int i = 0; said < 6 && i < 200; i++) usleep(10000);
    CHECK(said == 6);
    uint64_t facts[4];
    sausage_android_system(facts, 4);
    CHECK(facts[0] && !facts[2] && facts[3] == 6);
    /* The game is over, and a last word of it finds no activity. */
    sausage_android_look();
    loop(100);
    dprintf(9, "30 windows went, none was used after that\n");
}
