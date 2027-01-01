/* Run with bun packages/audio/tests/streams.ts. Uses the same mono OGG
 * fixture as sounds_tests.blood and SDL's dummy audio device for live tests. */
#include "streams.h"
#include <SDL3/SDL.h>
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

uint64_t sausage_audio_open(uint32_t speakers);
void sausage_audio_close(uint64_t h);
uint32_t sausage_audio_render(uint64_t h, float *out, size_t count);
void sausage_audio_skip(uint64_t h, uint32_t frames);
uint32_t sausage_audio_load(uint64_t h, const uint8_t *file, size_t len, uint64_t hash);
uint32_t sausage_audio_load_samples(uint64_t h, const float *samples, size_t count, uint32_t channels, uint32_t rate, uint64_t hash);
uint32_t sausage_audio_play(uint64_t h, const SaCue *cues, size_t count);
uint64_t sausage_audio_save(uint64_t h, uint8_t *out, size_t out_len);
uint32_t sausage_audio_restore(uint64_t h, const uint8_t *bytes, size_t len);
void sausage_audio_stats(uint64_t h, SaStats *out, size_t count);
void sausage_audio_unload(uint64_t h, uint32_t id);

#define CAP SA_STREAM_CAPACITY
static uint8_t tone[4096], saved[65536];
static size_t bytes;
static float out[CAP * 2], other[CAP * 2];
static SaStreamDesc desc = { .bus = 3, .gain = 1, .target_frames = 257 };

static SaStats stats(uint64_t h) {
    SaStats s;
    sausage_audio_stats(h, &s, 1);
    return s;
}

static SaStreamView view(uint64_t h) {
    SaStreamView v;
    assert(sausage_audio_streams(h, &v, 1) == 1);
    assert(v.capacity == CAP && v.free_frames + v.queued == CAP && v.target_frames == desc.target_frames);
    return v;
}

static uint32_t ogg(uint64_t h, SaStreamPlayback p) {
    return sausage_audio_open_ogg_stream(h, tone, bytes, 0, &desc, 1, &p, 1);
}

static void pcm(void) {
    uint64_t h = sausage_audio_open(0);
    SaStreamDesc bad = desc;
    bad.target_frames = CAP + 1;
    assert(!sausage_audio_open_pcm_stream(h, 2, SA_RATE, &bad, 1));
    assert(!sausage_audio_open_pcm_stream(h, 3, SA_RATE, &desc, 1));
    uint32_t id = sausage_audio_open_pcm_stream(h, 2, SA_RATE, &desc, 1);
    sausage_audio_skip(h, 400);
    assert(view(h).state == STREAM_PRIMING && !stats(h).underruns);
    assert(!sausage_audio_push_pcm(h, id, (float[]){1}, 1));
    assert(!sausage_audio_push_pcm(h, id, (float[]){1, NAN}, 2));
    assert(!sausage_audio_push_pcm(h, id, (float[]){2, 0}, 2));
    for (unsigned i = 0; i < CAP; ++i) {
        other[2 * i] = (float)i / (CAP * 2);
        other[2 * i + 1] = -other[2 * i];
    }
    assert(sausage_audio_push_pcm(h, id, other, 614) == 307);
    assert(sausage_audio_push_pcm(h, id, other, CAP * 2) == CAP - 307);
    assert(!sausage_audio_push_pcm(h, id, other, 2) && !sausage_audio_stream_room(h, id));
    sausage_audio_skip(h, 307);
    assert(sausage_audio_push_pcm(h, id, other + 2 * (CAP - 307), 614) == 307);
    assert(sausage_audio_render(h, out, CAP * 2));
    for (unsigned i = 0; i < CAP * 2; ++i) assert(out[i] == other[i]);
    assert(view(h).consumed == CAP + 307 && !stats(h).underruns);
    assert(sausage_audio_render(h, out, 2000) && out[0] > 0 && out[480] == 0);
    assert(view(h).state == STREAM_STARVED && view(h).underruns == 1 && stats(h).underruns == 1);
    for (int i = 0; i < 2000; ++i) other[i] = 0.25f;
    assert(sausage_audio_push_pcm(h, id, other, 2000) == 1000);
    assert(sausage_audio_render(h, out, 500) && out[0] == 0 && out[480] == 0.25f);
    size_t len = sausage_audio_save(h, saved, sizeof saved);
    assert(len && view(h).queued == 750);
    sausage_audio_close_stream(h, id, 0, 0);
    assert(!sausage_audio_push_pcm(h, id, other, 2));
    sausage_audio_skip(h, 240);
    uint32_t newer = sausage_audio_open_pcm_stream(h, 1, 44100, &desc, 1);
    assert(newer && newer != id && !sausage_audio_stream_room(h, id));
    assert(sausage_audio_restore(h, saved, len));
    assert(!sausage_audio_stream_room(h, newer) && sausage_audio_stream_room(h, id) == CAP);
    assert(!view(h).consumed);
    assert(sausage_audio_push_pcm(h, id, other, 2000) == 1000);
    sausage_audio_skip(h, 8);
    assert(view(h).consumed == 8 && view(h).queued == 992);
    assert(sausage_audio_restore(h, saved, len));
    assert(!view(h).consumed && !view(h).queued);
    assert(sausage_audio_open_pcm_stream(h, 1, 44100, &desc, 1) == newer);
    sausage_audio_close(h);
}

