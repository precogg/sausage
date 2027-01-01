/* A queue of fixed size. Android's thread puts events in and can wait for the game to be done with one; nothing is ever dropped. */
#include "android_host.h"
#include <errno.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

enum { ROOM = 64 };

typedef struct {
    pthread_mutex_t lock;
    pthread_cond_t changed;
    SausageAndroidEvent events[ROOM];
    uint64_t put, taken, done;
    uint32_t peak, ended;
} Queue;

static Queue *of(uint64_t q) { return (Queue *)(uintptr_t)q; }
size_t sausage_android_queue_bytes(void) { return sizeof(Queue); }

void sausage_android_queue_init(uint64_t queue) {
    Queue *q = of(queue);
    memset(q, 0, sizeof *q);
    pthread_mutex_init(&q->lock, NULL);
    /* The clock on the wall can be set. */
    pthread_condattr_t a;
    pthread_condattr_init(&a);
    pthread_condattr_setclock(&a, CLOCK_MONOTONIC);
    pthread_cond_init(&q->changed, &a);
    pthread_condattr_destroy(&a);
}

static struct timespec after(uint32_t ms) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    t.tv_sec += ms / 1000u;
    t.tv_nsec += (long)(ms % 1000u) * 1000000L;
    if (t.tv_nsec >= 1000000000L) { t.tv_nsec -= 1000000000L; t.tv_sec++; }
    return t;
}

/* 0 once the time is over. */
static int wait_for(Queue *q, uint32_t ms, const struct timespec *until) {
    if (ms == SAUSAGE_ANDROID_FOREVER) return pthread_cond_wait(&q->changed, &q->lock), 1;
    return pthread_cond_timedwait(&q->changed, &q->lock, until) != ETIMEDOUT;
}

uint32_t sausage_android_put(uint64_t queue, SausageAndroidEvent e, uint32_t wait_ms) {
    Queue *q = of(queue);
    struct timespec until = after(wait_ms == SAUSAGE_ANDROID_FOREVER ? 0 : wait_ms);
    pthread_mutex_lock(&q->lock);
    /* The game takes all there is before each frame, so this only waits for one that hangs. */
    while (q->put - q->taken == ROOM && !q->ended) pthread_cond_wait(&q->changed, &q->lock);
    if (q->ended) return pthread_mutex_unlock(&q->lock), 1u;
    e.seq = ++q->put;
    if (!e.at) e.at = sausage_android_now();
    q->events[(e.seq - 1) % ROOM] = e;
    uint32_t held = (uint32_t)(q->put - q->taken);
    if (held > q->peak) q->peak = held;
    pthread_cond_broadcast(&q->changed);
    while (wait_ms && q->done < e.seq && !q->ended) if (!wait_for(q, wait_ms, &until)) break;
    uint32_t over = q->done >= e.seq || q->ended;
    pthread_mutex_unlock(&q->lock);
    return over;
}

/* Waits for the first one, up to `wait_ms`, and gives as many as there are and fit. */
uint32_t sausage_android_take(uint64_t queue, SausageAndroidEvent *out, size_t room, uint32_t wait_ms) {
    Queue *q = of(queue);
    struct timespec until = after(wait_ms == SAUSAGE_ANDROID_FOREVER ? 0 : wait_ms);
    uint32_t n = 0;
    pthread_mutex_lock(&q->lock);
    while (wait_ms && q->put == q->taken) if (!wait_for(q, wait_ms, &until)) break;
    while (n < room && q->taken < q->put) out[n++] = q->events[q->taken++ % ROOM];
    if (n) pthread_cond_broadcast(&q->changed);
    pthread_mutex_unlock(&q->lock);
    return n;
}

/* The game is done with all events up to this one. */
void sausage_android_done(uint64_t queue, uint64_t seq) {
    Queue *q = of(queue);
    pthread_mutex_lock(&q->lock);
    if (seq > q->done) q->done = seq;
    pthread_cond_broadcast(&q->changed);
    pthread_mutex_unlock(&q->lock);
}

/* The game's thread is over, and nobody waits for it any more. */
void sausage_android_end(uint64_t queue) {
    Queue *q = of(queue);
    pthread_mutex_lock(&q->lock);
    q->ended = 1;
    pthread_cond_broadcast(&q->changed);
    pthread_mutex_unlock(&q->lock);
}

uint32_t sausage_android_queue_peak(uint64_t queue) {
    Queue *q = of(queue);
    pthread_mutex_lock(&q->lock);
    uint32_t n = q->peak;
    pthread_mutex_unlock(&q->lock);
    return n;
}

uint64_t sausage_android_now(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000000000u + (uint64_t)t.tv_nsec;
}

/* For tests, which play Android's part. */
uint64_t sausage_android_queue_new(void) {
    Queue *q = malloc(sizeof *q);
    if (q) sausage_android_queue_init((uint64_t)(uintptr_t)q);
    return (uint64_t)(uintptr_t)q;
}
void sausage_android_queue_free(uint64_t queue) {
    pthread_cond_destroy(&of(queue)->changed);
    pthread_mutex_destroy(&of(queue)->lock);
    free(of(queue));
}
uint32_t sausage_android_event_bytes(void) { return sizeof(SausageAndroidEvent); }
uint32_t sausage_android_put_now(uint64_t queue, const SausageAndroidEvent *e, size_t count) {
    uint32_t last = 1;
    for (size_t i = 0; i < count; i++) last = sausage_android_put(queue, e[i], 0);
    return last;
}
/* Puts an event from a thread of its own after that time, waits for it, and notes when it was done. */
typedef struct { uint64_t queue, done_at; SausageAndroidEvent e; uint32_t wait_ms, after_ms, over; pthread_t thread; } Waiter;
static void *waits(void *p) {
    Waiter *w = p;
    usleep(w->after_ms * 1000u);
    w->over = sausage_android_put(w->queue, w->e, w->wait_ms);
    w->done_at = sausage_android_now();
    return NULL;
}
uint64_t sausage_android_waiter(uint64_t queue, const SausageAndroidEvent *e, size_t count, uint32_t wait_ms, uint32_t after_ms) {
    Waiter *w = calloc(1, sizeof *w);
    if (!w || !count) return free(w), 0;
    w->queue = queue, w->e = e[0], w->wait_ms = wait_ms, w->after_ms = after_ms;
    if (pthread_create(&w->thread, NULL, waits, w)) return free(w), 0;
    return (uint64_t)(uintptr_t)w;
}
/* When it was let go of, and 0 when it gave up. */
uint64_t sausage_android_waiter_join(uint64_t waiter) {
    Waiter *w = (Waiter *)(uintptr_t)waiter;
    pthread_join(w->thread, NULL);
    uint64_t at = w->over ? w->done_at : 0;
    free(w);
    return at;
}
