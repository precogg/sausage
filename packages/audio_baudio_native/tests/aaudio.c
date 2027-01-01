/* Android's libaaudio.so, as far as src/aaudio.blood calls it. A stream takes sound at 48 kHz by the clock. It counts what the real one would
 * forgive or crash on: calls from a second thread, on a closed stream, and a start without sound. There are no callbacks on purpose. */
#define _GNU_SOURCE
#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>
#include <time.h>

enum { STREAMS = 64, CAPACITY = 1920 };
enum { OPEN = 2, STARTED = 4, STOPPED = 10, CLOSED = 12, LOST = 13 };
enum { ERROR_LOST = -899, ERROR_NO_SERVICE = -881 };
typedef struct { int state, size, gap, gaps; int64_t since, written, missed; } Stream;

static Stream streams[STREAMS];
static atomic_int opened, closed, misuse, refusals, unplugged, dead;
static atomic_long frames;
static pthread_t owner;
static int owned, set[6];

static void from_one_thread(void) {
    if (!owned) owner = pthread_self(), owned = 1;
    else if (!pthread_equal(owner, pthread_self())) misuse++;
}
static Stream *of(void *s) {
    from_one_thread();
    if (((Stream *)s)->state == CLOSED) misuse++;
    return s;
}
static int64_t played(Stream *s) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (((int64_t)t.tv_sec * 1000000000 + t.tv_nsec) - s->since) * 48000 / 1000000000;
}
static int64_t waiting(Stream *s) {
    if (s->state != STARTED || dead) return s->written;
    int64_t left = s->written + s->missed - played(s);
    if (left < 0) { s->gaps += !s->gap; s->gap = 1; s->missed -= left; return 0; }
    return left;
}

int AAudio_createStreamBuilder(void **out) { from_one_thread(); *out = set; return 0; }
void AAudioStreamBuilder_setSampleRate(int *b, int v) { b[0] = v; }
void AAudioStreamBuilder_setChannelCount(int *b, int v) { b[1] = v; }
void AAudioStreamBuilder_setFormat(int *b, int v) { b[2] = v; }
void AAudioStreamBuilder_setPerformanceMode(int *b, int v) { b[3] = v; }
void AAudioStreamBuilder_setUsage(int *b, int v) { b[4] = v; }
void AAudioStreamBuilder_setBufferCapacityInFrames(int *b, int v) { b[5] = v; }
int AAudioStreamBuilder_openStream(void *b, void **out) {
    (void)b;
    from_one_thread();
    if (refusals > 0) { refusals--; return ERROR_NO_SERVICE; }
    Stream *s = &streams[opened++ % STREAMS];
    *s = (Stream){ .state = OPEN, .size = CAPACITY };
    unplugged = 0, dead = 0;
    *out = s;
    return 0;
}
int AAudioStreamBuilder_delete(void *b) { (void)b; return 0; }
int AAudioStream_getSampleRate(void *s) { (void)s; return set[0]; }
int AAudioStream_getChannelCount(void *s) { (void)s; return set[1]; }
int AAudioStream_getFormat(void *s) { (void)s; return set[2]; }
int AAudioStream_setBufferSizeInFrames(void *s, int n) { return of(s)->size = n < CAPACITY ? n : CAPACITY; }
int AAudioStream_requestStart(void *p) {
    Stream *s = of(p);
    if (!s->written || s->state != OPEN) misuse++;
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    s->since = (int64_t)t.tv_sec * 1000000000 + t.tv_nsec;
    s->state = STARTED;
    return 0;
}
int AAudioStream_requestStop(void *s) { of(s)->state = STOPPED; return 0; }
int AAudioStream_close(void *s) { of(s)->state = CLOSED; closed++; return 0; }
int AAudioStream_getState(void *s) { of(s); return unplugged ? LOST : ((Stream *)s)->state; }
int AAudioStream_getXRunCount(void *s) { waiting(of(s)); return ((Stream *)s)->gaps; }
int AAudioStream_write(void *p, const float *samples, int n, int64_t timeout) {
    Stream *s = of(p);
    if (timeout || n <= 0) misuse++;
    for (int i = 0; i < 2 * n; i++) if (!(samples[i] >= -1.0f && samples[i] <= 1.0f)) misuse++;
    if (unplugged) return ERROR_LOST;
    int64_t room = s->size - waiting(s);
    if (room < n) n = room > 0 ? (int)room : 0;
    s->written += n, frames += n;
    if (n) s->gap = 0;
    return n;
}

/* For the tests. */
uint64_t fake_opened(uint64_t v) { (void)v; return (uint64_t)opened; }
uint64_t fake_closed(uint64_t v) { (void)v; return (uint64_t)closed; }
uint64_t fake_misuse(uint64_t v) { (void)v; return (uint64_t)misuse; }
uint64_t fake_frames(uint64_t v) { (void)v; return (uint64_t)frames; }
uint64_t fake_settings(uint64_t i) { return (uint64_t)set[i]; }
uint64_t fake_unplug(uint64_t v) { unplugged = 1; return v; }
uint64_t fake_die(uint64_t v) { dead = 1; return v; }
uint64_t fake_refuse(uint64_t v) { refusals = (int)v; return v; }
