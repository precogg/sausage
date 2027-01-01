/* Android's part, played on a desktop: three activities in one process, whose windows go and come ten times each while the game runs.
 * tools/android_proof.ts builds it with csrc/activity.c compiled as for Android. With an argument the game ends in a fault. */
#define _GNU_SOURCE /* off64_t */
#include "android_host.h"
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
extern void sausage_android_idle(void);
extern void sausage_android_system(uint64_t *out, size_t room);

static atomic_int finished, window_alive, used_late, attached, references, inputs, said;
static int fault;

#define CHECK(x) do { if (!(x)) { dprintf(9, "%d: not so: %s\n", __LINE__, #x); _exit(1); } } while (0)

/* ---- Blood's runtime and the game */
int32_t blood_last_trap_code(void) { return fault; }
const char *blood_last_trap_msg(void) { return "made on purpose"; }
void sausage_android_main(void) {
    SausageAndroidEvent e[32];
    uint64_t queue = sausage_android_queue();
    int shown = 0;
    fprintf(stderr, "game starts\n");
    for (;;) {
        sausage_android_idle();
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
int32_t AInputQueue_getEvent(AInputQueue *q, AInputEvent **e) { (void)q; if (inputs <= 0) return -1; *e = (AInputEvent *)1; return 0; }
int32_t AInputQueue_preDispatchEvent(AInputQueue *q, AInputEvent *e) { (void)q, (void)e; return 0; }
void AInputQueue_finishEvent(AInputQueue *q, AInputEvent *e, int handled) { (void)q, (void)e; CHECK(!handled); inputs--; }
int __android_log_write(int level, const char *tag, const char *text) { said++; dprintf(9, "%d %s: %s\n", level, tag, text); return 1; }
int __system_property_get(const char *name, char *out) { (void)name, (void)out; return 0; }
static jint attach(JavaVM *vm, JNIEnv **env, void *args) { (void)vm, (void)args; *env = (JNIEnv *)1; attached++; return 0; }
static jint detach(JavaVM *vm) { (void)vm; attached--; return 0; }
static jobject new_reference(JNIEnv *env, jobject o) { (void)env; references++; return o; }
static void delete_reference(JNIEnv *env, jobject o) { (void)env, (void)o; references--; }

int main(int argc, char **argv) {
    (void)argv;
    dup2(1, 9);
    static struct JNIInvokeInterface vm_has;
    static struct JNINativeInterface env_has;
    static const struct JNIInvokeInterface *vm = &vm_has;
    static const struct JNINativeInterface *env = &env_has;
    vm_has.AttachCurrentThread = attach, vm_has.DetachCurrentThread = detach;
    env_has.NewGlobalRef = new_reference, env_has.DeleteGlobalRef = delete_reference;
    fault = argc > 1;
    for (int round = 1; round <= 3; round++) {
        ANativeActivityCallbacks call;
        ANativeActivity a;
        memset(&call, 0, sizeof call), memset(&a, 0, sizeof a);
        a.callbacks = &call, a.vm = (JavaVM *)&vm, a.env = (JNIEnv *)&env, a.clazz = (jobject)7;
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
        for (int i = 0; inputs && i < 200; i++) usleep(10000);
        CHECK(!inputs);
        call.onInputQueueDestroyed(&a, input);
        call.onDestroy(&a);
        CHECK(!used_late && !attached && !references && finished == round);
    }
    for (int i = 0; said < 6 && i < 200; i++) usleep(10000);
    CHECK(said == 6);
    uint64_t facts[4];
    sausage_android_system(facts, 4);
    CHECK(facts[0] && !facts[2] && facts[3] == 6);
    dprintf(9, "30 windows went, none was used after that\n");
}
