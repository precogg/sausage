/* Java as csrc/system.c calls it, on a desktop. It is strict: a call with an exception on its way, without a frame or on nothing ends the test.
 * Each class and method that was asked for is written down once, for tools/android_proof.ts to look up in the SDK's android.jar. */
#pragma once
#include <jni.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define CHECK(x) do { if (!(x)) { dprintf(9, "%s:%d: not so: %s\n", __FILE__, __LINE__, #x); _exit(1); } } while (0)

typedef struct { const char *class; int n; } Object;
typedef struct { char class[64], name[40], type[80]; } Method;
static struct {
    int calls, throw_at, thrown, frames, attached;
    int usage, focus, asked, given, answer, quest;
    Object *request;
} java = { .answer = 1, .quest = 1 };
static Method methods[64];
static Object objects[4096];

/* One more call, which may throw. 0 when it does. */
static int call(void) {
    CHECK(!java.thrown && java.frames > 0);
    if (++java.calls == java.throw_at) { java.thrown = 1; return 0; }
    return 1;
}
static jobject object(const char *class, int n) {
    static int next;
    Object *o = &objects[next++ % 4096];
    *o = (Object){ class, n };
    return (jobject)o;
}
static const char *kept(const char *text) {
    static char words[64][80];
    int i = 0;
    while (words[i][0] && strcmp(words[i], text)) CHECK(++i < 64);
    return words[i][0] ? words[i] : strcpy(words[i], text);
}
static const char *class_of(jobject o) { CHECK(o); return ((Object *)o)->class; }

static jint j_get_env(JavaVM *vm, void **env, jint version);
static jint j_push(JNIEnv *e, jint n) { (void)e; CHECK(n > 0 && !java.thrown); java.frames++; return 0; }
static jobject j_pop(JNIEnv *e, jobject o) { (void)e; java.frames--; CHECK(java.frames >= 0); return o; }
static jboolean j_check(JNIEnv *e) { (void)e; return (jboolean)java.thrown; }
static void j_clear(JNIEnv *e) { (void)e; java.thrown = 0; }
static jclass j_find(JNIEnv *e, const char *name) { (void)e; return call() ? (jclass)object(kept(name), 0) : NULL; }
static jclass j_class(JNIEnv *e, jobject o) { (void)e; CHECK(!java.thrown); return (jclass)object(class_of(o), 0); }
static jmethodID j_method(JNIEnv *e, jclass c, const char *name, const char *type) {
    (void)e;
    const char *class = class_of(c);
    if (!call()) return NULL;
    Method *m = methods;
    while (m->name[0] && (strcmp(m->class, class) || strcmp(m->name, name) || strcmp(m->type, type))) m++;
    CHECK(m < methods + 63);
    if (!m->name[0]) {
        snprintf(m->class, sizeof m->class, "%s", class), snprintf(m->name, sizeof m->name, "%s", name), snprintf(m->type, sizeof m->type, "%s", type);
        dprintf(9, "java %s %s %s\n", class, name, type);
    }
    return (jmethodID)m;
}
static jstring j_string(JNIEnv *e, const char *text) { (void)e; CHECK(!java.thrown); return (jstring)object(kept(text), 0); }
static const char *j_text(JNIEnv *e, jstring s, jboolean *copy) { (void)e, (void)copy; CHECK(!java.thrown); return class_of((jobject)s); }
static void j_text_done(JNIEnv *e, jstring s, const char *t) { (void)e, (void)s, (void)t; }
static void j_drop(JNIEnv *e, jobject o) { (void)e, (void)o; }

