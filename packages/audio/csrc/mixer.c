#define _USE_MATH_DEFINES /* M_PI and M_SQRT2 from the Windows <math.h>; must come before any include */
#include "streams.h"

#if !__has_include(<SDL3/SDL.h>)
#error "native dependencies are not built: run bun tools/build_deps.ts"
#endif
#include <SDL3/SDL.h>
#include <math.h>
#include <stdarg.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define BLOCK 256u           /* frames mixed at a time; orders are taken before each */
#define RAMP (SA_RATE / 200) /* 5 ms: the quickest a level changes, so that nothing clicks */
#define CUT (SA_RATE / 50)   /* 20 ms: how what must not have happened goes away */
#define ORDERS 4096u         /* a power of two */
#define CEILING 0.98f        /* the most the limiter lets out */
#define RECOVER 1.0416e-4f   /* per frame: the limiter is two thirds back after 0.2 s, and all the way after 1.4 s */
#define MAX_GAIN 4.0f
#define MAX_PITCH 8.0f
#define MAX_SECONDS 600.0f
#define MIN_CUTOFF 20.0f
#define MAX_CUTOFF 20000.0f
#define OPEN 19500.0f        /* from here on a bus is not filtered at all */
#define NEARLY_OPEN 18000.0f /* from here to OPEN the filter fades out, so that it comes and goes without a click */
#define TURN 16u             /* frames between two looks at a cutoff that moves */
#define ONE 0x100000000ull   /* a position is a frame in the upper 32 bits and a part of one in the lower */

// --- what the audio thread owns ---

typedef struct Ramp { float now, to, step; uint32_t left; } Ramp;

/* A lowpass of 12 dB an octave without a bump (a Butterworth state variable filter), which stays calm while it is turned. */
typedef struct Lowpass {
    Ramp pitch;        // the cutoff as log2 of its Hz, as an ear counts
    float to_hz;
    float a1, a2, a3;  // what the cutoff makes of a sample
    float wet;         // 0: not filtered
    float low[2], band[2];
} Lowpass;

#include "rack_internal.h"
#include "stream_internal.h"

typedef struct Voice {
    Sound *sound; // NULL when silent
    uint32_t gen, bus;
    bool loop, stopping;
    uint64_t pos, step, start_at, stop_at;
    uint32_t stop_fade;
    Ramp gain, left, right;
    Lowpass filter; // before the gains, so that its memory has no part in a fade
    bool fresh;     // the filter comes on, and takes up the next sample as if it had always been there
} Voice;

typedef enum OrderKind { BUS_PLAN, START, STOP, GAIN, PITCH, PLACE, CUTOFF, STREAM_GAIN, STREAM_CLOSE } OrderKind;

typedef struct Order {
    OrderKind kind;
    Plan *plan;
    uint32_t slot, gen, bus, frames;
    bool loop;
    float gain, left, right, cutoff;
    uint64_t pos, step, when, stop_at;
    uint32_t stop_fade;
    Sound *sound;
} Order;

// --- what the game's thread owns ---

typedef struct Slot {
    uint32_t id;  // what the game calls it; 0 once it may not be named again
    uint32_t gen; // tells this use of the slot from the ones before
    bool stopping;
    SaCue cue;
    uint64_t stop_at;
    uint32_t stop_fade;
    float left, right;
    uint32_t rate;   // of its sound, which may be unloaded before the voice is over
    uint64_t length; // in frames
} Slot;

typedef struct Complaint { char code[32], severity[12], field[48], message[160], expected[96], actual[96], fix[120]; } Complaint;

typedef struct Mixer {
    // The game's thread.
    Slot slots[SA_VOICES];
    Sound **sounds; // by id; NULL once unloaded, as no id is given twice
    uint32_t sound_count, sound_room, unloaded;
    uint64_t sound_bytes;
    Sound **old; // replaced or unloaded, and perhaps still heard
    uint32_t old_count;
    uint32_t last_id; // goes back with the game
    uint32_t most_id; // does not: no voice of this mixer had a higher one
    SaListener ears[SA_LISTENERS];
    uint32_t ear_count;
    SaStats counts;
    Complaint complaint;
    char printed[80];
    SDL_AudioStream *stream;
    char driver[32];

    // Both. `tail` moves on the game's thread, `head` on the audio thread.
    Order orders[ORDERS];
    _Alignas(64) atomic_uint tail;
    _Alignas(64) atomic_uint head;
    atomic_uint ended[SA_VOICES]; // the gen that is over
    atomic_ullong at[SA_VOICES];  // where each voice is
    _Atomic float bus_gain[SA_BUSES];
    _Atomic float bus_peak[SA_BUSES];
    atomic_ullong bus_lowpass[SA_BUSES]; // the cutoff's bits in the upper half, the frames to get there in the lower
    atomic_ullong frames;
    atomic_uint callbacks, worst_us, limited;
    atomic_bool mono; // the player's wish, so it is in no save

    // The audio thread.
    _Alignas(64) Voice voices[SA_VOICES];
    Voice tails[SA_VOICES]; // voices that gave way, for their last 5 ms
    Lowpass lowpass[SA_BUSES];
    Rack rack;
    Streams streams;
    atomic_uint late_events, underruns;
    float limit;
    float mixes[SA_BUSES][BLOCK * 2];
    float out[BLOCK * 2];
} Mixer;

static Mixer *mixer_of(uint64_t h) { return (Mixer *)(uintptr_t)h; }

static bool bus_enabled(Mixer *m, uint32_t b);
static bool stream_uses_bus(Mixer *m, uint32_t b);
static void activate(Mixer *m, Plan *plan);
static void stream_control(Mixer *m, const Order *order);
static void mix_streams(Mixer *m, uint64_t now, uint32_t frames);
static void sweep_streams(Mixer *m);
static void destroy_streams(Mixer *m);

uint64_t sausage_audio_mix_frame(uint64_t h) {
    return atomic_load_explicit(&mixer_of(h)->frames, memory_order_relaxed);
}

// --- mixing ---

static void ramp_to(Ramp *r, float to, uint32_t frames) {
    r->to = to;
    r->left = frames;
    r->step = (to - r->now) / (float)frames;
}

static void ramp_on(Ramp *r, uint32_t frames) {
    if (!r->left) return;
    r->left -= frames;
    r->now += r->step * (float)frames;
    if (!r->left) {
        r->now = r->to;
        r->step = 0;
    }
}

static uint64_t pack_lowpass(float hz, uint32_t frames) {
    uint32_t bits;
    memcpy(&bits, &hz, sizeof bits);
    return (uint64_t)bits << 32 | frames;
}

static float cutoff_of(uint64_t packed) {
    uint32_t bits = (uint32_t)(packed >> 32);
    float hz;
    memcpy(&hz, &bits, sizeof hz);
    return hz;
}

static void tune(Lowpass *f) {
    float hz = exp2f(f->pitch.now);
    f->wet = SDL_clamp((OPEN - hz) / (OPEN - NEARLY_OPEN), 0, 1);
    float g = tanf((float)M_PI * SDL_min(hz, OPEN) / (float)SA_RATE);
    f->a1 = 1 / (1 + g * (g + (float)M_SQRT2));
    f->a2 = g * f->a1;
    f->a3 = g * f->a2;
}

/* Filters a block in place. An open one costs nothing and changes nothing. */
static void lowpass(Lowpass *f, uint64_t want, float *mix, uint32_t frames) {
    float hz = cutoff_of(want);
    if (hz != f->to_hz) {
        // One that was open takes up what comes in as if it had always been there.
        if (!f->pitch.left && f->to_hz >= OPEN) for (int c = 0; c < 2; ++c) f->low[c] = mix[c], f->band[c] = 0;
        f->to_hz = hz;
        ramp_to(&f->pitch, log2f(hz), (uint32_t)want);
        if (!f->a1) tune(f);
    }
    if (!f->pitch.left && f->to_hz >= OPEN) return;
    for (uint32_t at = 0; at < frames;) {
        uint32_t n = SDL_min(frames - at, TURN);
        float wet = f->wet, wetter = 0;
        if (f->pitch.left) {
            n = SDL_min(n, f->pitch.left);
            ramp_on(&f->pitch, n);
            tune(f);
            wetter = (f->wet - wet) / (float)n;
        }
        for (uint32_t i = at; i < at + n; ++i) {
            wet += wetter;
            for (int c = 0; c < 2; ++c) {
                float x = mix[2 * i + c], v3 = x - f->low[c];
                float band = f->a1 * f->band[c] + f->a2 * v3, low = f->low[c] + f->a2 * f->band[c] + f->a3 * v3;
                f->band[c] = 2 * band - f->band[c];
                f->low[c] = 2 * low - f->low[c];
                mix[2 * i + c] = x + (low - x) * wet;
            }
        }
        at += n;
    }
    // Numbers too small to hear are slow to count with.
    for (int c = 0; c < 2; ++c) {
        if (fabsf(f->low[c]) < 1e-15f) f->low[c] = 0;
        if (fabsf(f->band[c]) < 1e-15f) f->band[c] = 0;
    }
}

