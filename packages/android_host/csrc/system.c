/* What only Java knows: which gamepads are there, whose turn it is to sound, what kind of device this is, and what its screen keeps for itself. All
 * calls go to classes of the system, as there is no Java of ours. Those about the screen come from Android's thread, as views want it, and the others
 * from the game's. That one is never back in Java, so each call lets go of its references by itself. */
#include "android_host.h"
#include <string.h>

#ifndef __ANDROID__
/* For tests, which say what the system says. */
static _Thread_local SausageAndroidPad pads[32];
static _Thread_local uint32_t pad_count, looked, focus_answer = 2, focus_calls, facts[3];
void sausage_android_pads_put(const SausageAndroidPad *p, size_t count) {
    pad_count = count < 32 ? (uint32_t)count : 32;
    if (pad_count) memcpy(pads, p, pad_count * sizeof *p);
}
uint32_t sausage_android_pad_bytes(void) { return sizeof(SausageAndroidPad); }
uint32_t sausage_android_pad_looks(void) { return looked; }
/* What the system answers from now on. Returns how often it was asked, and given back in the upper half. */
uint32_t sausage_android_focus_put(uint32_t answer) { focus_answer = answer; return focus_calls; }
void sausage_android_facts_put(const uint32_t *f, size_t count) { memcpy(facts, f, (count < 3 ? count : 3) * sizeof *f); }

uint32_t sausage_android_devices(int32_t *out, size_t room) {
    uint32_t n = 0;
    while (n < pad_count && n < room) { out[n] = pads[n].id; n++; }
    return n;
}
void sausage_android_pad(int32_t id, SausageAndroidPad *out, size_t room) {
    looked++;
    if (!room) return;
    *out = (SausageAndroidPad){ 0 };
    for (uint32_t i = 0; i < pad_count; i++) if (pads[i].id == id && pads[i].axes != SAUSAGE_ANDROID_NO_PAD) *out = pads[i];
}
uint32_t sausage_android_focus(uint32_t want) { focus_calls += want ? 1 : 0x10000; return focus_answer; }
void sausage_android_facts(uint32_t *out, size_t room) { for (size_t i = 0; i < room; i++) out[i] = i < 3 ? facts[i] : 0; }
#else
#include <android/configuration.h>
#include <android/input.h>
#include <android/native_activity.h>
#include <dlfcn.h>
#include <strings.h>
#include <sys/system_properties.h>

/* NULL where no activity is. Otherwise `leave` has to follow. */
static JNIEnv *enter(jobject *activity) {
    uint64_t at[2] = { 0, 0 };
    sausage_android_java(at, 2);
    if (!at[0]) return NULL;
    JavaVM *vm = (JavaVM *)(uintptr_t)at[0];
    JNIEnv *env = NULL;
    if ((*vm)->GetEnv(vm, (void **)&env, JNI_VERSION_1_6) != JNI_OK || (*env)->PushLocalFrame(env, 32)) return NULL;
    *activity = (jobject)(uintptr_t)at[1];
    return env;
}
static void leave(JNIEnv *env) {
    if ((*env)->ExceptionCheck(env)) (*env)->ExceptionClear(env);
    (*env)->PopLocalFrame(env, NULL);
}
/* With an exception on its way no call may be made, so whatever fails gives NULL from there on. */
static int bad(JNIEnv *env) {
    if (!(*env)->ExceptionCheck(env)) return 0;
    (*env)->ExceptionClear(env);
    return 1;
}
static jmethodID method(JNIEnv *env, jobject o, const char *name, const char *type) {
    if (!o) return NULL;
    jmethodID m = (*env)->GetMethodID(env, (*env)->GetObjectClass(env, o), name, type);
    return bad(env) ? NULL : m;
}
static int32_t number(JNIEnv *env, jobject o, const char *name) {
    jmethodID m = method(env, o, name, "()I");
    jint n = m ? (*env)->CallIntMethod(env, o, m) : 0;
    return bad(env) ? 0 : n;
}
#define OBJECT(out, env, o, name, type, ...) do { \
        jmethodID m_ = method(env, o, name, type); \
        out = m_ ? (*env)->CallObjectMethod(env, o, m_, ##__VA_ARGS__) : NULL; \
        if (bad(env)) out = NULL; \
    } while (0)
