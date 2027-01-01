/* Android's part, played on a desktop: three activities in one process, whose windows go and come ten times each while the game runs.
 * tools/android_proof.ts builds it with csrc/activity.c compiled as for Android. With an argument the game ends in a fault. */
#define _GNU_SOURCE /* off64_t */
#include "android_host.h"
#include "java.h"
#include <android/configuration.h>
#include <android/native_activity.h>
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
extern void sausage_android_system(uint64_t *out, size_t room);

static atomic_int finished, window_alive, used_late, attached, references, inputs, said, used_inputs, finished_inputs;
static int fault;


/* Android's events: a pad's button, a finger, a pad's sticks and Back from the system, in turns. Their number is their address. */
enum { PAD_KEY, FINGER, STICKS, BACK };
static int which(const AInputEvent *e) { return (int)((uintptr_t)e - 1) % 4; }

static void read_input(void) {
    SausageAndroidInput in[8];
    uint32_t used[8], n;
    while ((n = sausage_android_input_take(in, 8))) {
        for (uint32_t i = 0; i < n; i++) {
            if (in[i].kind == INPUT_KEY) CHECK((in[i].device == 5 && in[i].code == 96 && in[i].action == 0) || (in[i].device == -1 && in[i].code == 4));
            if (in[i].kind == INPUT_JOYSTICK) for (int a = 0; a < SAUSAGE_ANDROID_AXES; a++) CHECK(in[i].axes[a] == (float)((int[])SAUSAGE_ANDROID_AXIS_LIST)[a] / 32.0f);
            used[i] = in[i].device == 5;
            CHECK(in[i].kind != INPUT_OTHER || !used[i]);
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
    CHECK(!java.frames && !java.thrown);
}
/* Any call may throw. Then the answers are poorer, and nothing is called with an exception on its way. */
static void ask_failing_java(void) {
    int32_t ids[32];
    SausageAndroidPad pad;
    for (int at = 1;; at++) {
        java.calls = 0, java.throw_at = at;
        sausage_android_devices(ids, 32), sausage_android_pad(5, &pad, 1), sausage_android_focus(1), sausage_android_focus(0);
        CHECK(!java.frames && !java.thrown);
        if (java.calls < at) { CHECK(at > 30); break; }
    }
    java.throw_at = 0;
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
        uint32_t n = sausage_android_take(queue, e, 32, 5);
        uint64_t seq = 0;
        for (uint32_t i = 0; i < n; i++) {
            seq = e[i].seq;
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
int32_t ANativeWindow_getWidth(ANativeWindow *w) { (void)w; return 64; }
int32_t ANativeWindow_getHeight(ANativeWindow *w) { (void)w; return 48; }
static int got;
int32_t AInputQueue_getEvent(AInputQueue *q, AInputEvent **e) { (void)q; if (got >= inputs) return -1; *e = (AInputEvent *)(uintptr_t)(++got); return 0; }
int32_t AInputQueue_preDispatchEvent(AInputQueue *q, AInputEvent *e) { (void)q, (void)e; return 0; }
void AInputQueue_finishEvent(AInputQueue *q, AInputEvent *e, int handled) { CHECK(q == (AInputQueue *)5); CHECK(handled == (which(e) == PAD_KEY || which(e) == STICKS)); used_inputs += handled; finished_inputs++; }
int32_t AInputEvent_getType(const AInputEvent *e) { return which(e) == PAD_KEY || which(e) == BACK ? AINPUT_EVENT_TYPE_KEY : AINPUT_EVENT_TYPE_MOTION; }
int32_t AInputEvent_getDeviceId(const AInputEvent *e) { return (int[]){ 5, 4, 5, -1 }[which(e)]; }
int32_t AInputEvent_getSource(const AInputEvent *e) { return (int[]){ 0x501, 0x1002, 0x1000010, 0x101 }[which(e)]; }
int32_t AKeyEvent_getAction(const AInputEvent *e) { (void)e; return 0; }
int32_t AKeyEvent_getKeyCode(const AInputEvent *e) { return which(e) == BACK ? 4 : 96; }
int32_t AKeyEvent_getRepeatCount(const AInputEvent *e) { (void)e; return 0; }
int32_t AMotionEvent_getAction(const AInputEvent *e) { CHECK(which(e) == STICKS); return 2; }
float AMotionEvent_getAxisValue(const AInputEvent *e, int32_t axis, size_t pointer) { CHECK(which(e) == STICKS && !pointer); return (float)axis / 32.0f; }
struct AConfiguration { int filled; };
AConfiguration *AConfiguration_new(void) { return calloc(1, sizeof(AConfiguration)); }
void AConfiguration_delete(AConfiguration *c) { free(c); }
void AConfiguration_fromAssetManager(AConfiguration *c, AAssetManager *m) { c->filled = m == (AAssetManager *)3; }
int32_t AConfiguration_getUiModeType(AConfiguration *c) { return c->filled ? 7 : 0; }
int32_t AConfiguration_getSmallestScreenWidthDp(AConfiguration *c) { return c->filled ? 600 : 0; }
int __android_log_write(int level, const char *tag, const char *text) { said++; dprintf(9, "%d %s: %s\n", level, tag, text); return 1; }
int __system_property_get(const char *name, char *out) { if (strcmp(name, "ro.product.manufacturer")) return 0; strcpy(out, "Oculus"); return 6; }
static struct JNINativeInterface env_has;
static const struct JNINativeInterface *env = &env_has;
static _Thread_local int is_attached;
static jint j_get_env(JavaVM *vm, void **out, jint version) { (void)vm; CHECK(version == JNI_VERSION_1_6); *out = is_attached ? (void *)&env : NULL; return is_attached ? JNI_OK : JNI_EDETACHED; }
static jint attach(JavaVM *vm, JNIEnv **out, void *args) { (void)vm, (void)args; *out = (JNIEnv *)&env; is_attached = 1; attached++; return 0; }
static jint detach(JavaVM *vm) { (void)vm; is_attached = 0; attached--; return 0; }
static jobject new_reference(JNIEnv *env, jobject o) { (void)env; references++; return o; }
static void delete_reference(JNIEnv *env, jobject o) { (void)env, (void)o; references--; }

int main(int argc, char **argv) {
    (void)argv;
    dup2(1, 9);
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
        a.callbacks = &call, a.vm = (JavaVM *)&vm, a.env = (JNIEnv *)&env, a.clazz = (jobject)&activity, a.assetManager = (AAssetManager *)3;
        got = finished_inputs = used_inputs = 0;
        sausage_android_create((uint64_t)(uintptr_t)&a);
        ANativeWindow *window = (ANativeWindow *)77;
        AInputQueue *input = (AInputQueue *)5;
        call.onStart(&a);
        call.onInputQueueCreated(&a, input);
        inputs = 20;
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
        for (int i = 0; finished_inputs < 20 && i < 200; i++) usleep(10000);
        CHECK(finished_inputs == 20 && used_inputs == 10);
        call.onInputQueueDestroyed(&a, input);
        call.onDestroy(&a);
        CHECK(!used_late && !attached && references == 1 && finished == round);
    }
    for (int i = 0; said < 6 && i < 200; i++) usleep(10000);
    CHECK(said == 6);
    uint64_t facts[4];
    sausage_android_system(facts, 4);
    CHECK(facts[0] && !facts[2] && facts[3] == 6);
    dprintf(9, "30 windows went, none was used after that\n");
}