static inline float sample(const Sound *s, int64_t frame, uint32_t channel, bool is_float) {
    size_t i = (size_t)frame * s->channels + channel;
    return is_float ? ((const float *)s->data)[i] : (float)((const int16_t *)s->data)[i] * (1.0f / 32768.0f);
}

static float sample_near(const Sound *s, int64_t frame, uint32_t channel, bool loop) {
    int64_t n = (int64_t)s->frames;
    if (loop) frame = (frame % n + n) % n;
    else if (frame < 0 || frame >= n) return 0;
    return sample(s, frame, channel, s->is_float);
}

/* Four points and a cubic through them (Catmull-Rom). At a whole frame it is that frame, unchanged. */
static inline float cubic(float a, float b, float c, float d, float t) {
    return b + 0.5f * t * (c - a + t * (2 * a - 5 * b + 4 * c - d + t * (3 * (b - c) + d - a)));
}

static inline __attribute__((always_inline)) void run(Voice *v, float *out, uint32_t n, bool is_float, uint32_t channels, bool filtered, float wet, float wetter) {
    const Sound *s = v->sound;
    const uint64_t end = s->frames << 32;
    float gl = v->gain.now, gs = v->gain.step, l = v->left.now, ls = v->left.step, r = v->right.now, rs = v->right.step;
    uint64_t pos = v->pos;
    Lowpass *lp = &v->filter;
    for (uint32_t i = 0; i < n; ++i) {
        int64_t f = (int64_t)(pos >> 32);
        float t = (float)(uint32_t)pos * (1.0f / 4294967296.0f), x[2];
        for (uint32_t c = 0; c < channels; ++c) {
            if (f >= 1 && f + 2 < (int64_t)s->frames) {
                x[c] = cubic(sample(s, f - 1, c, is_float), sample(s, f, c, is_float), sample(s, f + 1, c, is_float), sample(s, f + 2, c, is_float), t);
            } else {
                x[c] = cubic(sample_near(s, f - 1, c, v->loop), sample_near(s, f, c, v->loop), sample_near(s, f + 1, c, v->loop), sample_near(s, f + 2, c, v->loop), t);
            }
        }
        if (filtered) {
            wet += wetter;
            for (uint32_t c = 0; c < channels; ++c) {
                if (v->fresh) lp->low[c] = x[c], lp->band[c] = 0;
                float v3 = x[c] - lp->low[c];
                float band = lp->a1 * lp->band[c] + lp->a2 * v3, low = lp->low[c] + lp->a2 * lp->band[c] + lp->a3 * v3;
                lp->band[c] = 2 * band - lp->band[c];
                lp->low[c] = 2 * low - lp->low[c];
                x[c] += (low - x[c]) * wet;
            }
            v->fresh = false;
        }
        out[2 * i] += x[0] * gl * l;
        out[2 * i + 1] += x[channels - 1] * gl * r;
        gl += gs;
        l += ls;
        r += rs;
        pos += v->step;
        if (pos >= end) {
            if (!v->loop) {
                v->sound = NULL;
                break;
            }
            pos %= end;
        }
    }
    v->pos = pos;
}

/* Adds the voice to `out`; its `sound` is NULL once it is over. */
static void add_voice(Voice *v, float *out, uint32_t frames) {
    while (frames && v->sound) {
        uint32_t n = frames;
        if (v->gain.left) n = SDL_min(n, v->gain.left);
        if (v->left.left) n = SDL_min(n, v->left.left);
        if (v->right.left) n = SDL_min(n, v->right.left);
        Lowpass *f = &v->filter;
        const bool filtered = f->pitch.left || f->to_hz < OPEN;
        float wet = f->wet, wetter = 0;
        if (f->pitch.left) {
            n = SDL_min(n, SDL_min(TURN, f->pitch.left));
            ramp_on(&f->pitch, n);
            tune(f);
            wetter = (f->wet - wet) / (float)n;
        }
#define RUN(is_float, channels) (filtered ? run(v, out, n, is_float, channels, true, wet, wetter) : run(v, out, n, is_float, channels, false, 0, 0))
        if (v->sound->is_float) {
            if (v->sound->channels == 2) RUN(true, 2);
            else RUN(true, 1);
        } else if (v->sound->channels == 2) RUN(false, 2);
        else RUN(false, 1);
#undef RUN
        for (int c = 0; c < 2; ++c) {
            if (fabsf(f->low[c]) < 1e-15f) f->low[c] = 0;
            if (fabsf(f->band[c]) < 1e-15f) f->band[c] = 0;
        }
        ramp_on(&v->gain, n);
        ramp_on(&v->left, n);
        ramp_on(&v->right, n);
        if (v->stopping && !v->gain.left) v->sound = NULL;
        out += 2 * n;
        frames -= n;
    }
}

/* The last thing done with a sound: the game's thread may free it from here on. */
static void let_go(Sound *s) { atomic_fetch_sub_explicit(&s->users, 1, memory_order_release); }

/* `add_voice` for a voice that sounds. */
static void add_and_let_go(Voice *v, float *out, uint32_t frames) {
    Sound *s = v->sound;
    add_voice(v, out, frames);
    if (!v->sound) let_go(s);
}

// One start and one stop per reserved slot. Intersect the scheduled
// interval with this block before touching the source or its gain ramps.
static void mix_voice(Voice *v, float *out, uint64_t now, uint32_t frames) {
    if (v->start_at > now) {
        uint64_t skip = v->start_at - now;
        if (v->stop_at && v->stop_at < v->start_at && (v->stop_at <= now || v->stop_at - now < frames)) {
            let_go(v->sound);
            v->sound = NULL;
            return;
        }
        if (skip >= frames) return;
        now += skip;
        frames -= (uint32_t)skip;
        out += 2 * skip;
    }
    v->start_at = 0;
    if (v->stop_at && (v->stop_at <= now || v->stop_at - now < frames)) {
        uint32_t before = v->stop_at > now ? (uint32_t)(v->stop_at - now) : 0;
        if (before) add_and_let_go(v, out, before);
        if (!v->sound) return;
        out += 2 * before;
        frames -= before;
        v->stop_at = 0;
        v->stopping = true;
        ramp_to(&v->gain, 0, v->stop_fade);
    }
    add_and_let_go(v, out, frames);
}

/* The cutoff of one voice, at once when `frames` is 0. */
static void turn_voice(Voice *v, float hz, uint32_t frames) {
    Lowpass *f = &v->filter;
    if (!frames) v->fresh = false;
    else if (!f->pitch.left && f->to_hz >= OPEN) v->fresh = true;
    f->to_hz = hz;
    if (frames) ramp_to(&f->pitch, log2f(hz), frames);
    else f->pitch = (Ramp){ .now = log2f(hz), .to = log2f(hz) };
    if (!frames || !f->a1) tune(f);
}