static void paced_resampling(void) {
    uint64_t h = sausage_audio_open(0);
    uint32_t id = sausage_audio_open_pcm_stream(h, 1, 44100, &desc, 1);
    // Keep a little lookahead for cubic interpolation. Neither clock is an
    // integer number of frames per 59 Hz producer step.
    uint32_t ahead = 8, source_carry = 0, mix_carry = 0;
    float data[800];
    for (unsigned i = 0; i < 800; ++i) data[i] = 0.125f;
    assert(sausage_audio_push_pcm(h, id, data, ahead) == ahead);
    for (int tick = 0; tick < 59; ++tick) {
        source_carry += 44100;
        mix_carry += 48000;
        assert(sausage_audio_push_pcm(h, id, data, source_carry / 59) == source_carry / 59);
        uint32_t n = mix_carry / 59;
        assert(sausage_audio_render(h, out, 2 * n));
        for (uint32_t i = tick ? 0 : 4; i < n; ++i) assert(out[2 * i] == 0.125f && out[2 * i + 1] == out[2 * i]);
        source_carry %= 59;
        mix_carry %= 59;
    }
    SaStreamView v = view(h);
    assert(!stats(h).underruns && stats(h).frames == 48000 && v.consumed + v.queued == 44100 + ahead);
    assert(v.queued >= ahead && v.queued <= ahead + 1);
    sausage_audio_close(h);
}

static void timing(void) {
    uint64_t h = sausage_audio_open(0);
    float data[5000];
    for (unsigned i = 0; i < 5000; ++i) data[i] = 0.125f;
    uint32_t sound = sausage_audio_load_samples(h, data, 5000, 1, SA_RATE, 1);
    SaCue cue = { .sound = sound, .gain = 1, .pitch = 1, .start_frame = 293 };
    SaStreamDesc at = desc;
    at.start_frame = cue.start_frame;
    uint32_t id = sausage_audio_open_pcm_stream(h, 1, SA_RATE, &at, 1);
    uint32_t voice = sausage_audio_play(h, &cue, 1);
    assert(voice && id && sausage_audio_push_pcm(h, id, data, 5000) == 5000);
    sausage_audio_stop_at(h, voice, 0, 511);
    sausage_audio_close_stream(h, id, 0, 511);
    sausage_audio_skip(h, 127);
    assert(view(h).state == STREAM_SCHEDULED && !stats(h).underruns);
    size_t n = sausage_audio_save(h, saved, sizeof saved);
    assert(n && sausage_audio_render(h, out, 2000));
    assert(!out[2 * 165] && out[2 * 166] == 0.25f && out[2 * 384] == 0.25f);
    assert(fabsf(out[2 * 504] - 0.125f) < 1e-5f && out[2 * 624] == 0);
    assert(sausage_audio_restore(h, saved, n));
    assert(sausage_audio_push_pcm(h, id, data, 5000) == 5000);
    assert(sausage_audio_render(h, other, 2000));
    for (int i = 0; i < 2000; ++i) assert(fabsf(other[i] - out[i]) < 1e-5f);
    assert(sausage_audio_mix_frame(h) == 2127);
    voice = sausage_audio_play(h, &cue, 1);
    assert(voice);
    sausage_audio_stop_at(h, voice, 0, 510);
    assert(sausage_audio_open_pcm_stream(h, 1, SA_RATE, &at, 1));
    sausage_audio_skip(h, 300);
    assert(stats(h).late_events == 3 && stats(h).underruns == 1);
    sausage_audio_close(h);
}

