/*
 * The shims of packages/voice_native by themselves: `bun packages/voice_native/tests/native.ts`. It sets SDL's audio driver
 * to `dummy` and `disk` itself, above any setting of the machine, and checks which one runs before a microphone opens: no real
 * one is ever touched.
 */
#include "../csrc/voice_native.h"
#include <SDL3/SDL.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); exit(1); } } while (0)

/* Only where the linker can put these in front of the heap (native.ts). */
#ifdef WRAPPED
static int g_counts;
static unsigned g_heap;
void *__real_malloc(size_t n);
void *__real_calloc(size_t n, size_t of);
void *__real_realloc(void *p, size_t n);
void *__wrap_malloc(size_t n) { g_heap += (unsigned)g_counts; return __real_malloc(n); }
void *__wrap_calloc(size_t n, size_t of) { g_heap += (unsigned)g_counts; return __real_calloc(n, of); }
void *__wrap_realloc(void *p, size_t n) { g_heap += (unsigned)g_counts; return __real_realloc(p, n); }
#endif

/* A buzz with two resonances that come and go: enough like a voice for the codec to take it for one. */
static float g_wave[SV_RATE * 4];
static void make_wave(void) {
    double y[2][2] = { { 0 } }, phase = 0;
    for (int i = 0; i < SV_RATE * 4; ++i) {
        double t = i / (double)SV_RATE, f0 = 120 + 25 * sin(t * 5);
        phase += f0 / SV_RATE;
        double x = phase >= 1 ? 1 : 0;
        phase -= floor(phase);
        double out = 0, f[2] = { 550 + 250 * sin(t * 9), 1500 + 600 * sin(t * 7) };
        for (int k = 0; k < 2; ++k) {
            double r = 0.985, a = 2 * r * cos(2 * SDL_PI_D * f[k] / SV_RATE);
            double v = x + a * y[k][0] - r * r * y[k][1];
            y[k][1] = y[k][0];
            y[k][0] = v;
            out += v * 0.05;
        }
        g_wave[i] = (float)(out * (0.6 + 0.4 * sin(t * 25)));
        if (g_wave[i] > 0.9f) g_wave[i] = 0.9f;
        if (g_wave[i] < -0.9f) g_wave[i] = -0.9f;
    }
}
static double loudness(const float *x, size_t n) {
    double sum = 0;
    for (size_t i = 0; i < n; ++i) sum += (double)x[i] * x[i];
    return sqrt(sum / (double)n);
}

static uint32_t encoder(uint32_t bitrate, uint32_t loss, uint32_t dtx, uint32_t fec) {
    SvEncoderSpec spec = { bitrate, loss, dtx, fec };
    return sausage_voice_encoder_open(&spec, 1);
}
static uint32_t encode(uint32_t id, const float *pcm, uint8_t *out, size_t room) {
    SvEncode job = { .encoder = id, .length = 77 };
    sausage_voice_encode(&job, 1, pcm, SV_FRAME, out, room);
    return job.length;
}
static uint32_t decode(uint32_t id, uint32_t how, const uint8_t *packet, uint32_t n, float *out) {
    SvDecode job = { .decoder = id, .how = how, .length = n, .samples = 77 };
    sausage_voice_decode(&job, 1, packet, n, out, SV_FRAME);
    return job.samples;
}
static SvCodecStats stats(void) {
    SvCodecStats s;
    sausage_voice_codec_stats(&s, 1);
    return s;
}