static void obey(Mixer *m, const Order *o) {
    if (o->when && o->when < atomic_load_explicit(&m->frames, memory_order_relaxed))
        atomic_fetch_add_explicit(&m->late_events, 1, memory_order_relaxed);
    if (o->kind == STREAM_GAIN || o->kind == STREAM_CLOSE) {
        stream_control(m, o);
        return;
    }
    if (o->kind == BUS_PLAN) {
        activate(m, o->plan);
        return;
    }
    Voice *v = &m->voices[o->slot];
    if (o->kind == START) {
        if (v->sound && v->start_at) {
            let_go(v->sound);
            v->sound = NULL;
        }
        if (v->sound) {
            int i = 0;
            for (; i < SA_VOICES; ++i) {
                if (m->tails[i].sound) continue;
                m->tails[i] = *v;
                m->tails[i].stopping = true;
                ramp_to(&m->tails[i].gain, 0, RAMP);
                break;
            }
            if (i == SA_VOICES) let_go(v->sound);
        }
        *v = (Voice){ .sound = o->sound, .gen = o->gen, .bus = o->bus, .loop = o->loop, .pos = o->pos, .step = o->step, .start_at = o->when, .stop_at = o->stop_at, .stop_fade = o->stop_fade };
        turn_voice(v, o->cutoff, 0);
        v->left.now = v->left.to = o->left;
        v->right.now = v->right.to = o->right;
        v->gain.now = v->gain.to = o->gain;
        if (o->frames) {
            v->gain.now = 0;
            ramp_to(&v->gain, o->gain, o->frames);
        }
        return;
    }
    if (!v->sound || v->gen != o->gen) return;
    switch (o->kind) {
        case STOP:
            if (o->when > atomic_load_explicit(&m->frames, memory_order_relaxed)) {
                v->stop_at = o->when;
                v->stop_fade = o->frames;
                break;
            }
            if (v->start_at > atomic_load_explicit(&m->frames, memory_order_relaxed)) {
                let_go(v->sound);
                v->sound = NULL;
                atomic_store_explicit(&m->ended[o->slot], v->gen, memory_order_release);
                break;
            }
            v->stop_at = 0;
            v->stopping = true;
            ramp_to(&v->gain, 0, o->frames);
            break;
        case GAIN:
            if (!v->stopping) ramp_to(&v->gain, o->gain, o->frames);
            break;
        case PITCH: v->step = o->step; break;
        case CUTOFF: turn_voice(v, o->cutoff, v->start_at ? 0 : o->frames); break;
        case PLACE:
            ramp_to(&v->left, o->left, RAMP);
            ramp_to(&v->right, o->right, RAMP);
            break;
        case BUS_PLAN: case STREAM_CLOSE: case STREAM_GAIN: case START: break;
    }
}

static void raise_to(_Atomic float *peak, float value) {
    float was = atomic_load_explicit(peak, memory_order_relaxed);
    while (value > was && !atomic_compare_exchange_weak_explicit(peak, &was, value, memory_order_relaxed, memory_order_relaxed)) {}
}

#include "dsp.inc"

static void obey_orders(Mixer *m) {
    uint32_t head = atomic_load_explicit(&m->head, memory_order_relaxed), tail = atomic_load_explicit(&m->tail, memory_order_acquire);
    for (; head != tail; ++head) obey(m, &m->orders[head % ORDERS]);
    atomic_store_explicit(&m->head, head, memory_order_release);

}

/* `frames` is at most BLOCK. No locks, no memory from the system, no files. */
static void mix_block(Mixer *m, float *out, uint32_t frames) {
    obey_orders(m);
    uint64_t now = atomic_load_explicit(&m->frames, memory_order_relaxed);
    memset(m->mixes, 0, sizeof m->mixes);
    for (int i = 0; i < SA_VOICES; ++i) {
        Voice *v = &m->voices[i];
        if (v->sound) {
            mix_voice(v, m->mixes[v->bus], now, frames);
            atomic_store_explicit(&m->at[i], v->pos, memory_order_relaxed);
            if (!v->sound) atomic_store_explicit(&m->ended[i], v->gen, memory_order_release);
        }
        if (m->tails[i].sound) add_and_let_go(&m->tails[i], m->mixes[m->tails[i].bus], frames);
    }

    mix_streams(m, now, frames);
    run_rack(m, out, frames);

    // Before the limiter, which then sees what is heard.
    if (atomic_load_explicit(&m->mono, memory_order_relaxed)) {
        for (uint32_t i = 0; i < frames; ++i) {
            float mid = 0.5f * (out[2 * i] + out[2 * i + 1]);
            out[2 * i] = mid;
            out[2 * i + 1] = mid;
        }
    }

    // A peak over the ceiling turns the whole mix down at once, and it comes back slowly.
    uint32_t limited = 0;
    for (uint32_t i = 0; i < frames; ++i) {
        float peak = SDL_max(fabsf(out[2 * i]), fabsf(out[2 * i + 1]));
        if (peak * m->limit > CEILING) m->limit = CEILING / peak;
        if (m->limit < 1) {
            limited += 1;
            out[2 * i] = SDL_clamp(out[2 * i] * m->limit, -CEILING, CEILING);
            out[2 * i + 1] = SDL_clamp(out[2 * i + 1] * m->limit, -CEILING, CEILING);
            m->limit += (1 - m->limit) * RECOVER;
            if (m->limit > 0.999f) m->limit = 1;
        }
    }
    if (m->stream) {
        for (uint32_t i = 0; i < frames && m->rack.transition.left; ++i) {
            float fade = tick(&m->rack.transition);
            for (int c = 0; c < 2; ++c) out[2 * i + c] = lerp(m->rack.before[c], out[2 * i + c], fade);
        }
        memcpy(m->rack.last, out + 2 * (frames - 1), sizeof m->rack.last);
    }
    if (limited) atomic_fetch_add_explicit(&m->limited, limited, memory_order_relaxed);
    atomic_fetch_add_explicit(&m->frames, frames, memory_order_relaxed);
}

static void SDLCALL feed(void *userdata, SDL_AudioStream *stream, int more, int total) {
    (void)total;
    Mixer *m = userdata;
    uint64_t start = SDL_GetTicksNS();
    for (; more > 0; more -= (int)sizeof m->out) {
        mix_block(m, m->out, BLOCK);
        SDL_PutAudioStreamData(stream, m->out, sizeof m->out);
    }
    uint32_t us = (uint32_t)((SDL_GetTicksNS() - start) / 1000);
    if (us > atomic_load_explicit(&m->worst_us, memory_order_relaxed)) atomic_store_explicit(&m->worst_us, us, memory_order_relaxed);
    atomic_fetch_add_explicit(&m->callbacks, 1, memory_order_relaxed);
}

// --- complaints ---

/* Keeps the first one until it is asked for. A fault that comes back every frame is printed once. */
static void complain(Mixer *m, bool is_error, const char *code, const char *field, const char *message, const char *expected, const char *fix, const char *actual, ...) {
    Complaint c = { 0 };
    SDL_strlcpy(c.code, code, sizeof c.code);
    SDL_strlcpy(c.severity, is_error ? "error" : "warning", sizeof c.severity);
    SDL_strlcpy(c.field, field, sizeof c.field);
    SDL_strlcpy(c.message, message, sizeof c.message);
    SDL_strlcpy(c.expected, expected, sizeof c.expected);
    SDL_strlcpy(c.fix, fix, sizeof c.fix);
    va_list args;
    va_start(args, actual);
    vsnprintf(c.actual, sizeof c.actual, actual, args);
    va_end(args);
    for (char *p = c.actual; *p; ++p) if (*p == '\n') *p = ' ';
    if (!m->complaint.code[0]) m->complaint = c;
    char key[sizeof m->printed];
    snprintf(key, sizeof key, "%s %s", c.code, c.field);
    if (strcmp(key, m->printed) != 0) {
        memcpy(m->printed, key, sizeof key);
        fprintf(stderr, "sausage: %s: %s%s%s (%s)\n", c.code, c.field, c.field[0] ? ": " : "", c.message, c.actual);
    }
}

/* The first complaint since the last call, as lines: code, severity, field, message, expected, actual, fix. */
uint64_t sausage_audio_complaint(uint64_t h, uint8_t *out, size_t out_len) {
    Mixer *m = mixer_of(h);
    Complaint *c = &m->complaint;
    if (!c->code[0]) return 0;
    char text[sizeof(Complaint) + 8];
    int n = snprintf(text, sizeof text, "%s\n%s\n%s\n%s\n%s\n%s\n%s", c->code, c->severity, c->field, c->message, c->expected, c->actual, c->fix);
    size_t len = SDL_min((size_t)n, out_len);
    memcpy(out, text, len);
    c->code[0] = '\0';
    return len;
}

/* False for NaN and infinity. */
static bool finite_all(Mixer *m, const float *values, const char *const *names, int count) {
    for (int i = 0; i < count; ++i) {
        if (isfinite(values[i])) continue;
        m->counts.refused += 1;
        complain(m, true, "audio.not_finite", names[i], "a sound was asked for with a value that is not a number", "a finite number", "check the value before it reaches Audio", "%f", (double)values[i]);
        return false;
    }
    return true;
}