static void full_schedule(void) {
    uint64_t h = sausage_audio_open(0);
    float sample = 0.001f;
    uint32_t sound = sausage_audio_load_samples(h, &sample, 1, 1, SA_RATE, 1);
    SaCue cue = { .sound = sound, .gain = 1, .pitch = 1, .start_frame = 256 };
    for (int i = 0; i < SA_VOICES; ++i) assert(sausage_audio_play(h, &cue, 1));
    assert(!sausage_audio_play(h, &cue, 1));
    size_t n = sausage_audio_save(h, saved, sizeof saved);
    assert(n && sausage_audio_restore(h, saved, n));
    assert(sausage_audio_render(h, out, 512));
    for (int i = 0; i < 512; ++i) assert(!out[i]);
    n = sausage_audio_save(h, saved, sizeof saved);
    assert(sausage_audio_render(h, out, 2) && fabsf(out[0] - sample * SA_VOICES) < 1e-6f);
    assert(sausage_audio_restore(h, saved, n));
    assert(sausage_audio_render(h, out, 2) && fabsf(out[0] - sample * SA_VOICES) < 1e-6f);
    sausage_audio_close(h);
}

static void vorbis(void) {
    uint64_t h = sausage_audio_open(0);
    SaCue cue = { .sound = sausage_audio_load(h, tone, bytes, 42), .gain = 1, .pitch = 1 };
    assert(sausage_audio_play(h, &cue, 1));
    assert(sausage_audio_render(h, out, 26000));
    assert(ogg(h, (SaStreamPlayback){0}));
    assert(sausage_audio_render(h, other, 26000) && !memcmp(out, other, 26000 * sizeof(float)));
    assert(stats(h).underruns == 0 && !stats(h).decoder_bytes && !stats(h).stream_bytes);
    assert(!ogg(h, (SaStreamPlayback){ .start_frame = 2000 }));
    assert(!ogg(h, (SaStreamPlayback){ .looping = 1, .loop_start = 7, .loop_end = 10, .crossfade_frames = 2 }));
    uint32_t short_loop = ogg(h, (SaStreamPlayback){ 99, 1, 99, 100, 0 });
    assert(short_loop && sausage_audio_render(h, out, 16000));
    for (int i = 20; i < 16000; ++i) assert(out[i] == out[20]);
    sausage_audio_close_stream(h, short_loop, 0, 0);
    sausage_audio_skip(h, 300);
    for (uint32_t cross = 0; cross <= 140; cross += 140) {
        SaStreamPlayback p = { 37, 1, 200, 700, cross };
        uint32_t id = ogg(h, p);
        assert(id && stats(h).decoder_bytes && stats(h).stream_bytes == bytes);
        tone[0] ^= 1; // the caller's buffer can be discarded or replaced
        assert(sausage_audio_render(h, out, 16000));
        tone[0] ^= 1;
        unsigned period = 6 * (500 - cross);
        for (unsigned i = 4100; i < 8000 - period; ++i) assert(fabsf(out[2*i] - out[2*(i + period)]) < 1e-6f);
        sausage_audio_skip(h, 171);
        size_t n = sausage_audio_save(h, saved, sizeof saved);
        assert(n && sausage_audio_render(h, out, 18000));
        sausage_audio_close_stream(h, id, 0, 0);
        sausage_audio_skip(h, 300);
        assert(!stats(h).decoder_bytes && stats(h).stream_bytes == bytes);
        assert(sausage_audio_restore(h, saved, n));
        for (unsigned i = 0; i < 9000; i += 45) assert(sausage_audio_render(h, other + i * 2, 90));
        assert(!memcmp(out, other, 18000 * sizeof(float)));
        sausage_audio_close_stream(h, id, 0, 0);
        sausage_audio_skip(h, 300);
    }
    sausage_audio_close(h);
}