static void ids_and_lengths(void) {
    CHECK(!encoder(5999, 10, 1, 1) && !encoder(128001, 10, 1, 1) && !encoder(20000, 101, 1, 1) && !sausage_voice_encoder_open(NULL, 0));
    uint32_t e = encoder(20000, 10, 1, 1), d = sausage_voice_decoder_open();
    CHECK(e && d && e != d && stats().encoders == 1 && stats().decoders == 1);
    /* Exactly as much as was asked for: the sanitizer sees a byte more. */
    uint8_t *small = malloc(40);
    float *out = malloc(SV_FRAME * sizeof(float));
    for (int f = 0; f < 50; ++f) {
        uint32_t n = encode(e, g_wave + f * SV_FRAME, small, 40);
        CHECK(n <= 40);
        if (n) CHECK(decode(d, SV_DECODE, small, n, out) == SV_FRAME);
    }
    /* The wrong kind, an id that never was, no room, and half a frame. */
    CHECK(!encode(d, g_wave, small, 40) && !encode(999, g_wave, small, 40) && !encode(0, g_wave, small, 40) && !encode(e, g_wave, small, 2) && !encode(e, g_wave, NULL, 0));
    CHECK(!decode(e, SV_DECODE, small, 3, out) && !decode(999, SV_DECODE, small, 3, out) && !decode(0, SV_DECODE, small, 3, out));
    SvEncode half = { .encoder = e };
    sausage_voice_encode(&half, 1, g_wave, SV_FRAME - 1, small, 40);
    CHECK(!half.length);
    SvDecode job = { .decoder = d, .offset = 0 };
    sausage_voice_decode(&job, 1, NULL, 0, out, SV_FRAME - 1);
    CHECK(!job.samples);
    /* A place that is not in the bytes, also where the sum of both goes around. */
    const SvDecode wrong[] = { { d, SV_DECODE, 38, 3, 0 }, { d, SV_DECODE, 41, 0, 0 }, { d, SV_DECODE, 0xFFFFFFFFu, 2, 0 }, { d, SV_RECOVER, 2, 0xFFFFFFFFu, 0 } };
    for (size_t i = 0; i < SDL_arraysize(wrong); ++i) {
        job = wrong[i];
        sausage_voice_decode(&job, 1, small, 40, out, SV_FRAME);
        CHECK(!job.samples);
    }
    /* Three at once: each has a frame and a room of its own, and the one between that is unknown leaves its room alone. */
    uint32_t e2 = encoder(64000, 0, 1, 1);
    SvEncode jobs[3] = { { e, 0 }, { 999, 5 }, { e2, 0 } };
    uint8_t rooms[600];
    memset(rooms, 0xAB, sizeof rooms);
    for (int f = 0; f < 10; ++f) sausage_voice_encode(jobs, 3, g_wave + f * 3 * SV_FRAME, 3 * SV_FRAME, rooms, sizeof rooms);
    CHECK(jobs[0].length && !jobs[1].length && jobs[2].length && jobs[2].length > jobs[0].length);
    for (int i = 200; i < 400; ++i) CHECK(rooms[i] == 0xAB);
    SvDecode both[2] = { { d, SV_DECODE, 0, jobs[0].length, 0 }, { d, SV_DECODE, 400, jobs[2].length, 0 } };
    float two[2 * SV_FRAME];
    sausage_voice_decode(both, 2, rooms, sizeof rooms, two, 2 * SV_FRAME);
    CHECK(both[0].samples == SV_FRAME && both[1].samples == SV_FRAME);
    sausage_voice_codec_close(e2);
    sausage_voice_codec_close(e);
    sausage_voice_codec_close(d);
    sausage_voice_codec_close(d);
    CHECK(!encode(e, g_wave, small, 40) && !decode(d, SV_DECODE, small, 3, out));
    /* No room for more, and room again; no id comes back. */
    uint32_t all[128], last = 0;
    for (int i = 0; i < 128; ++i) { all[i] = sausage_voice_decoder_open(); CHECK(all[i] > e2 && all[i] > last); last = all[i]; }
    CHECK(!sausage_voice_decoder_open() && !encoder(20000, 10, 1, 1));
    for (int i = 0; i < 128; ++i) sausage_voice_codec_close(all[i]);
    CHECK(!stats().encoders && !stats().decoders);
    free(small);
    free(out);
}