static float within(Mixer *m, const char *field, float x, float low, float high) {
    if (x >= low && x <= high) return x;
    float used = SDL_clamp(x, low, high);
    char range[64];
    snprintf(range, sizeof range, "%g to %g", (double)low, (double)high);
    complain(m, false, "audio.clamped", field, "the value is out of range; the nearest that fits is used", range, "keep the value in range", "%g", (double)x);
    return used;
}

/* What a voice's cutoff means, in one form: 0 is not filtered. */
static float voice_cutoff(Mixer *m, float hz) { return hz <= 0 || hz >= OPEN ? 0 : within(m, "lowpass_hz", hz, MIN_CUTOFF, OPEN); }
static float open_or(float hz) { return hz > 0 ? hz : MAX_CUTOFF; }

// --- orders ---

/* How many of the ring's places are free. */
static uint32_t free_orders(Mixer *m) {
    return ORDERS - (atomic_load_explicit(&m->tail, memory_order_relaxed) - atomic_load_explicit(&m->head, memory_order_acquire));
}

/* Leaves room for one stop per voice, so that a stop is never lost. */
static bool give(Mixer *m, Order o) {
    if (free_orders(m) <= ((o.kind == STOP || o.kind == STREAM_CLOSE) && !o.when ? 0 : SA_VOICES + SA_STREAMS)) {
        m->counts.stalled += 1;
        complain(m, true, "audio.stalled", "", "nothing takes the mixer's orders, so this one was dropped", "a device that plays, or calls to render", "render an offline mixer as the game goes on; else look at the sound device", "%u orders waiting", ORDERS - free_orders(m));
        return false;
    }
    uint32_t tail = atomic_load_explicit(&m->tail, memory_order_relaxed);
    if (o.kind == START) atomic_fetch_add_explicit(&o.sound->users, 1, memory_order_relaxed);
    m->orders[tail % ORDERS] = o;
    atomic_store_explicit(&m->tail, tail + 1, memory_order_release);
    return true;
}

static bool sounds_on(Mixer *m, int slot) {
    uint32_t gen = m->slots[slot].gen;
    return gen && atomic_load_explicit(&m->ended[slot], memory_order_acquire) != gen;
}

#include "rack.inc"

static int find(Mixer *m, uint32_t id) {
    for (int i = 0; i < SA_VOICES; ++i) if (m->slots[i].id == id && sounds_on(m, i)) return i;
    return -1;
}

static uint32_t frames_of(float seconds) { return (uint32_t)SDL_max(seconds * (float)SA_RATE, (float)RAMP); }

static uint64_t step_of(uint32_t rate, float pitch) { return (uint64_t)((double)pitch * rate / SA_RATE * (double)ONE); }

static void stop_slot(Mixer *m, int i, uint32_t frames) {
    if (m->slots[i].stopping && free_orders(m) <= SA_VOICES + SA_STREAMS) return;
    if (give(m, (Order){ .kind = STOP, .slot = (uint32_t)i, .gen = m->slots[i].gen, .frames = frames })) m->slots[i].stopping = true;
}

/* What each ear gets of a cue: from its `pan`, or from where it is to the nearest listener. */
static void place(const Mixer *m, const SaCue *c, float *left, float *right) {
    float pan = c->pan, loud = 1;
    if (c->far_off > 0 && m->ear_count) {
        float best = INFINITY, side = 0;
        for (uint32_t i = 0; i < m->ear_count; ++i) {
            const SaListener *e = &m->ears[i];
            float dx = c->x - e->x, dy = c->y - e->y, dz = c->z - e->z, d = sqrtf(dx * dx + dy * dy + dz * dz);
            if (!(d < best)) continue;
            best = d;
            side = dx * e->right_x + dy * e->right_y + dz * e->right_z;
        }
        pan = 0;
        if (!(best < c->far_off)) loud = 0;
        else {
            if (best > c->near_by) {
                float t = 1 - (best - c->near_by) / (c->far_off - c->near_by);
                loud = t * t;
            }
            // Straight to one side, the other ear still hears a fifth. Panes share the speakers, so they pan half as far.
            float reach = SDL_max(best, c->near_by);
            if (reach > 0) pan = SDL_clamp(side / reach, -1, 1) * (m->ear_count > 1 ? 0.4f : 0.8f);
        }
    }
    *left = loud * SDL_min(1, 1 - pan);
    *right = loud * SDL_min(1, 1 + pan);
}

static void place_slot(Mixer *m, int i) {
    Slot *s = &m->slots[i];
    float l, r;
    place(m, &s->cue, &l, &r);
    if (l == s->left && r == s->right) return;
    if (!give(m, (Order){ .kind = PLACE, .slot = (uint32_t)i, .gen = s->gen, .left = l, .right = r })) return;
    s->left = l;
    s->right = r;
}

/* Negative when `a` matters less than `b`: first the lower priority, then what does not loop, then the quieter. */
static int compare(const SaCue *a, float loud_a, const SaCue *b, float loud_b) {
    if (a->priority != b->priority) return a->priority < b->priority ? -1 : 1;
    if (!a->looping != !b->looping) return a->looping ? 1 : -1;
    return (loud_a > loud_b) - (loud_a < loud_b);
}

/* A free slot, or that of the voice that matters least; -1 when that is the new one. */
static int choose_slot(Mixer *m, const SaCue *c, float loud) {
    int least = -1;
    for (int i = 0; i < SA_VOICES; ++i) {
        if (!sounds_on(m, i)) return i;
        if (m->slots[i].cue.start_frame > atomic_load_explicit(&m->frames, memory_order_relaxed)) continue;
        if (least < 0) {
            least = i;
            continue;
        }
        const Slot *a = &m->slots[i], *b = &m->slots[least];
        int order = (int)b->stopping - (int)a->stopping;
        if (!order) order = compare(&a->cue, a->cue.gain * SDL_max(a->left, a->right), &b->cue, b->cue.gain * SDL_max(b->left, b->right));
        if (order < 0 || (order == 0 && a->id < b->id)) least = i;
    }
    if (least < 0) return -1;
    if (c->start_frame > atomic_load_explicit(&m->frames, memory_order_relaxed) && m->slots[least].id) return -1;
    const Slot *b = &m->slots[least];
    if (!b->stopping && compare(c, loud, &b->cue, b->cue.gain * SDL_max(b->left, b->right)) < 0) return -1;
    return least;
}

static uint32_t next_gen(const Slot *s) { return s->gen + 1 ? s->gen + 1 : 1; }

/* Starts a cue that was checked, under that id. */
static bool begin(Mixer *m, uint32_t id, const SaCue *c, float fade_in) {
    float l, r;
    place(m, c, &l, &r);
    int i = choose_slot(m, c, c->gain * SDL_max(l, r));
    if (i < 0) {
        m->counts.dropped += 1;
        if (c->start_frame) complain(m, true, "audio.schedule_full", "start_frame", "no free slot for the pending voice", "at most 64 simultaneous or pending voices", "stop a voice or schedule fewer starts", "%u reserved", SA_VOICES);
        return false;
    }
    Slot *s = &m->slots[i];
    Sound *sound = m->sounds[c->sound - 1];
    bool steals = sounds_on(m, i);
    uint32_t gen = next_gen(s);
    Order o = { .kind = START, .slot = (uint32_t)i, .gen = gen, .bus = c->bus, .loop = c->looping != 0, .gain = c->gain, .left = l, .right = r, .cutoff = open_or(c->lowpass_hz),
                .when = c->start_frame, .frames = fade_in > 0 ? frames_of(fade_in) : 0, .step = step_of(sound->rate, c->pitch), .sound = sound };
    if (!give(m, o)) return false;
    if (steals) m->counts.stolen += 1;
    atomic_store_explicit(&m->at[i], 0, memory_order_relaxed);
    *s = (Slot){ .id = id, .gen = gen, .cue = *c, .left = l, .right = r, .rate = sound->rate, .length = sound->frames };
    return true;
}

// --- the game's calls ---

static bool open_device(Mixer *m) {
    if (!SDL_InitSubSystem(SDL_INIT_AUDIO)) return false;
    SDL_AudioSpec spec = { .format = SDL_AUDIO_F32, .channels = 2, .freq = (int)SA_RATE };
    m->stream = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, feed, m);
    if (m->stream && SDL_ResumeAudioStreamDevice(m->stream)) {
        SDL_strlcpy(m->driver, SDL_GetCurrentAudioDriver(), sizeof m->driver);
        return true;
    }
    if (m->stream) SDL_DestroyAudioStream(m->stream);
    m->stream = NULL;
    SDL_QuitSubSystem(SDL_INIT_AUDIO);
    return false;
}

