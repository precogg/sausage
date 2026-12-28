/* The runner's side: the microphone and the codecs, which outlive every build of the game. */
#include "voice_dev.h"
#include <stdio.h>
#include <string.h>

/*
 * The microphone as the game has it, and as it is. They are the same in a tick that is played now. In any other nothing is
 * opened, closed or heard: a tick that runs again must not record, and a build on trial may not go on. What the game asked for
 * meanwhile is done in the next tick that is played, by `make_so`.
 */
typedef struct Mic {
    uint32_t id, device, lost; /* id 0 is none */
    uint32_t muted;
} Mic;
static Mic g_mic;    /* what the game has */
static Mic g_before; /* what the instance before it had */
static uint32_t g_open, g_open_device; /* what there is */
static uint32_t g_how = SAUSAGE_RUN_KEPT;
static uint32_t g_born;  /* an instance began, and nobody has said yet whether it goes on */
static uint32_t g_fault; /* why the last call did not open one */
static uint32_t g_late;  /* why one that the game thinks it has did not open */
static uint32_t g_still; /* frames since the last tick */
static uint64_t g_opened, g_drained;
static int g_held = 1;

/* A game that stands still for so many frames records nothing: at a trap, in the timeline, or held by `sausage request`. */
enum { STILL = 120 };

static uint32_t state_of(uint32_t id) {
    SvMicStatus s;
    sausage_voice_mic_status(id, &s, 1);
    return s.state;
}

static void hold(int held) {
    g_held = held;
    sv_mic_hold(held);
}

static void make_so(void) {
    if (g_open && g_open != g_mic.id) {
        sausage_voice_mic_close(g_open);
        g_open = 0;
    }
    if (g_mic.id && !g_open && !g_mic.lost) {
        uint32_t why = sv_mic_open_as(g_mic.device, g_mic.id);
        if (why == SV_FINE) {
            g_open = g_mic.id;
            g_open_device = g_mic.device;
            g_opened += 1;
        } else {
            g_mic.lost = 1;
            g_late = why;
        }
    }
    if (g_open) sausage_voice_mic_mute(g_open, g_mic.muted);
}

/* What an instance leaves behind is told apart by when it began: whoever is gone cannot close anything any more. */
static void born_(void) {
    if (!g_born) g_before = g_mic;
    g_born = 1;
    g_mic = (Mic){ 0 };
    sv_codecs_age();
}

static void run_(uint32_t how) {
    g_still = 0;
    if (how != SAUSAGE_RUN_TAKEOVER && g_born) {
        const int undone = how == SAUSAGE_RUN_UNDONE;
        if (undone) g_mic = g_before;
        sv_codecs_keep(!undone);
        g_born = 0;
    }
    g_how = how == SAUSAGE_RUN_UNDONE ? SAUSAGE_RUN_LIVE : how;
    /* The old build's microphone goes on through a takeover, so that no word is cut in two by a reload. */
    if (g_how == SAUSAGE_RUN_TAKEOVER) return;
    if (g_how == SAUSAGE_RUN_LIVE) make_so();
    hold(g_how != SAUSAGE_RUN_LIVE);
}
static void frame_(void) {
    if (g_still < STILL && ++g_still == STILL) hold(1);
}

static uint32_t mic_devices_(SvDevice *out, size_t out_len) { return sausage_voice_mic_devices(out, out_len); }

static uint32_t mic_open_(uint32_t device) {
    g_fault = SV_FINE;
    if (g_mic.id && g_mic.device == device && !g_mic.lost && !(g_open == g_mic.id && state_of(g_open) == SV_LOST)) return g_mic.id;
    /* The one that the build before has open is this one's too, once it goes on. */
    const int same = g_open && g_open_device == device && state_of(g_open) == SV_OPEN;
    if (!same && (g_fault = sv_mic_check(device)) != SV_FINE) return 0;
    g_mic = (Mic){ .id = same ? g_open : sv_mic_next_id(), .device = device };
    if (g_how != SAUSAGE_RUN_LIVE) return g_mic.id;
    make_so();
    if (!g_mic.lost) return g_mic.id;
    g_fault = g_late;
    g_late = SV_FINE;
    g_mic = (Mic){ 0 };
    return 0;
}
static uint32_t mic_fault_(void) { return g_fault; }
static void mic_close_(uint32_t id) {
    if (!id || id != g_mic.id) return;
    g_mic = (Mic){ 0 };
    if (g_how == SAUSAGE_RUN_LIVE) make_so();
}
static void mic_mute_(uint32_t id, uint32_t muted) {
    if (!id || id != g_mic.id) return;
    g_mic.muted = muted != 0;
    if (g_how == SAUSAGE_RUN_LIVE) make_so();
}
static uint32_t mic_drain_(uint32_t id, float *out, size_t out_len) {
    if (g_how != SAUSAGE_RUN_LIVE || !id || id != g_mic.id) return 0;
    uint32_t n = sausage_voice_mic_drain(id, out, out_len);
    g_drained += n;
    return n;
}
static void mic_status_(uint32_t id, SvMicStatus *out, size_t out_len) {
    if (!out_len) return;
    *out = (SvMicStatus){ .state = SV_CLOSED };
    if (!id || id != g_mic.id) return;
    if (id == g_open) sausage_voice_mic_status(id, out, 1);
    else out->state = g_mic.lost ? SV_LOST : SV_OPEN;
    out->muted = g_mic.muted;
}