static jobject service(JNIEnv *env, jobject activity, const char *name) {
    jobject o;
    OBJECT(o, env, activity, "getSystemService", "(Ljava/lang/String;)Ljava/lang/Object;", (*env)->NewStringUTF(env, name));
    return o;
}

/* A method of a class that the SDK names, for an object whose own class is one of the system's hidden ones. */
static jmethodID method_of(JNIEnv *env, const char *name, const char *what, const char *type) {
    jclass c = (*env)->FindClass(env, name);
    jmethodID m = bad(env) || !c ? NULL : (*env)->GetMethodID(env, c, what, type);
    return bad(env) ? NULL : m;
}
static jobject part(JNIEnv *env, jobject o, const char *name, const char *what, const char *type) {
    jmethodID m = o ? method_of(env, name, what, type) : NULL;
    jobject r = m ? (*env)->CallObjectMethod(env, o, m) : NULL;
    return bad(env) ? NULL : r;
}
static uint32_t edge(JNIEnv *env, jobject o, const char *name, const char *what) {
    jmethodID m = o ? method_of(env, name, what, "()I") : NULL;
    jint n = m ? (*env)->CallIntMethod(env, o, m) : 0;
    return bad(env) || n < 0 ? 0 : (uint32_t)n;
}
static void set_to(JNIEnv *env, jobject o, const char *name, const char *what, jint value) {
    jmethodID m = o ? method_of(env, name, what, "(I)V") : NULL;
    if (m) (*env)->CallVoidMethod(env, o, m, value);
    bad(env);
}

/* ---- The screen, on Android's thread */

/* The game gets the whole screen, with the part around a camera, and the system's bars are away until somebody swipes them in. `first` is before
 * the window is there, and the only time that its own settings are written. */
void sausage_android_fill_screen(int first) {
    jobject activity;
    JNIEnv *env = enter(&activity);
    if (!env) return;
    int sdk = sausage_android_activity()->sdkVersion;
    jobject window = part(env, activity, "android/app/Activity", "getWindow", "()Landroid/view/Window;");
    jobject look = first ? part(env, window, "android/view/Window", "getAttributes", "()Landroid/view/WindowManager$LayoutParams;") : NULL;
    if (look) {
        jclass c = (*env)->FindClass(env, "android/view/WindowManager$LayoutParams");
        jfieldID cutout = bad(env) || !c ? NULL : (*env)->GetFieldID(env, c, "layoutInDisplayCutoutMode", "I");
        jmethodID set = bad(env) || !cutout ? NULL : method_of(env, "android/view/Window", "setAttributes", "(Landroid/view/WindowManager$LayoutParams;)V");
        if (set) {
            (*env)->SetIntField(env, look, cutout, sdk >= 30 ? 3 /* ALWAYS */ : 1 /* SHORT_EDGES */);
            (*env)->CallVoidMethod(env, window, set, look);
            bad(env);
        }
    }
    if (sdk >= 30) {
        static const char CONTROLLER[] = "android/view/WindowInsetsController";
        jobject controller = part(env, window, "android/view/Window", "getInsetsController", "()Landroid/view/WindowInsetsController;");
        jclass types = controller ? (*env)->FindClass(env, "android/view/WindowInsets$Type") : NULL;
        jmethodID bars = bad(env) || !types ? NULL : (*env)->GetStaticMethodID(env, types, "systemBars", "()I");
        jint all = bad(env) || !bars ? 0 : (*env)->CallStaticIntMethod(env, types, bars);
        if (!bad(env) && all) {
            set_to(env, controller, CONTROLLER, "setSystemBarsBehavior", 2 /* BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE */);
            set_to(env, controller, CONTROLLER, "hide", all);
        }
    } else {
        jobject view = part(env, window, "android/view/Window", "getDecorView", "()Landroid/view/View;");
        /* LAYOUT_STABLE, LAYOUT_HIDE_NAVIGATION, LAYOUT_FULLSCREEN, HIDE_NAVIGATION, FULLSCREEN and IMMERSIVE_STICKY. */
        set_to(env, view, "android/view/View", "setSystemUiVisibility", 0x1706);
    }
    leave(env);
}