/* 0 only without memory. Without a sound device it plays to one that SDL makes up, so that all else goes on as usual. */
uint64_t sausage_audio_open(uint32_t speakers) {
    Mixer *m = SDL_aligned_alloc(64, sizeof(Mixer));
    if (!m) return 0;
    memset(m, 0, sizeof *m);
    m->limit = 1;
    for (int b = 0; b < SA_BUSES; ++b) {
        atomic_store(&m->bus_gain[b], 1);
        m->lowpass[b].to_hz = MAX_CUTOFF;
        m->lowpass[b].pitch.now = m->lowpass[b].pitch.to = log2f(MAX_CUTOFF);
        atomic_store(&m->bus_lowpass[b], pack_lowpass(MAX_CUTOFF, RAMP));
    }
    if (!open_rack(m)) {
        SDL_aligned_free(m);
        return 0;
    }
    SDL_strlcpy(m->driver, "offline", sizeof m->driver);
    if (speakers && !open_device(m)) {
        char reason[96];
        SDL_strlcpy(reason, SDL_GetError(), sizeof reason);
        SDL_SetHintWithPriority(SDL_HINT_AUDIO_DRIVER, "dummy", SDL_HINT_OVERRIDE);
        SDL_strlcpy(m->driver, "none", sizeof m->driver);
        bool made_up = open_device(m);
        SDL_ResetHint(SDL_HINT_AUDIO_DRIVER);
        complain(m, false, "audio.no_device", "", made_up ? "there is no sound device, so nothing is heard" : "there is no sound device, and none could be made up", "a sound device", "connect one and start again, or go on without sound", "%s", reason);
        SDL_strlcpy(m->driver, "none", sizeof m->driver);
    }
    return (uint64_t)(uintptr_t)m;
}

void sausage_audio_close(uint64_t h) {
    Mixer *m = mixer_of(h);
    if (m->stream) {
        SDL_DestroyAudioStream(m->stream); // waits for the callback
        SDL_QuitSubSystem(SDL_INIT_AUDIO);
    }
    destroy_streams(m);
    for (uint32_t i = 0; i < m->sound_count; ++i) {
        if (!m->sounds[i]) continue;
        free(m->sounds[i]->data);
        free(m->sounds[i]);
    }
    free(m->sounds);
    for (uint32_t i = 0; i < m->old_count; ++i) {
        free(m->old[i]->data);
        free(m->old[i]);
    }
    free(m->old);
    sweep_rack(m, true);
    SDL_aligned_free(m);
}

uint64_t sausage_audio_driver(uint64_t h, uint8_t *out, size_t out_len) {
    size_t n = SDL_min(strlen(mixer_of(h)->driver), out_len);
    memcpy(out, mixer_of(h)->driver, n);
    return n;
}

static uint64_t bytes_of(const Sound *s) { return s->frames * s->channels * (s->is_float ? 4 : 2); }

/* Frees what was replaced or unloaded and is no longer heard. */
static void sweep(Mixer *m) {
    sweep_rack(m, false);
    sweep_streams(m);
    uint32_t left = 0;
    for (uint32_t i = 0; i < m->old_count; ++i) {
        Sound *s = m->old[i];
        if (atomic_load_explicit(&s->users, memory_order_acquire)) {
            m->old[left++] = s;
            continue;
        }
        m->sound_bytes -= bytes_of(s);
        free(s->data);
        free(s);
    }
    m->old_count = left;
}

/* The sound with that id, or NULL when there is none or it was unloaded. */
static const Sound *loaded(const Mixer *m, uint32_t id) { return id && id <= m->sound_count ? m->sounds[id - 1] : NULL; }

/* What a file is known by. */
typedef struct Content { uint64_t hash, bytes, print; } Content;
static Content content_of(const void *file, size_t bytes, uint64_t hash) { return (Content){ hash, bytes, sa_print(file, bytes) }; }

/* The sound with that content, or 0. */
static uint32_t known(const Mixer *m, Content c) {
    for (uint32_t i = 0; i < m->sound_count; ++i) {
        const Sound *s = m->sounds[i];
        if (s && s->hash == c.hash && s->source_bytes == c.bytes && s->print == c.print) return i + 1;
    }
    return 0;
}

static uint32_t keep(Mixer *m, bool ok, Sound s, const SoundFault *why, Content c) {
    if (ok && m->sound_count == m->sound_room) {
        uint32_t room = m->sound_room ? m->sound_room * 2 : 64;
        Sound **more = realloc(m->sounds, room * sizeof *more);
        if (more) {
            m->sounds = more;
            m->sound_room = room;
        }
    }
    Sound *kept = ok && m->sound_count < m->sound_room ? malloc(sizeof *kept) : NULL;
    if (!kept) {
        if (ok) free(s.data);
        m->counts.refused += 1;
        if (ok) complain(m, true, "sound.no_memory", "", "there is no memory left for the sound", "", "load fewer or shorter sounds", "%u loaded", m->sound_count - m->unloaded);
        else complain(m, true, why->code, "", why->message, why->expected, why->fix, "%s", why->actual);
        return 0;
    }
    s.hash = c.hash;
    s.source_bytes = c.bytes;
    s.print = c.print;
    *kept = s;
    m->sounds[m->sound_count++] = kept;
    m->sound_bytes += bytes_of(kept);
    return m->sound_count;
}

uint32_t sausage_audio_load(uint64_t h, const uint8_t *file, size_t len, uint64_t hash) {
    Mixer *m = mixer_of(h);
    sweep(m);
    const Content c = content_of(file, len, hash);
    uint32_t id = known(m, c);
    if (id) return id;
    Sound s = { 0 };
    SoundFault why = { 0 };
    bool ok = false;
    if (!sa_take_prepared(hash, len, c.print, &ok, &s, &why)) {
        m->counts.decoded += 1;
        ok = sa_decode(file, len, &s, &why);
    }
    return keep(m, ok, s, &why, c);
}

uint32_t sausage_audio_load_samples(uint64_t h, const float *samples, size_t count, uint32_t channels, uint32_t rate, uint64_t hash) {
    Mixer *m = mixer_of(h);
    sweep(m);
    const Content c = content_of(samples, count * sizeof(float), hash);
    uint32_t id = known(m, c);
    if (id) return id;
    Sound s = { 0 };
    SoundFault why = { 0 };
    bool ok = sa_take_samples(samples, count, channels, rate, &s, &why);
    return keep(m, ok, s, &why, c);
}

/*
 * The id now means the sound in that file. What plays it goes on in the new one from where it is, or ends if that is too
 * short. False when the file is refused, and then nothing changes.
 */
uint32_t sausage_audio_replace(uint64_t h, uint32_t id, const uint8_t *file, size_t len, uint64_t hash) {
    Mixer *m = mixer_of(h);
    sweep(m);
    if (!loaded(m, id)) {
        m->counts.refused += 1;
        complain(m, true, "audio.unknown_sound", "sound", "there is no such sound to replace", "an id from load_sound", "load the sound first", "%u of %u", id, m->sound_count);
        return 0;
    }
    Sound **old = realloc(m->old, (m->old_count + 1) * sizeof *old);
    if (old) m->old = old;
    // It joins the others at the end, and then takes the old one's place.
    uint32_t count = m->sound_count;
    Sound s = { 0 };
    SoundFault why = { 0 };
    bool ok = old && sa_decode(file, len, &s, &why);
    if (!old) why = (SoundFault){ .code = "sound.no_memory", .message = "there is no memory left for the sound", .expected = "", .fix = "load fewer or shorter sounds" };
    if (!keep(m, ok, s, &why, content_of(file, len, hash))) return 0;
    Sound *new = m->sounds[count], *was = m->sounds[id - 1];
    m->sound_count = count;
    m->sounds[id - 1] = new;
    m->old[m->old_count++] = was;

    for (int i = 0; i < SA_VOICES; ++i) {
        Slot *v = &m->slots[i];
        uint64_t now = sausage_audio_mix_frame(h);
        if (v->cue.sound != id || v->stopping || (v->stop_at && v->stop_at < now) || !sounds_on(m, i)) continue;
        double at = (double)atomic_load_explicit(&m->at[i], memory_order_relaxed) / (double)ONE;
        uint64_t frame = (uint64_t)(at / was->rate * new->rate);
        if (frame >= new->frames && !v->cue.looping) {
            stop_slot(m, i, RAMP);
            continue;
        }
        frame %= new->frames;
        uint32_t gen = next_gen(v);
        Order o = { .kind = START, .slot = (uint32_t)i, .gen = gen, .bus = v->cue.bus, .loop = v->cue.looping != 0, .gain = v->cue.gain, .left = v->left, .right = v->right, .cutoff = open_or(v->cue.lowpass_hz),
                    .when = v->cue.start_frame > now ? v->cue.start_frame : 0, .stop_at = v->stop_at, .stop_fade = v->stop_fade,
                    .frames = RAMP, .pos = frame << 32, .step = step_of(new->rate, v->cue.pitch), .sound = new };
        if (!give(m, o)) continue;
        atomic_store_explicit(&m->at[i], o.pos, memory_order_relaxed);
        v->gen = gen;
        v->rate = new->rate;
        v->length = new->frames;
    }
    sweep(m);
    return 1;
}

