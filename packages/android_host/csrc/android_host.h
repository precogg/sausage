/* Between Android's thread, which calls an activity's callbacks, and the one thread of the game. */
#ifndef SAUSAGE_ANDROID_HOST_H
#define SAUSAGE_ANDROID_HOST_H
#include <stddef.h>
#include <stdint.h>

/* As `EventKind` in src/lifecycle.blood. */
enum { EV_START = 1, EV_RESUME, EV_PAUSE, EV_STOP, EV_DESTROY, EV_WINDOW, EV_RESIZE, EV_WINDOW_GONE, EV_FOCUS, EV_LOW_MEMORY };

/* As `Event` there. */
typedef struct {
    uint32_t kind, value;
    uint32_t width, height;
    uint64_t window;
    uint64_t seq; /* Counts from 1. `done` with it lets go of whoever waits. */
} SausageAndroidEvent;

enum { SAUSAGE_ANDROID_FOREVER = 0xffffffffu };

/* Returns 1 when the game is done with the event, or has ended; 0 when it was not within `wait_ms`, which may be 0. */
uint32_t sausage_android_put(uint64_t queue, SausageAndroidEvent e, uint32_t wait_ms);
void sausage_android_queue_init(uint64_t queue);
void sausage_android_end(uint64_t queue);
size_t sausage_android_queue_bytes(void);

/* ---- Input. As `InputKind`, `InputEvent` and `PadInfo` in src/pads.blood. A finger will be one more kind. */
enum { INPUT_OTHER, INPUT_KEY, INPUT_JOYSTICK };
/* X, Y, Z, RX, RY, RZ, HAT_X, HAT_Y, LTRIGGER, RTRIGGER, GAS, BRAKE of AMOTION_EVENT_AXIS_*. */
enum { SAUSAGE_ANDROID_AXES = 12 };
#define SAUSAGE_ANDROID_AXIS_LIST { 0, 1, 11, 12, 13, 14, 15, 16, 17, 18, 22, 23 }
typedef struct {
    uint32_t kind;
    int32_t device;
    uint32_t source;
    int32_t action, code;
    uint32_t repeat;
    float axes[SAUSAGE_ANDROID_AXES];
} SausageAndroidInput;
typedef struct {
    int32_t id; /* 0: none */
    uint32_t vendor, product;
    uint32_t axes; /* A bit for each axis that it has, by its place above. */
    uint64_t fingerprint;
} SausageAndroidPad;
/* In a test's `axes`: a device that is no gamepad. */
#define SAUSAGE_ANDROID_NO_PAD 0xffffffffu

/* ---- Between the C files. The activity is NULL where there is none, and its second word in `java` a global reference. */
struct ANativeActivity *sausage_android_activity(void);
void sausage_android_java(uint64_t *out, size_t room);
void *sausage_android_library(void);
void sausage_android_set_input(void *queue);
#ifdef __ANDROID__
__attribute__((noreturn)) void sausage_android_stop(const char *why, const char *more);
#endif

/* Cuts text into lines for `tell`, which gets each with a zero at its end. Android's log cuts off what is longer than about 4000 bytes. */
enum { SAUSAGE_ANDROID_LINE = 4000 };
typedef struct {
    void (*tell)(const char *line);
    size_t used;
    uint64_t lines;
    char text[SAUSAGE_ANDROID_LINE + 1];
} SausageAndroidLines;
void sausage_android_lines_add(SausageAndroidLines *l, const char *text, size_t len);
void sausage_android_lines_end(SausageAndroidLines *l);
#endif