/* The parts of the screen that the camera or a bar that is there now takes, and how large its points are. */
void sausage_android_read_screen(SausageAndroidEvent *out) {
    static const char INSETS[] = "android/view/WindowInsets", CUTOUT[] = "android/view/DisplayCutout";
    static const char *const BARS[4] = { "getSystemWindowInsetLeft", "getSystemWindowInsetTop", "getSystemWindowInsetRight", "getSystemWindowInsetBottom" };
    static const char *const SAFE[4] = { "getSafeInsetLeft", "getSafeInsetTop", "getSafeInsetRight", "getSafeInsetBottom" };
    ANativeActivity *a = sausage_android_activity();
    void *lib = sausage_android_library();
    AConfiguration *(*new_one)(void) = (AConfiguration *(*)(void))dlsym(lib, "AConfiguration_new");
    void (*drop)(AConfiguration *) = (void (*)(AConfiguration *))dlsym(lib, "AConfiguration_delete");
    void (*fill)(AConfiguration *, AAssetManager *) = (void (*)(AConfiguration *, AAssetManager *))dlsym(lib, "AConfiguration_fromAssetManager");
    int32_t (*density)(AConfiguration *) = (int32_t (*)(AConfiguration *))dlsym(lib, "AConfiguration_getDensity");
    int32_t (*glass)(AConfiguration *) = (int32_t (*)(AConfiguration *))dlsym(lib, "AConfiguration_getTouchscreen");
    AConfiguration *c = new_one && drop && fill && density && glass && a && a->assetManager ? new_one() : NULL;
    if (c) {
        fill(c, a->assetManager);
        int32_t dpi = density(c);
        out->dpi = dpi > 0 && dpi < ACONFIGURATION_DENSITY_ANY ? (uint32_t)dpi : 160;
        out->touch = glass(c) != ACONFIGURATION_TOUCHSCREEN_NOTOUCH;
        drop(c);
    }
    jobject activity;
    JNIEnv *env = enter(&activity);
    if (!env) return;
    jobject window = part(env, activity, "android/app/Activity", "getWindow", "()Landroid/view/Window;");
    jobject view = part(env, window, "android/view/Window", "getDecorView", "()Landroid/view/View;");
    /* None before the window is on the screen. */
    jobject insets = part(env, view, "android/view/View", "getRootWindowInsets", "()Landroid/view/WindowInsets;");
    jobject cutout = part(env, insets, INSETS, "getDisplayCutout", "()Landroid/view/DisplayCutout;");
    for (int i = 0; i < 4; i++) {
        uint32_t bar = edge(env, insets, INSETS, BARS[i]), camera = edge(env, cutout, CUTOUT, SAFE[i]);
        out->insets[i] = bar > camera ? bar : camera;
    }
    leave(env);
}

/* ---- Gamepads. There is no word when one comes, as the listener would have to be Java of ours. But InputDevice keeps the list up to date in this
 * process, and asking it again and again costs next to nothing. */