/*
 * The id means nothing from now on, and is not given again. What plays the sound plays on, a loop until it is stopped, and
 * then its memory is freed. Again, or for 0, it does nothing.
 */
void sausage_audio_unload(uint64_t h, uint32_t id) {
    Mixer *m = mixer_of(h);
    sweep(m);
    if (!id) return;
    if (id > m->sound_count) {
        m->counts.refused += 1;
        complain(m, true, "audio.unknown_sound", "sound", "there is no such sound to unload", "an id from load_sound or load_samples", "unload what was loaded, once", "%u of %u", id, m->sound_count);
        return;
    }
    if (!m->sounds[id - 1]) return;
    Sound **old = realloc(m->old, (m->old_count + 1) * sizeof *old);
    if (!old) {
        complain(m, true, "sound.no_memory", "sound", "there is no memory left to unload the sound, so it stays", "", "load fewer or shorter sounds", "%u loaded", m->sound_count - m->unloaded);
        return;
    }
    m->old = old;
    m->old[m->old_count++] = m->sounds[id - 1];
    m->sounds[id - 1] = NULL;
    m->unloaded += 1;
    sweep(m);
}

float sausage_audio_seconds(uint64_t h, uint32_t sound) {
    const Sound *s = loaded(mixer_of(h), sound);
    return s ? (float)((double)s->frames / s->rate) : 0;
}

static const char *const CUE_FIELDS[] = { "gain", "pitch", "pan", "fade_in", "x", "y", "z", "near", "far", "lowpass_hz" };

/* False when the cue must not play. What is merely out of range is brought into it. */
static bool check_cue(Mixer *m, SaCue *c) {
    if (!loaded(m, c->sound)) {
        m->counts.refused += 1;
        complain(m, true, "audio.unknown_sound", "sound", c->sound && c->sound <= m->sound_count ? "a cue names a sound that was unloaded" : "a cue names a sound that was not loaded", "an id from load_sound or load_samples", "load the sound in on_reload, and see why if it was refused", "%u of %u", c->sound, m->sound_count);
        return false;
    }
    const float values[] = { c->gain, c->pitch, c->pan, c->fade_in, c->x, c->y, c->z, c->near_by, c->far_off, c->lowpass_hz };
    if (!finite_all(m, values, CUE_FIELDS, 10)) return false;
    if (!bus_enabled(m, c->bus)) {
        m->counts.refused++;
        complain(m, true, "audio.bad_bus", "bus", "the bus is unavailable", "an active slot", "declare this bus before playing a cue", "%u", c->bus);
        return false;
    }
    c->gain = within(m, "gain", c->gain, 0, MAX_GAIN);
    c->pitch = within(m, "pitch", c->pitch, 1 / MAX_PITCH, MAX_PITCH);
    c->pan = within(m, "pan", c->pan, -1, 1);
    c->fade_in = within(m, "fade_in", c->fade_in, 0, MAX_SECONDS);
    c->lowpass_hz = voice_cutoff(m, c->lowpass_hz);
    if (c->far_off != 0) {
        c->near_by = within(m, "near", c->near_by, 0, 1e6f);
        c->far_off = within(m, "far", c->far_off, c->near_by, 1e6f);
        if (c->far_off == 0) c->far_off = 1e-6f; // 0 would mean that it has no place
    }
    return true;
}

/* An id also for a cue that gives way at once: which one does depends on the device's clock, and the game's state must not. */
uint32_t sausage_audio_play(uint64_t h, const SaCue *cues, size_t count) {
    Mixer *m = mixer_of(h);
    if (!count) return 0;
    if (m->old_count) sweep(m);
    SaCue c = cues[0];
    if (!check_cue(m, &c)) return 0;
    m->counts.played += 1;
    m->last_id += 1;
    m->most_id = SDL_max(m->most_id, m->last_id);
    if (!begin(m, m->last_id, &c, c.fade_in) && c.start_frame) return 0;
    return m->last_id;
}

/* A voice that is over is fine; one that never was is not. After going back, what a game's show still holds is over too: it is
 * told to let go of its voices only then, and those of the time that is undone have numbers above `last_id`. */
static int named(Mixer *m, uint32_t id) {
    if (id && id <= m->most_id) return find(m, id);
    m->counts.refused += 1;
    complain(m, true, "audio.unknown_voice", "voice", "a change names a voice that never played", "an id from play", "keep the id play returned, and check that it is valid", "%u", id);
    return -1;
}

static uint32_t fade_frames(Mixer *m, float seconds) {
    static const char *const names[] = { "fade" };
    // A stop is worth more than its fade.
    if (!finite_all(m, &seconds, names, 1)) seconds = 0;
    return frames_of(within(m, "fade", seconds, 0, MAX_SECONDS));
}

void sausage_audio_stop(uint64_t h, uint32_t voice, float seconds) {
    Mixer *m = mixer_of(h);
    uint32_t frames = fade_frames(m, seconds);
    int i = named(m, voice);
    if (i >= 0) stop_slot(m, i, frames);
}

void sausage_audio_stop_at(uint64_t h, uint32_t voice, float seconds, uint64_t when) {
    if (!when) return sausage_audio_stop(h, voice, seconds);
    Mixer *m = mixer_of(h);
    int i = named(m, voice);
    if (i < 0) return;
    Slot *s = &m->slots[i];
    if (s->stopping || s->stop_at) {
        complain(m, true, "audio.schedule_full", "stop_frame", "a stop is already pending", "one stop per voice", "use an immediate stop to cancel the deadline", "%u", voice);
        return;
    }
    uint32_t fade = fade_frames(m, seconds);
    if (give(m, (Order){ .kind = STOP, .slot = (uint32_t)i, .gen = s->gen, .frames = fade, .when = when })) {
        s->stop_at = when;
        s->stop_fade = fade;
    }
}

#include "streams.inc"

/* Every voice that has an id. What `restore` cut has none, and goes as quickly as it was going. */
void sausage_audio_stop_all(uint64_t h, float seconds) {
    Mixer *m = mixer_of(h);
    uint32_t frames = fade_frames(m, seconds);
    for (int i = 0; i < SA_VOICES; ++i) if (m->slots[i].id && sounds_on(m, i)) stop_slot(m, i, frames);
    for (int i = 0; i < SA_STREAMS; ++i) {
        Stream *s = &m->streams.slots[i];
        if (atomic_load(&s->state) && !s->closing) sausage_audio_close_stream(h, s->id, seconds, 0);
    }
}

static const char *const CHANGE_FIELDS[] = { "gain", "seconds", "pitch", "pan", "x", "y", "z", "lowpass_hz" };