static void speech_pauses_and_loss(void) {
    uint32_t e = encoder(20000, 10, 1, 1), d = sausage_voice_decoder_open();
    uint8_t packet[200][200], silent[200];
    uint32_t n[200];
    float out[SV_FRAME], quiet[SV_FRAME] = { 0 }, odd[SV_FRAME];
    double said = loudness(g_wave, 200 * SV_FRAME), heard = 0;
    for (int f = 0; f < 200; ++f) {
        n[f] = encode(e, g_wave + f * SV_FRAME, packet[f], 200);
        CHECK(n[f] > 2 && n[f] <= 200 && decode(d, SV_DECODE, packet[f], n[f], out) == SV_FRAME);
        heard += loudness(out, SV_FRAME) / 200;
    }
    CHECK(heard > said * 0.5 && heard < said * 1.5);
    /* A pause: after 200 ms nothing but a word five times in two seconds or fewer. */
    uint64_t before = stats().quiet;
    int sent = 0;
    for (int f = 0; f < 150; ++f) sent += encode(e, quiet, silent, 200) > 0;
    CHECK(sent < 40 && stats().quiet - before == (uint64_t)(150 - sent));
    printf("a pause of 3 s: %d of 150 frames were sent\n", sent);
    /* Not a number, and louder than there is. */
    for (int k = 0; k < SV_FRAME; ++k) odd[k] = k % 3 ? NAN : k % 2 ? INFINITY : 1e30f;
    for (int f = 0; f < 5; ++f) {
        uint32_t len = encode(e, odd, silent, 200);
        CHECK(len <= 200 && (!len || decode(d, SV_DECODE, silent, len, out) == SV_FRAME));
        for (int k = 0; k < SV_FRAME; ++k) CHECK(isfinite(out[k]) && fabsf(out[k]) <= 1.0f);
    }
    /* A frame is lost. What the next one repeats is nearer to it than a guess is. */
    double off[2] = { 0 };
    for (int way = 0; way < 2; ++way) {
        for (int at = 20; at < 190; at += 10) {
            float whole[SV_FRAME];
            uint32_t a = sausage_voice_decoder_open(), b = sausage_voice_decoder_open();
            for (int f = at - 15 < 0 ? 0 : at - 15; f < at; ++f) { decode(a, SV_DECODE, packet[f], n[f], whole); decode(b, SV_DECODE, packet[f], n[f], out); }
            CHECK(decode(a, SV_DECODE, packet[at], n[at], whole) == SV_FRAME);
            CHECK(way ? decode(b, SV_RECOVER, packet[at + 1], n[at + 1], out) == SV_FRAME : decode(b, SV_DECODE, NULL, 0, out) == SV_FRAME);
            float gap[SV_FRAME];
            for (int k = 0; k < SV_FRAME; ++k) gap[k] = whole[k] - out[k];
            off[way] += loudness(gap, SV_FRAME) / 17;
            sausage_voice_codec_close(a);
            sausage_voice_codec_close(b);
        }
    }
    printf("a lost frame is off by %.4f when it is guessed, and by %.4f when the next one repeats it (speech is %.4f); %d of 17 were repeated\n", off[0], off[1], said, (int)stats().recovered);
    CHECK(off[1] < off[0] * 0.8 && stats().recovered >= 12);
    /* A line that is gone ends in a murmur, and not in a drone. The session fades it out sooner. */
    sausage_voice_codec_reset(d);
    for (int f = 0; f < 50; ++f) CHECK(decode(d, SV_DECODE, packet[f], n[f], out) == SV_FRAME);
    for (int f = 0; f < 30; ++f) CHECK(decode(d, SV_DECODE, NULL, 0, out) == SV_FRAME);
    printf("after 30 guesses in a row the loudness is %.5f\n", loudness(out, SV_FRAME));
    CHECK(loudness(out, SV_FRAME) < said * 0.1);
    /* Bytes that say another length than 20 ms change nothing, and nothing can be read from them. */
    uint8_t other[4] = { 0x00, 1, 2, 3 }; /* SILK, 10 ms */
    for (int k = 0; k < SV_FRAME; ++k) out[k] = 0.25f;
    CHECK(!decode(d, SV_DECODE, other, 4, out) && out[0] == 0.25f && out[SV_FRAME - 1] == 0.25f);
    CHECK(decode(d, SV_RECOVER, other, 4, out) == SV_FRAME);
    /* After a reset nothing of before is heard: a decoder goes on as a new one does, and an encoder that loud speech went
     * through makes silence of silence. (It keeps a guess at how much like speech it all is, so its bytes may differ.) */
    uint32_t fresh = sausage_voice_decoder_open();
    float x[SV_FRAME], y[SV_FRAME];
    for (int f = 0; f < 50; ++f) encode(e, g_wave + f * SV_FRAME, silent, 200);
    sausage_voice_codec_reset(d);
    sausage_voice_codec_reset(e);
    for (int f = 0; f < 10; ++f) {
        uint32_t len = encode(e, quiet, silent, 200);
        if (!len) continue;
        CHECK(decode(d, SV_DECODE, silent, len, x) == SV_FRAME && decode(fresh, SV_DECODE, silent, len, y) == SV_FRAME && !memcmp(x, y, sizeof x));
        CHECK(loudness(x, SV_FRAME) < 0.0001);
    }
    sausage_voice_codec_reset(e);
    for (int f = 0; f < 10; ++f) {
        uint32_t len = encode(e, g_wave + f * SV_FRAME, silent, 200);
        CHECK(len && decode(d, SV_DECODE, silent, len, x) == SV_FRAME && decode(fresh, SV_DECODE, silent, len, y) == SV_FRAME && !memcmp(x, y, sizeof x));
    }
    CHECK(loudness(x, SV_FRAME) > loudness(g_wave + 9 * SV_FRAME, SV_FRAME) * 0.5);
#ifdef WRAPPED
    g_counts = 1;
    for (int f = 0; f < 150; ++f) {
        uint32_t l = encode(e, f % 40 < 30 ? g_wave + f * SV_FRAME : quiet, silent, 200);
        if (l) decode(d, f % 7 ? SV_DECODE : SV_RECOVER, silent, l, out);
        else decode(d, SV_DECODE, NULL, 0, out);
        if (f % 50 == 0) { sausage_voice_codec_reset(e); sausage_voice_codec_reset(d); }
    }
    g_counts = 0;
    printf("the heap was used %u times in 150 frames\n", g_heap);
    CHECK(!g_heap);
#endif
    /* What a build before left goes, and what the newer one opened stays; and the other way round. */
    uint32_t old = sausage_voice_decoder_open();
    sv_codecs_age();
    uint32_t newer = sausage_voice_decoder_open();
    sv_codecs_keep(1);
    CHECK(!decode(old, SV_DECODE, NULL, 0, out) && decode(newer, SV_DECODE, NULL, 0, out) && stats().decoders == 1 && !stats().encoders);
    sv_codecs_age();
    old = newer;
    newer = sausage_voice_decoder_open();
    sv_codecs_keep(0);
    CHECK(!decode(newer, SV_DECODE, NULL, 0, out) && decode(old, SV_DECODE, NULL, 0, out) && stats().decoders == 1);
    sausage_voice_codec_close(old);
}