static void portable(void) {
    uint64_t h = sausage_audio_open(0);
    uint64_t keys[SA_STREAMS];
    size_t n = sausage_audio_save(h, saved, sizeof saved);
    assert(sausage_audio_whole_size(h, saved, n) == n);
    assert(!sausage_audio_source_keys(saved, n, keys, SA_STREAMS));
    SaStreamPlayback p = { 11, 1, 200, 900, 127 };
    uint32_t first = ogg(h, p), second = ogg(h, p);
    assert(first && second && stats(h).stream_bytes == bytes);
    sausage_audio_skip(h, 5033);
    n = sausage_audio_save(h, saved, sizeof saved);
    assert(sausage_audio_source_keys(saved, n, keys, SA_STREAMS) == 1);
    size_t total = sausage_audio_whole_size(h, saved, n);
    assert(total == n + 8 + bytes);
    uint8_t *whole = malloc(total);
    assert(whole && !sausage_audio_whole(h, saved, n, whole, total - 1));
    assert(sausage_audio_whole(h, saved, n, whole, total) == total);
    assert(!sausage_audio_source_keys(whole, total, keys, SA_STREAMS));
    assert(sausage_audio_render(h, out, 16000));
    sausage_audio_close_stream(h, first, 0, 0);
    sausage_audio_close_stream(h, second, 0, 0);
    sausage_audio_skip(h, 400);
    sausage_audio_retain_sources(h, keys, 1);
    assert(stats(h).stream_bytes == bytes);
    sausage_audio_retain_sources(h, NULL, 0);
    assert(!stats(h).stream_bytes);
    assert(!sausage_audio_whole_size(h, saved, n));
    sausage_audio_close(h);

    h = sausage_audio_open(0);
    assert(!sausage_audio_restore(h, saved, n));
    assert(!sausage_audio_restore(h, whole, total - 1));
    assert(!sausage_audio_whole_size(h, whole, total - 1));
    assert(sausage_audio_whole_size(h, whole, total) == total);
    assert(total < sizeof saved);
    assert(sausage_audio_whole(h, whole, total, saved, sizeof saved) == total);
    assert(!memcmp(whole, saved, total) && !stats(h).stream_bytes);
    whole[total - 1] ^= 4;
    assert(!sausage_audio_whole_size(h, whole, total));
    assert(!sausage_audio_restore(h, whole, total) && !stats(h).stream_bytes);
    whole[total - 1] ^= 4;
    assert(sausage_audio_restore(h, whole, total));
    free(whole);
    sausage_audio_retain_sources(h, NULL, 0);
    assert(stats(h).stream_bytes == bytes && sausage_audio_render(h, other, 16000));
    assert(!memcmp(out, other, 16000 * sizeof(float)));
    sausage_audio_close(h);
}