uint32_t sausage_android_devices(int32_t *out, size_t room) {
    jobject activity;
    JNIEnv *env = enter(&activity);
    uint32_t n = 0;
    if (!env) return 0;
    jclass c = (*env)->FindClass(env, "android/view/InputDevice");
    jmethodID m = bad(env) ? NULL : (*env)->GetStaticMethodID(env, c, "getDeviceIds", "()[I");
    jintArray ids = bad(env) || !m ? NULL : (jintArray)(*env)->CallStaticObjectMethod(env, c, m);
    if (!bad(env) && ids) {
        jsize len = (*env)->GetArrayLength(env, ids);
        n = (size_t)len < room ? (uint32_t)len : (uint32_t)room;
        (*env)->GetIntArrayRegion(env, ids, 0, (jsize)n, out);
        if (bad(env)) n = 0;
    }
    leave(env);
    return n;
}

static const int32_t AXES[SAUSAGE_ANDROID_AXES] = SAUSAGE_ANDROID_AXIS_LIST;

/* All 0 when it is gone or no gamepad. */
void sausage_android_pad(int32_t id, SausageAndroidPad *out, size_t room) {
    jobject activity, device = NULL;
    if (!room) return;
    *out = (SausageAndroidPad){ 0 };
    JNIEnv *env = enter(&activity);
    if (!env) return;
    jclass c = (*env)->FindClass(env, "android/view/InputDevice");
    jmethodID get = bad(env) ? NULL : (*env)->GetStaticMethodID(env, c, "getDevice", "(I)Landroid/view/InputDevice;");
    if (!bad(env) && get) device = (*env)->CallStaticObjectMethod(env, c, get, id);
    if (!bad(env) && device) {
        uint32_t sources = (uint32_t)number(env, device, "getSources");
        if ((sources & AINPUT_SOURCE_GAMEPAD) == AINPUT_SOURCE_GAMEPAD || (sources & AINPUT_SOURCE_JOYSTICK) == AINPUT_SOURCE_JOYSTICK) {
            out->id = id;
            out->vendor = (uint32_t)number(env, device, "getVendorId");
            out->product = (uint32_t)number(env, device, "getProductId");
            jmethodID range = method(env, device, "getMotionRange", "(II)Landroid/view/InputDevice$MotionRange;");
            for (int i = 0; range && i < SAUSAGE_ANDROID_AXES; i++) {
                jobject r = (*env)->CallObjectMethod(env, device, range, AXES[i], (jint)AINPUT_SOURCE_JOYSTICK);
                if (!bad(env) && r) { out->axes |= 1u << i; (*env)->DeleteLocalRef(env, r); }
            }
            /* The system's own name for this very pad, which is the same when it comes back. */
            jobject name;
            OBJECT(name, env, device, "getDescriptor", "()Ljava/lang/String;");
            const char *text = name ? (*env)->GetStringUTFChars(env, (jstring)name, NULL) : NULL;
            if (text && *text) {
                uint64_t h = 0xcbf29ce484222325u;
                for (const char *p = text; *p; p++) h = (h ^ (unsigned char)*p) * 0x100000001b3u;
                out->fingerprint = h ? h : 1;
            }
            if (text) (*env)->ReleaseStringUTFChars(env, (jstring)name, text);
        }
    }
    leave(env);
}

/* ---- Audio focus */

static jobject made(JNIEnv *env, const char *name, const char *type, jint value) {
    jclass c = (*env)->FindClass(env, name);
    jmethodID m = bad(env) ? NULL : (*env)->GetMethodID(env, c, "<init>", type);
    jobject o = bad(env) || !m ? NULL : type[1] == 'I' ? (*env)->NewObject(env, c, m, value) : (*env)->NewObject(env, c, m);
    return bad(env) ? NULL : o;
}
/* What is asked for and given back has to be the same object. */
static jobject request;
static jobject make_request(JNIEnv *env) {
    jobject b = made(env, "android/media/AudioAttributes$Builder", "()V", 0), o;
    OBJECT(b, env, b, "setUsage", "(I)Landroid/media/AudioAttributes$Builder;", (jint)14 /* USAGE_GAME */);
    OBJECT(b, env, b, "build", "()Landroid/media/AudioAttributes;");
    if (!b) return NULL;
    o = made(env, "android/media/AudioFocusRequest$Builder", "(I)V", 1 /* AUDIOFOCUS_GAIN */);
    OBJECT(o, env, o, "setAudioAttributes", "(Landroid/media/AudioAttributes;)Landroid/media/AudioFocusRequest$Builder;", b);
    OBJECT(o, env, o, "build", "()Landroid/media/AudioFocusRequest;");
    return o ? (*env)->NewGlobalRef(env, o) : NULL;
}