void sausage_audio_adjust(uint64_t h, const SaChange *changes, size_t count) {
    Mixer *m = mixer_of(h);
    for (size_t n = 0; n < count; ++n) {
        SaChange c = changes[n];
        int i = named(m, c.voice);
        const float values[] = { c.gain, c.seconds, c.pitch, c.pan, c.x, c.y, c.z, c.lowpass_hz };
        if (i < 0 || !finite_all(m, values, CHANGE_FIELDS, 8)) continue;
        Slot *s = &m->slots[i];
        if (c.flags & SET_GAIN) {
            float gain = within(m, "gain", c.gain, 0, MAX_GAIN);
            uint32_t frames = frames_of(within(m, "seconds", c.seconds, 0, MAX_SECONDS));
            if (gain != s->cue.gain && give(m, (Order){ .kind = GAIN, .slot = (uint32_t)i, .gen = s->gen, .gain = gain, .frames = frames })) s->cue.gain = gain;
        }
        if (c.flags & SET_PITCH) {
            float pitch = within(m, "pitch", c.pitch, 1 / MAX_PITCH, MAX_PITCH);
            Order o = { .kind = PITCH, .slot = (uint32_t)i, .gen = s->gen, .step = step_of(s->rate, pitch) };
            if (pitch != s->cue.pitch && give(m, o)) s->cue.pitch = pitch;
        }
        if (c.flags & SET_LOWPASS) {
            float hz = voice_cutoff(m, c.lowpass_hz);
            uint32_t frames = frames_of(within(m, "seconds", c.seconds, 0, MAX_SECONDS));
            Order o = { .kind = CUTOFF, .slot = (uint32_t)i, .gen = s->gen, .cutoff = open_or(hz), .frames = frames };
            if (hz != s->cue.lowpass_hz && give(m, o)) s->cue.lowpass_hz = hz;
        }
        if (c.flags & SET_PAN) s->cue.pan = within(m, "pan", c.pan, -1, 1);
        if (c.flags & SET_POS) {
            s->cue.x = c.x;
            s->cue.y = c.y;
            s->cue.z = c.z;
        }
        place_slot(m, i);
    }
}

void sausage_audio_set_bus_gain(uint64_t h, uint32_t bus, float gain) {
    Mixer *m = mixer_of(h);
    static const char *const names[] = { "gain" };
    if (bus >= SA_BUSES || !finite_all(m, &gain, names, 1)) return;
    atomic_store_explicit(&m->bus_gain[bus], within(m, "gain", gain, 0, MAX_GAIN), memory_order_relaxed);
}

/* Both sides get the middle of the two. */
void sausage_audio_set_mono(uint64_t h, uint32_t on) { atomic_store_explicit(&mixer_of(h)->mono, on != 0, memory_order_relaxed); }

uint32_t sausage_audio_is_mono(uint64_t h) { return atomic_load_explicit(&mixer_of(h)->mono, memory_order_relaxed); }

/* From OPEN on there is no filter. */
void sausage_audio_set_bus_lowpass(uint64_t h, uint32_t bus, float cutoff, float seconds) {
    Mixer *m = mixer_of(h);
    static const char *const names[] = { "cutoff_hz", "ramp_s" };
    const float values[] = { cutoff, seconds };
    if (bus >= SA_BUSES || !finite_all(m, values, names, 2)) return;
    cutoff = within(m, "cutoff_hz", cutoff, MIN_CUTOFF, MAX_CUTOFF);
    uint32_t frames = frames_of(within(m, "ramp_s", seconds, 0, MAX_SECONDS));
    atomic_store_explicit(&m->bus_lowpass[bus], pack_lowpass(cutoff, frames), memory_order_relaxed);
}

static const char *const EAR_FIELDS[] = { "x", "y", "z", "right_x", "right_y", "right_z" };

void sausage_audio_set_listeners(uint64_t h, const SaListener *ears, size_t count) {
    Mixer *m = mixer_of(h);
    if (count > SA_LISTENERS) {
        complain(m, false, "audio.clamped", "listeners", "there are more listeners than panes; the first 4 are used", "0 to 4", "pass one for each pane", "%zu", count);
        count = SA_LISTENERS;
    }
    SaListener next[SA_LISTENERS];
    for (size_t i = 0; i < count; ++i) {
        SaListener e = ears[i];
        if (!finite_all(m, &e.x, EAR_FIELDS, 6)) return;
        float length = sqrtf(e.right_x * e.right_x + e.right_y * e.right_y + e.right_z * e.right_z);
        if (!(length > 1e-6f) || !isfinite(length)) e.right_x = 1, e.right_y = e.right_z = 0;
        else if (fabsf(length - 1) > 1e-5f) e.right_x /= length, e.right_y /= length, e.right_z /= length;
        next[i] = e;
    }
    memcpy(m->ears, next, count * sizeof *next);
    m->ear_count = (uint32_t)count;
    for (int i = 0; i < SA_VOICES; ++i) if (m->slots[i].cue.far_off > 0 && sounds_on(m, i)) place_slot(m, i);
}

// --- going back ---

typedef struct SavedVoice {
    uint32_t id, stop_fade, pending_start;
    uint64_t stop_after;
    SaCue cue;
} SavedVoice;

typedef struct Saved {
    uint32_t magic, last_id, last_stream_id;
    float bus_gain[SA_BUSES], bus_lowpass[SA_BUSES];
    uint32_t ear_count, voice_count;
    SaListener ears[SA_LISTENERS];
    SaRack rack;
    SaMix mix;
    SavedStream streams[SA_STREAMS];
    SavedVoice voices[SA_VOICES];
} Saved;

#define SAVED_MAGIC 0x34444E53u /* "SND4": raise it when what is saved changes */

_Static_assert(offsetof(SaCue, start_frame) == offsetof(SaCue, lowpass_hz) + sizeof(float), "a saved cue has no bytes of chance between its fields");
_Static_assert(sizeof(Saved) <= 65536, "save_mixer in src/mixer.blood has room for 65536");

static size_t saved_size(uint32_t voices) { return offsetof(Saved, voices) + voices * sizeof(SavedVoice); }

/*
 * What the game changed and would find again: the bus gains and lowpasses, the listeners, the loops it started, and the number of the
 * next voice. Only pending presentation delays and stream playheads use the mix cursor.
 */
uint64_t sausage_audio_save(uint64_t h, uint8_t *out, size_t out_len) {
    Mixer *m = mixer_of(h);
    if (out_len < sizeof(Saved)) return 0;
    Saved s;
    memset(&s, 0, sizeof s);
    if (m->stream) SDL_LockAudioStream(m->stream);
    uint64_t now = sausage_audio_mix_frame(h);
    save_streams(m, s.streams, now);
    s.magic = SAVED_MAGIC;
    s.last_id = m->last_id;
    s.last_stream_id = m->streams.last_id;
    s.rack = m->rack.latest->rack;
    s.mix = m->rack.target;
    s.ear_count = m->ear_count;
    memcpy(s.ears, m->ears, m->ear_count * sizeof *s.ears);
    for (int b = 0; b < SA_BUSES; ++b) {
        s.bus_gain[b] = atomic_load_explicit(&m->bus_gain[b], memory_order_relaxed);
        s.bus_lowpass[b] = cutoff_of(atomic_load_explicit(&m->bus_lowpass[b], memory_order_relaxed));
    }
    for (uint32_t after = 0;;) { // in the order of their ids, as their slots are chance
        int next = -1;
        for (int i = 0; i < SA_VOICES; ++i) {
            const Slot *v = &m->slots[i];
            bool save = v->cue.looping || (v->cue.start_frame && v->cue.start_frame >= now) || v->stop_at;
            if (v->id > after && save && !v->stopping && (!v->stop_at || v->stop_at >= now) &&
                sounds_on(m, i) && (next < 0 || v->id < m->slots[next].id)) next = i;
        }
        if (next < 0) break;
        after = m->slots[next].id;
        const Slot *v = &m->slots[next];
        SavedVoice *save = &s.voices[s.voice_count++];
        save->id = after;
        save->cue = v->cue;
        save->pending_start = v->cue.start_frame && v->cue.start_frame >= now;
        save->cue.start_frame = v->cue.start_frame > now ? v->cue.start_frame - now : 0;
        if (v->stop_at && v->stop_at >= now) {
            save->stop_after = v->stop_at - now;
            save->stop_fade = v->stop_fade;
        }
    }
    if (m->stream) SDL_UnlockAudioStream(m->stream);
    memcpy(out, &s, saved_size(s.voice_count));
    return saved_size(s.voice_count);
}

#include "stream_files.inc"

/*
 * Voices started since are cut, loops stopped since start again, and those that went on go on from where they are.
 * Returns false for bytes that `save` did not make, and then changes nothing.
 */
