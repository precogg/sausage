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

#ifdef __ANDROID__
/* The one that runs, or NULL. */
struct ANativeActivity *sausage_android_activity(void);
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