/* Copies what fits. The whole length. */
static uint64_t give(const char *text, uint8_t *out, size_t out_len) {
    size_t n = strlen(text);
    if (out_len) memcpy(out, text, n < out_len ? n : out_len);
    return n;
}

/* How much, and never what was said, nor the name of a device. */
static uint64_t view_(uint8_t *out, size_t out_len) {
    static char text[1024];
    static const char *const states[] = { "closed", "open", "lost" };
    SvCodecStats c;
    SvMicStatus m;
    sausage_voice_codec_stats(&c, 1);
    mic_status_(g_mic.id, &m, 1);
    snprintf(text, sizeof text,
        "{\"mic\":{\"state\":\"%s\",\"id\":%u,\"recording\":%s,\"muted\":%s,\"opened\":%llu,\"drained\":%llu,\"dropped\":%llu},"
        "\"encoders\":%u,\"decoders\":%u,\"encoded\":%llu,\"quiet\":%llu,\"bytes\":%llu,\"decoded\":%llu,\"recovered\":%llu,\"guessed\":%llu,\"unreadable\":%llu}",
        states[m.state], g_mic.id, g_open && !g_held && !m.muted && m.state == SV_OPEN ? "true" : "false", m.muted ? "true" : "false",
        (unsigned long long)g_opened, (unsigned long long)g_drained, (unsigned long long)m.dropped,
        c.encoders, c.decoders, (unsigned long long)c.encoded, (unsigned long long)c.quiet, (unsigned long long)c.bytes,
        (unsigned long long)c.decoded, (unsigned long long)c.recovered, (unsigned long long)c.guessed, (unsigned long long)c.unreadable);
    return give(text, out, out_len);
}

static uint64_t problem_(uint8_t *out, size_t out_len) {
    static char text[640];
    if (!g_late) return 0;
    snprintf(text, sizeof text,
        "{\"code\":\"%s\",\"severity\":\"warning\",\"path\":\"voice.Mic.open\",\"field\":\"device\",\"message\":\"the microphone did not open when the new code took over\","
        "\"expected\":\"%s\",\"actual\":\"%s\",\"fix\":\"%s; the game was told that its microphone is lost, and can open another\"}",
        g_late == SV_REFUSED ? "voice.mic_refused" : "voice.no_device", g_late == SV_REFUSED ? "leave to record" : "a device that records",
        g_late == SV_REFUSED ? "refused" : "none", g_late == SV_REFUSED ? "allow this program to use the microphone in the system's settings" : "plug one in");
    if (out_len) g_late = SV_FINE;
    return give(text, out, out_len);
}

static const SausageVoice g_voice = {
    .ext = { sizeof(SausageVoice), SAUSAGE_VOICE_ABI, frame_, view_, problem_, run_ },
    .born = born_,
    .encoder_open = sausage_voice_encoder_open, .decoder_open = sausage_voice_decoder_open,
    .codec_close = sausage_voice_codec_close, .codec_reset = sausage_voice_codec_reset,
    .encode = sausage_voice_encode, .decode = sausage_voice_decode,
    .mic_devices = mic_devices_, .mic_open = mic_open_, .mic_fault = mic_fault_, .mic_close = mic_close_,
    .mic_mute = mic_mute_, .mic_drain = mic_drain_, .mic_status = mic_status_,
};

uint64_t sausage_voice_dev_table(void) { return (uint64_t)(uintptr_t)&g_voice; }

/* --- for proofs --- */

/* What the runner does with the table. */
void sausage_voice_dev_test_run(uint32_t how) { g_voice.ext.run(how); }
void sausage_voice_dev_test_frame(void) { g_voice.ext.frame(); }
uint64_t sausage_voice_dev_test_view(uint8_t *out, size_t out_len) { return g_voice.ext.view(out, out_len); }
uint64_t sausage_voice_dev_test_problem(uint8_t *out, size_t out_len) { return g_voice.ext.problem(out, out_len); }

uint32_t sausage_voice_dev_test_pretend(const uint8_t *file, size_t file_len) { return sv_pretend(file, file_len); }
void sausage_voice_dev_test_unplug(void) { sv_unplug(); }