uint32_t sausage_audio_restore(uint64_t h, const uint8_t *bytes, size_t len) {
    Mixer *m = mixer_of(h);
    Saved s;
    size_t raw = read_saved(&s, bytes, len);
    if (!raw) return 0;
    for (int b = 0; b < SA_BUSES; ++b) {
        if (!(s.bus_gain[b] >= 0 && s.bus_gain[b] <= MAX_GAIN) || !(s.bus_lowpass[b] >= MIN_CUTOFF && s.bus_lowpass[b] <= MAX_CUTOFF)) return 0;
    }

    for (int i = 0; i < SA_STREAMS; ++i)
        if (s.streams[i].id > s.last_stream_id || (!s.streams[i].id && s.streams[i].source)) return 0;
    Reopen prepared[SA_STREAMS] = { 0 };
    if (!import_sources(m, &s, bytes + raw, len - raw) || !prepare_streams(m, &s.rack, s.streams, prepared)) {
        discard_prepared(prepared);
        sweep_streams(m);
        return 0;
    }
    if (m->streams.guard) SDL_LockMutex(m->streams.guard);
    if (m->stream) SDL_LockAudioStream(m->stream);
    obey_orders(m);
    if (!publish(m, &s.rack, &s.mix, NULL, 0)) goto restore_failed;
    uint64_t now = sausage_audio_mix_frame(h);
    for (int i = 0; i < SA_STREAMS; ++i)
        if (prepared[i].source) prepared[i].source->saved = true;
    m->streams.last_id = s.last_stream_id;
    restore_streams(m, s.streams, prepared, now);
    for (int i = 0; i < SA_VOICES; ++i) {
        Slot *v = &m->slots[i];
        if (!sounds_on(m, i) || v->id == 0) continue;
        m->voices[i].stop_at = 0;
        v->stop_at = 0;
        const SavedVoice *was = NULL;
        for (uint32_t k = 0; k < s.voice_count; ++k) if (s.voices[k].id == v->id) was = &s.voices[k];
        // A snapshot from an earlier session may have given the number to another sound.
        bool goes_on = was ? !v->stopping && !m->voices[i].stopping && !was->pending_start &&
                             !m->voices[i].start_at && v->cue.sound == was->cue.sound && v->cue.bus == was->cue.bus
                           : v->id <= s.last_id;
        if (goes_on) continue;
        if (m->voices[i].start_at) {
            // Pending reservations are immediately reusable, including a
            // full set of 64 starts being restored at a block boundary.
            let_go(m->voices[i].sound);
            m->voices[i].sound = NULL;
            atomic_store(&m->ended[i], v->gen);
        } else stop_slot(m, i, CUT);
        v->id = 0;
    }
    for (int b = 0; b < SA_BUSES; ++b) {
        sausage_audio_set_bus_gain(h, (uint32_t)b, s.bus_gain[b]);
        sausage_audio_set_bus_lowpass(h, (uint32_t)b, s.bus_lowpass[b], 0);
    }
    sausage_audio_set_listeners(h, s.ears, s.ear_count);
    m->last_id = s.last_id;
    m->most_id = SDL_max(m->most_id, s.last_id);
    for (uint32_t k = 0; k < s.voice_count; ++k) {
        SaCue c = s.voices[k].cue;
        uint32_t id = s.voices[k].id;
        if (!id || id > s.last_id) continue;
        if (s.voices[k].pending_start) c.start_frame = deadline_after(now, c.start_frame);
        if (find(m, id) >= 0) {
            SaChange back = { .voice = id, .flags = SET_GAIN | SET_PITCH | SET_PAN | SET_POS | SET_LOWPASS, .gain = c.gain, .pitch = c.pitch, .pan = c.pan, .x = c.x, .y = c.y, .z = c.z, .lowpass_hz = c.lowpass_hz };
            sausage_audio_adjust(h, &back, 1);
        } else if (check_cue(m, &c)) {
            begin(m, id, &c, s.voices[k].pending_start ? c.fade_in : (float)CUT / SA_RATE);
        }
        if (s.voices[k].stop_fade)
            sausage_audio_stop_at(h, id, (float)s.voices[k].stop_fade / SA_RATE, deadline_after(now, s.voices[k].stop_after));
    }
    bool ok = true;
    goto restore_done;
restore_failed:
    ok = false;
restore_done:
    if (m->stream) SDL_UnlockAudioStream(m->stream);
    if (m->streams.guard) SDL_UnlockMutex(m->streams.guard);
    discard_prepared(prepared);
    if (!ok) sweep_streams(m);
    return ok;
}

// --- looking ---

/* Interleaved stereo at SA_RATE. Only without a device, which would be mixing at the same time. */
uint32_t sausage_audio_render(uint64_t h, float *out, size_t count) {
    Mixer *m = mixer_of(h);
    if (m->stream) return 0;
    for (size_t frames = count / 2, at = 0; at < frames;) {
        uint32_t n = (uint32_t)SDL_min(frames - at, BLOCK);
        prime_offline(m, n);
        mix_block(m, out + at * 2, n);
        at += n;
    }
    return 1;
}

/* Mixes and forgets it. */
void sausage_audio_skip(uint64_t h, uint32_t frames) {
    Mixer *m = mixer_of(h);
    if (m->stream) return;
    for (uint32_t n; frames; frames -= n) {
        n = SDL_min(frames, BLOCK);
        prime_offline(m, n);
        mix_block(m, m->out, n);
    }
}

void sausage_audio_stats(uint64_t h, SaStats *out, size_t count) {
    Mixer *m = mixer_of(h);
    if (!count) return;
    sweep(m);
    SaStats s = m->counts;
    s.max_voices = SA_VOICES;
    s.sounds = m->sound_count - m->unloaded;
    s.sound_bytes = m->sound_bytes;
    for (int i = 0; i < SA_VOICES; ++i) s.voices += sounds_on(m, i);
    s.callbacks = atomic_load_explicit(&m->callbacks, memory_order_relaxed);
    s.worst_us = atomic_load_explicit(&m->worst_us, memory_order_relaxed);
    s.worst_bus_us = atomic_load_explicit(&m->rack.worst_us, memory_order_relaxed);
    s.underruns = atomic_load_explicit(&m->underruns, memory_order_relaxed);
    s.late_events = atomic_load_explicit(&m->late_events, memory_order_relaxed);
    s.stream_bytes = m->streams.bytes;
    for (int i = 0; i < SA_STREAMS; ++i) s.decoder_bytes += m->streams.slots[i].decoder_bytes;
    s.limited = atomic_load_explicit(&m->limited, memory_order_relaxed);
    s.frames = atomic_load_explicit(&m->frames, memory_order_relaxed);
    out[0] = s;
}

void sausage_audio_peek_buses(uint64_t h, SaBus *out, size_t count) {
    for (uint32_t b = 0; b < SA_BUSES && b < count; ++b) out[b] = inspect_bus(mixer_of(h), b, false);
}

/* The peaks are those since the last call. */
void sausage_audio_buses(uint64_t h, SaBus *out, size_t count) {
    Mixer *m = mixer_of(h);
    for (uint32_t b = 0; b < SA_BUSES && b < count; ++b) {
        out[b] = inspect_bus(m, b, true);
    }
}

/* The voices that sound, in no order. Returns how many. */
uint32_t sausage_audio_voices(uint64_t h, SaVoice *out, size_t count) {
    Mixer *m = mixer_of(h);
    uint32_t n = 0;
    for (int i = 0; i < SA_VOICES && n < count; ++i) {
        const Slot *s = &m->slots[i];
        if (!sounds_on(m, i)) continue;
        double at = (double)atomic_load_explicit(&m->at[i], memory_order_relaxed) / (double)ONE;
        out[n++] = (SaVoice){ s->id, s->cue.sound, s->cue.bus, s->cue.looping, s->stopping, s->cue.priority, s->cue.gain, s->cue.pitch,
                              s->left, s->right, (float)(at / s->rate), (float)((double)s->length / s->rate), s->cue.lowpass_hz };
    }
    return n;
}

void sausage_audio_layout(uint32_t *out, size_t out_count) {
    const uint32_t sizes[] = { sizeof(SaCue), sizeof(SaChange), sizeof(SaListener), sizeof(SaStats), sizeof(SaVoice), sizeof(SaBus), sizeof(SaRack), sizeof(SaMix), sizeof(SaAudition), sizeof(SaStreamDesc), sizeof(SaStreamPlayback), sizeof(SaStreamView) };
    for (size_t i = 0; i < out_count && i < SDL_arraysize(sizes); ++i) out[i] = sizes[i];
}

/* Tape equality compares controls and issued ids. Rewind additionally needs the device's
 * active set, source positions and pending deadlines, which can differ on identical ticks. */
uint64_t sausage_audio_replay_state(const uint8_t *saved, size_t len, uint8_t *out, size_t capacity) {
    const size_t n = offsetof(Saved, streams);
    if (len < n || capacity < n) return 0;
    memcpy(out, saved, n);
    memset(out + offsetof(Saved, voice_count), 0, sizeof(uint32_t));
    return n;
}