/* Asks for it, or gives it back. 1 when it was granted or given back, 0 when somebody else may sound now, as in a call, and 2 when nobody knows. */
uint32_t sausage_android_focus(uint32_t want) {
    jobject activity;
    JNIEnv *env = enter(&activity);
    uint32_t answer = 2;
    if (!env) return answer;
    if (!request && want) request = make_request(env);
    jobject audio = request ? service(env, activity, "audio") : NULL;
    jmethodID m = method(env, audio, want ? "requestAudioFocus" : "abandonAudioFocusRequest", "(Landroid/media/AudioFocusRequest;)I");
    if (m) {
        jint said = (*env)->CallIntMethod(env, audio, m, request);
        if (!bad(env)) answer = said == 1 /* AUDIOFOCUS_REQUEST_GRANTED */;
    }
    leave(env);
    return answer;
}

/* ---- The device */

/* The type of `uiMode`, the least width of the screen in dp, and signs of a headset: a bit for each of FEATURES, and the next one for the maker. */
void sausage_android_facts(uint32_t *out, size_t room) {
    static const char *const FEATURES[] = { "android.hardware.vr.headtracking", "android.software.xr.api.openxr", "oculus.hardware.standalone_vr" };
    enum { COUNT = sizeof FEATURES / sizeof *FEATURES };
    static uint32_t signs, asked;
    for (size_t i = 0; i < room; i++) out[i] = 0;
    ANativeActivity *a = sausage_android_activity();
    if (room < 3 || !a) return;
    void *lib = sausage_android_library();
    AConfiguration *(*new_one)(void) = (AConfiguration *(*)(void))dlsym(lib, "AConfiguration_new");
    void (*drop)(AConfiguration *) = (void (*)(AConfiguration *))dlsym(lib, "AConfiguration_delete");
    void (*fill)(AConfiguration *, AAssetManager *) = (void (*)(AConfiguration *, AAssetManager *))dlsym(lib, "AConfiguration_fromAssetManager");
    int32_t (*mode)(AConfiguration *) = (int32_t (*)(AConfiguration *))dlsym(lib, "AConfiguration_getUiModeType");
    int32_t (*width)(AConfiguration *) = (int32_t (*)(AConfiguration *))dlsym(lib, "AConfiguration_getSmallestScreenWidthDp");
    AConfiguration *c = new_one && drop && fill && mode && width && a->assetManager ? new_one() : NULL;
    if (c) {
        fill(c, a->assetManager);
        out[0] = (uint32_t)mode(c);
        out[1] = (uint32_t)width(c);
        drop(c);
    }
    jobject activity;
    JNIEnv *env = asked ? NULL : enter(&activity);
    if (env) {
        asked = 1;
        jobject packages;
        OBJECT(packages, env, activity, "getPackageManager", "()Landroid/content/pm/PackageManager;");
        jmethodID has = method(env, packages, "hasSystemFeature", "(Ljava/lang/String;)Z");
        for (int i = 0; has && i < COUNT; i++) {
            jboolean yes = (*env)->CallBooleanMethod(env, packages, has, (*env)->NewStringUTF(env, FEATURES[i]));
            if (!bad(env) && yes) signs |= 1u << i;
        }
        char maker[PROP_VALUE_MAX] = { 0 };
        __system_property_get("ro.product.manufacturer", maker);
        if (!strcasecmp(maker, "oculus") || !strcasecmp(maker, "meta")) signs |= 1u << COUNT;
        leave(env);
    }
    out[2] = signs;
}
#endif