/* --- the microphone --- */

static void driver(const char *name) {
    CHECK(SDL_SetHintWithPriority(SDL_HINT_AUDIO_DRIVER, name, SDL_HINT_OVERRIDE) && SDL_InitSubSystem(SDL_INIT_AUDIO));
    const char *now = SDL_GetCurrentAudioDriver();
    if (!now || strcmp(now, name)) {
        fprintf(stderr, "SDL took the audio driver %s and not %s: nothing is recorded\n", now ? now : "none", name);
        exit(1);
    }
}
static SvMicStatus status(uint32_t id) {
    SvMicStatus s;
    sausage_voice_mic_status(id, &s, 1);
    return s;
}
static float g_got[SV_RATE * 2];
static size_t listen(uint32_t id, size_t want, uint32_t ms) {
    size_t n = 0;
    for (Uint64 end = SDL_GetTicks() + ms; n < want && SDL_GetTicks() < end; SDL_Delay(5)) n += sausage_voice_mic_drain(id, g_got + n, want - n);
    return n;
}

static void microphone(const char *file) {
    /* A file in place of a microphone, which makes silence once it is over. */
    SDL_IOStream *io = SDL_IOFromFile(file, "wb");
    CHECK(io && SDL_WriteIO(io, g_wave, sizeof g_wave) == sizeof g_wave && SDL_CloseIO(io));
    CHECK(SDL_SetHintWithPriority(SDL_HINT_AUDIO_DISK_INPUT_FILE, file, SDL_HINT_OVERRIDE));
    driver("disk");
    SvDevice list[4];
    uint32_t count = sausage_voice_mic_devices(list, 4);
    CHECK(count == 1 && list[0].id && list[0].name_len && list[0].name_len < sizeof list[0].name && sausage_voice_mic_devices(NULL, 0) == 1);
    int speakers = 0;
    SDL_AudioDeviceID *out = SDL_GetAudioPlaybackDevices(&speakers);
    CHECK(speakers && !sausage_voice_mic_open(out[0]) && sausage_voice_mic_fault() == SV_NO_SUCH_DEVICE && !sausage_voice_mic_open(12345) && sausage_voice_mic_fault() == SV_NO_SUCH_DEVICE);
    SDL_free(out);
    /* Nothing is captured before `open`, and with it all that the file has, in order. */
    CHECK(!sausage_voice_mic_drain(1, g_got, 100) && status(1).state == SV_CLOSED);
    uint32_t m = sausage_voice_mic_open(0);
    CHECK(m && status(m).state == SV_OPEN && !status(m).muted && sausage_voice_mic_open(0) == m);
    CHECK(listen(m, SV_RATE / 2, 5000) == SV_RATE / 2 && !status(m).dropped);
    for (int i = 0; i < SV_RATE / 2; ++i) CHECK(g_got[i] == g_wave[i]);
    /* Nobody drains: what is kept are the newest 200 ms, and the rest is counted. */
    SDL_Delay(700);
    size_t had = sausage_voice_mic_drain(m, g_got, SDL_arraysize(g_got));
    uint64_t dropped = status(m).dropped;
    CHECK(had == SV_MIC_KEEPS && dropped > 10000 && dropped < 60000);
    for (int i = 0; i < SV_MIC_KEEPS; ++i) CHECK(g_got[i] == g_wave[SV_RATE / 2 + dropped + (uint64_t)i]);
    /* Muted it captures nothing, also not what is heard later. Held is the same, and one does not undo the other. */
    SDL_Delay(50);
    sausage_voice_mic_mute(m, 1);
    SDL_Delay(100);
    CHECK(status(m).muted && status(m).state == SV_OPEN && !listen(m, 100, 50));
    sv_mic_hold(1);
    sausage_voice_mic_mute(m, 0);
    CHECK(!listen(m, 100, 100) && !status(m).muted);
    sv_mic_hold(0);
    CHECK(listen(m, 960, 2000) == 960);
    /* Pulled out. The event is the window's to take, and is still there. */
    SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);
    SDL_Event gone = { .adevice = { .type = SDL_EVENT_AUDIO_DEVICE_REMOVED, .which = 4242, .recording = true } };
    SDL_PushEvent(&gone);
    CHECK(status(m).state == SV_OPEN);
    for (uint32_t id = 1; id < 64; ++id) { gone.adevice.which = id; SDL_PushEvent(&gone); }
    CHECK(status(m).state == SV_LOST && SDL_HasEvent(SDL_EVENT_AUDIO_DEVICE_REMOVED));
    SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);
    uint32_t next = sausage_voice_mic_open(0);
    CHECK(next > m && status(next).state == SV_OPEN && status(m).state == SV_CLOSED && !sausage_voice_mic_drain(m, g_got, 10));
    /* Another device closes the first. */
    uint32_t by_id = sausage_voice_mic_open(list[0].id);
    CHECK(by_id > next && status(next).state == SV_CLOSED && status(by_id).state == SV_OPEN);
    sausage_voice_mic_close(next);
    CHECK(status(by_id).state == SV_OPEN);
    sausage_voice_mic_close(by_id);
    CHECK(status(by_id).state == SV_CLOSED);
    SDL_QuitSubSystem(SDL_INIT_AUDIO);
    /* A device that does not open. */
    CHECK(SDL_RemovePath(file));
    driver("disk");
    CHECK(!sausage_voice_mic_open(0) && sausage_voice_mic_fault() == SV_REFUSED);
    SDL_QuitSubSystem(SDL_INIT_AUDIO);
    driver("dummy");
    m = sausage_voice_mic_open(0);
    CHECK(m && listen(m, 4800, 3000) == 4800);
    for (int i = 0; i < 4800; ++i) CHECK(g_got[i] == 0.0f);
    sausage_voice_mic_close(m);
    SDL_QuitSubSystem(SDL_INIT_AUDIO);
    CHECK(!SDL_WasInit(SDL_INIT_AUDIO));
}

int main(int argc, char **argv) {
    CHECK(argc == 2);
    make_wave();
    ids_and_lengths();
    speech_pauses_and_loss();
    microphone(argv[1]);
    puts("ok");
    return 0;
}