/* Pads 5 and 6, and a keyboard 3. */
static int pad_six = 1;
static int is(jmethodID m, const char *name) { CHECK(m); return !strcmp(((Method *)m)->name, name); }
static jobject j_static(JNIEnv *e, jclass c, jmethodID m, ...) {
    (void)e;
    CHECK(!strcmp(class_of((jobject)c), "android/view/InputDevice"));
    if (!call()) return NULL;
    if (is(m, "getDeviceIds")) return object("[I", 2 + pad_six);
    CHECK(is(m, "getDevice"));
    va_list a; va_start(a, m); int id = va_arg(a, int); va_end(a);
    return id == 3 || id == 5 || (id == 6 && pad_six) ? object("android/view/InputDevice", id) : NULL;
}
static jsize j_length(JNIEnv *e, jarray a) { (void)e; CHECK(!java.thrown); return ((Object *)a)->n; }
static void j_region(JNIEnv *e, jintArray a, jsize at, jsize n, jint *out) { (void)e; CHECK(a && !at && n <= 3); if (call()) for (int i = 0; i < n; i++) out[i] = (int[]){ 3, 5, 6 }[i]; }
static jobject j_object(JNIEnv *e, jobject o, jmethodID m, ...) {
    (void)e;
    CHECK(o && !strcmp(((Method *)m)->class, class_of(o)));
    if (!call()) return NULL;
    va_list a; va_start(a, m);
    jobject r = NULL;
    if (is(m, "getSystemService")) { CHECK(!strcmp(class_of(va_arg(a, jobject)), "audio")); r = object("android/media/AudioManager", 0); }
    else if (is(m, "getPackageManager")) r = object("android/content/pm/PackageManager", 0);
    else if (is(m, "setUsage")) { java.usage = va_arg(a, int); r = o; }
    else if (is(m, "setAudioAttributes")) { CHECK(!strcmp(class_of(va_arg(a, jobject)), "android/media/AudioAttributes")); r = o; }
    else if (is(m, "build")) r = object(strstr(class_of(o), "Focus") ? "android/media/AudioFocusRequest" : "android/media/AudioAttributes", 0);
    else if (is(m, "getDescriptor")) r = object(((Object *)o)->n == 5 ? "five" : "six", 0);
    else {
        CHECK(is(m, "getMotionRange"));
        int axis = va_arg(a, int), source = va_arg(a, int);
        CHECK(source == 0x1000010);
        if (axis != 12 && axis != 13) r = object("android/view/InputDevice$MotionRange", 0);
    }
    va_end(a);
    return r;
}
static jint j_int(JNIEnv *e, jobject o, jmethodID m, ...) {
    (void)e;
    CHECK(o && !strcmp(((Method *)m)->class, class_of(o)));
    if (!call()) return 0;
    int id = ((Object *)o)->n;
    if (is(m, "getSources")) return id == 3 ? 0x101 : 0x1000511;
    if (is(m, "getVendorId")) return 0x045e;
    if (is(m, "getProductId")) return 0x0b12;
    va_list a; va_start(a, m);
    Object *r = va_arg(a, Object *);
    va_end(a);
    CHECK(r && !strcmp(r->class, "android/media/AudioFocusRequest"));
    if (is(m, "requestAudioFocus")) { java.asked++; java.request = r; return java.answer; }
    CHECK(is(m, "abandonAudioFocusRequest") && r == java.request);
    java.given++;
    return 1;
}
static jboolean j_boolean(JNIEnv *e, jobject o, jmethodID m, ...) {
    (void)e;
    CHECK(o && is(m, "hasSystemFeature"));
    if (!call()) return 0;
    va_list a; va_start(a, m);
    const char *feature = class_of(va_arg(a, jobject));
    va_end(a);
    return java.quest && !strcmp(feature, "android.hardware.vr.headtracking");
}
static jobject j_new(JNIEnv *e, jclass c, jmethodID m, ...) { (void)e; CHECK(c && is(m, "<init>")); return call() ? object(class_of((jobject)c), 0) : NULL; }

static void java_fill(struct JNINativeInterface *t) {
    t->PushLocalFrame = j_push, t->PopLocalFrame = j_pop, t->ExceptionCheck = j_check, t->ExceptionClear = j_clear, t->FindClass = j_find, t->GetObjectClass = j_class;
    t->GetMethodID = j_method, t->GetStaticMethodID = j_method, t->NewStringUTF = j_string, t->GetStringUTFChars = j_text, t->ReleaseStringUTFChars = j_text_done;
    t->DeleteLocalRef = j_drop, t->CallStaticObjectMethod = j_static, t->GetArrayLength = j_length, t->GetIntArrayRegion = j_region;
    t->CallObjectMethod = j_object, t->CallIntMethod = j_int, t->CallBooleanMethod = j_boolean, t->NewObject = j_new;
}