static void pending_at_cursor(void) {
    uint64_t h = sausage_audio_open(0);
    SaStreamDesc at = desc;
    at.start_frame = 256;
    assert(sausage_audio_open_pcm_stream(h, 1, SA_RATE, &at, 1));
    sausage_audio_skip(h, 256);
    size_t len = sausage_audio_save(h, saved, sizeof saved);
    sausage_audio_close(h);
    h = sausage_audio_open(0);
    assert(sausage_audio_restore(h, saved, len));
    assert(view(h).state == STREAM_SCHEDULED);
    sausage_audio_skip(h, 1);
    assert(view(h).state == STREAM_STARVED && stats(h).underruns == 1);
    sausage_audio_close(h);
}

static void live(void) {
    uint64_t h = sausage_audio_open(1);
    desc.target_frames = 1024;
    uint32_t id = ogg(h, (SaStreamPlayback){ 20, 1, 32, 1999, 50 });
    assert(id);
    for (int i = 0; i < 100 && !view(h).consumed; ++i) SDL_Delay(5);
    assert(view(h).consumed && stats(h).callbacks);
    size_t len = sausage_audio_save(h, saved, sizeof saved);
    SDL_Delay(35);
    uint64_t before = view(h).consumed;
    assert(len && sausage_audio_restore(h, saved, len));
    assert(view(h).consumed >= before);
    for (int i = 0; i < 20; ++i) {
        uint32_t sound = sausage_audio_load(h, tone, bytes, 42);
        assert(sound);
        sausage_audio_unload(h, sound);
        uint32_t other_id = ogg(h, (SaStreamPlayback){ .looping = 1 });
        assert(other_id && other_id != id);
        SDL_Delay(3);
        sausage_audio_close_stream(h, other_id, 0, 0);
        assert(sausage_audio_restore(h, saved, len));
        assert(view(h).stream == id);
    }
    sausage_audio_close(h);
}

/* A file that was checked is opened without another look at each of its pages, and one that only has its hash is not. */
static void checked_ahead(void) {
    const uint64_t hash = 77, print = sa_print(tone, bytes);
    char why[160];
    assert(!sa_checked_key(hash, bytes, print));
    assert(sausage_audio_check_stream(tone, bytes, hash, why, sizeof why) == 1);
    assert(sa_checked_key(hash, bytes, print));
    static uint8_t bent[sizeof tone];
    memcpy(bent, tone, bytes);
    bent[22] ^= 1; // the first page's checksum, which the decoder does not look at itself
    assert(sa_print(bent, bytes) != print && !sa_checked_key(hash, bytes, sa_print(bent, bytes)));
    assert(!sausage_audio_check_stream(bent, bytes, hash, why, sizeof why) && strstr(why, "changed since it was written"));
    uint64_t h = sausage_audio_open(0);
    assert(!sausage_audio_open_ogg_stream(h, bent, bytes, hash, &desc, 1, NULL, 0));
    sausage_audio_close(h);
    // The look is what finds it, and what the first of these leaves out.
    SoundFault fault = { 0 };
    SaDecoder *d = sa_decoder_open(bent, bytes, true, (SaStreamPlayback){ 0 }, &fault);
    assert(d && !sa_decoder_open(bent, bytes, false, (SaStreamPlayback){ 0 }, &fault));
    sa_decoder_close(d);
}

/* Two threads decode ahead, as a loader's do, while this one loads and drops (ADR 0027). */
#define AHEAD 200
static struct { uint64_t number, held; } ahead_of[AHEAD];
static SDL_Semaphore *ahead_done[2];

static bool ahead_cut(int i) { return i % 5 == 4; }

static int SDLCALL ahead_work(void *data) {
    int first = data ? 1 : 0;
    for (int i = first; i < AHEAD; i += 2) {
        ahead_of[i].number = sausage_audio_prepare(tone, ahead_cut(i) ? bytes / 2 : bytes, 1000 + (uint64_t)i, &ahead_of[i].held, 1);
        char why[160];
        assert(sausage_audio_check_stream(tone, ahead_cut(i) ? bytes / 2 : bytes, 1000 + (uint64_t)i, why, sizeof why) == !ahead_cut(i));
        SDL_SignalSemaphore(ahead_done[first]);
    }
    return 0;
}

static void ahead(void) {
    uint64_t h = sausage_audio_open(0), h2 = sausage_audio_open(0);
    SDL_Thread *threads[2];
    for (int i = 0; i < 2; ++i) {
        ahead_done[i] = SDL_CreateSemaphore(0);
        threads[i] = SDL_CreateThread(ahead_work, "ahead", i ? ahead_done : NULL);
        assert(ahead_done[i] && threads[i]);
    }
    uint32_t decoded = 0;
    for (int i = 0; i < AHEAD; ++i) {
        SDL_WaitSemaphore(ahead_done[i & 1]);
        uint64_t hash = 1000 + (uint64_t)i, number = ahead_of[i].number;
        size_t len = ahead_cut(i) ? bytes / 2 : bytes;
        assert(number && !ahead_of[i].held == ahead_cut(i));
        if (i % 20 == 0) {
            uint32_t stream = sausage_audio_open_ogg_stream(h, tone, len, hash, &desc, 1, NULL, 0);
            assert(stream);
            sausage_audio_close_stream(h, stream, 0, 0);
            sausage_audio_skip(h, 1024);
        }
        if (i % 3 == 2) { // nobody wants it any more
            sausage_audio_drop(number);
            continue;
        }
        uint32_t id = sausage_audio_load(h, tone, len, hash);
        assert(!id == ahead_cut(i));
        if (i % 3 == 1) { // a second mixer: a fault is told twice, samples go to the first
            assert(!sausage_audio_load(h2, tone, len, hash) == ahead_cut(i));
            decoded += !ahead_cut(i);
        }
        sausage_audio_unload(h, id);
        sausage_audio_drop(number);
    }
    assert(!stats(h).decoded && stats(h2).decoded == decoded && !stats(h).sound_bytes);
    // Nothing is left behind: now it decodes the file itself.
    assert(sausage_audio_load(h, tone, bytes, 1000) && stats(h).decoded == 1);
    for (int i = 0; i < 2; ++i) {
        SDL_WaitThread(threads[i], NULL);
        SDL_DestroySemaphore(ahead_done[i]);
    }
    sausage_audio_close(h);
    sausage_audio_close(h2);
}

static void benchmark(void) {
    uint64_t h = sausage_audio_open(0);
    uint32_t streams[SA_STREAMS];
    for (int i = 0; i < SA_STREAMS; ++i) streams[i] = sausage_audio_open_pcm_stream(h, 2, 48000, &desc, 1);
    assert(!sausage_audio_open_pcm_stream(h, 2, 48000, &desc, 1));
    uint64_t ns[1000];
    for (int k = 0; k < 1000; ++k) {
        for (int i = 0; i < SA_STREAMS; ++i) assert(sausage_audio_push_pcm(h, streams[i], other, 512) == 256);
        uint64_t start = SDL_GetTicksNS();
        assert(sausage_audio_render(h, out, 512));
        ns[k] = SDL_GetTicksNS() - start;
        for (int j = k; j > 0 && ns[j] < ns[j-1]; --j) {
            uint64_t temp = ns[j];
            ns[j] = ns[j-1];
            ns[j-1] = temp;
        }
    }
    assert(!stats(h).underruns);
    printf("8 PCM streams, 256 frames, 1000 blocks: median %.1f us, p99 %.1f us, worst %.1f us\n",
           ns[500] / 1e3, ns[989] / 1e3, ns[999] / 1e3);
    sausage_audio_close(h);
}

int main(void) {
#ifdef _WIN32
    _setmode(_fileno(stdin), _O_BINARY); // text mode would end the OGG at its first 0x1A
#endif
    bytes = fread(tone, 1, sizeof tone, stdin);
    assert(bytes > 0);
    pcm();
    paced_resampling();
    timing();
    full_schedule();
    vorbis();
    portable();
    pending_at_cursor();
    live();
    checked_ahead();
    ahead();
    benchmark();
    puts("stream tests passed");
}
