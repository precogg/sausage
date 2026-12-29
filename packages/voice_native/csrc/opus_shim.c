/* Speech to bytes and back with libopus. After a codec is open nothing here uses the heap. */
#include "voice_native.h"
#include <math.h>
#include <opus/opus.h>
#include <string.h>

/* 32 voices and an encoder are the most of a session, and under `sausage dev` a build on trial has as many again. */
enum { MOST = 128 };
enum { FREE, ENCODER, DECODER };
typedef struct Codec {
    uint32_t id, kind, old;
    union { OpusEncoder *encoder; OpusDecoder *decoder; } as;
    float clip; /* where the last frame left off that was turned down */
} Codec;
static Codec g_codecs[MOST];
static uint32_t g_last;
static SvCodecStats g_stats;

static Codec *find(uint32_t id, uint32_t kind) {
    for (uint32_t i = 0; id && i < MOST; ++i) if (g_codecs[i].id == id && (kind == FREE || g_codecs[i].kind == kind)) return &g_codecs[i];
    return NULL;
}
static Codec *room(void) {
    for (uint32_t i = 0; i < MOST; ++i) if (g_codecs[i].kind == FREE) return &g_codecs[i];
    return NULL;
}
static uint32_t keep(Codec *c, uint32_t kind) {
    c->kind = kind;
    c->id = ++g_last;
    return c->id;
}
static void drop(Codec *c) {
    if (c->kind == ENCODER) opus_encoder_destroy(c->as.encoder);
    if (c->kind == DECODER) opus_decoder_destroy(c->as.decoder);
    *c = (Codec){ 0 };
}

uint32_t sausage_voice_encoder_open(const SvEncoderSpec *spec, size_t spec_len) {
    if (!spec_len || spec->bitrate_bps < 6000 || spec->bitrate_bps > 128000 || spec->loss_pct > 100) return 0;
    Codec *c = room();
    if (!c) return 0;
    int error = OPUS_OK;
    OpusEncoder *e = opus_encoder_create(SV_RATE, 1, OPUS_APPLICATION_VOIP, &error);
    if (!e || error != OPUS_OK) return 0;
    /* These outlive OPUS_RESET_STATE. Without a share of loss there is no FEC. */
    if (opus_encoder_ctl(e, OPUS_SET_BITRATE((opus_int32)spec->bitrate_bps)) != OPUS_OK
        || opus_encoder_ctl(e, OPUS_SET_DTX(spec->dtx != 0)) != OPUS_OK
        || opus_encoder_ctl(e, OPUS_SET_INBAND_FEC(spec->fec != 0)) != OPUS_OK
        || opus_encoder_ctl(e, OPUS_SET_PACKET_LOSS_PERC((opus_int32)spec->loss_pct)) != OPUS_OK) {
        opus_encoder_destroy(e);
        return 0;
    }
    c->as.encoder = e;
    return keep(c, ENCODER);
}

uint32_t sausage_voice_decoder_open(void) {
    Codec *c = room();
    if (!c) return 0;
    int error = OPUS_OK;
    OpusDecoder *d = opus_decoder_create(SV_RATE, 1, &error);
    if (!d || error != OPUS_OK) return 0;
    c->as.decoder = d;
    return keep(c, DECODER);
}

void sausage_voice_codec_close(uint32_t id) {
    Codec *c = find(id, FREE);
    if (c) drop(c);
}

void sausage_voice_codec_reset(uint32_t id) {
    Codec *c = find(id, FREE);
    if (!c) return;
    if (c->kind == ENCODER) opus_encoder_ctl(c->as.encoder, OPUS_RESET_STATE);
    else opus_decoder_ctl(c->as.decoder, OPUS_RESET_STATE);
    c->clip = 0.0f;
}

/* Not every number is a sound. */
static float tame(float x) { return isfinite(x) ? (x > 1.0f ? 1.0f : x < -1.0f ? -1.0f : x) : 0.0f; }

void sausage_voice_encode(SvEncode *jobs, size_t job_count, const float *pcm, size_t pcm_len, uint8_t *out, size_t out_len) {
    const size_t space = job_count ? out_len / job_count : 0;
    const opus_int32 most = (opus_int32)(space < SV_MOST_PACKET ? space : SV_MOST_PACKET);
    for (size_t i = 0; i < job_count; ++i) {
        jobs[i].length = 0;
        Codec *c = find(jobs[i].encoder, ENCODER);
        if (!c || pcm_len / SV_FRAME <= i || most < 3) continue;
        float frame[SV_FRAME];
        for (size_t k = 0; k < SV_FRAME; ++k) frame[k] = tame(pcm[i * SV_FRAME + k]);
        opus_int32 n = opus_encode_float(c->as.encoder, frame, SV_FRAME, out + i * space, most);
        g_stats.encoded += 1;
        /* One of two bytes or fewer has nothing but how long it is: that need not be sent. */
        if (n > 2) {
            jobs[i].length = (uint32_t)n;
            g_stats.bytes += (uint64_t)n;
        } else {
            g_stats.quiet += 1;
        }
    }
}

/* One frame into `out`: from `packet`, or with `fec` the one before it, or a guess when there is none. */
static int decode(Codec *c, const uint8_t *packet, opus_int32 length, int fec, float *out) {
    float frame[SV_FRAME];
    if (opus_decode_float(c->as.decoder, packet, length, frame, SV_FRAME, fec) != SV_FRAME) return 0;
    for (size_t k = 0; k < SV_FRAME; ++k) if (!isfinite(frame[k])) frame[k] = 0.0f;
    /* Speech at full loudness comes out a little beyond 1: rounded off, and not cut. */
    opus_pcm_soft_clip(frame, SV_FRAME, 1, &c->clip);
    for (size_t k = 0; k < SV_FRAME; ++k) out[k] = tame(frame[k]);
    return 1;
}

/* The answer to one job, and what became of it. */
static uint64_t *answer(Codec *c, const SvDecode *j, const uint8_t *packet, float *out) {
    const opus_int32 length = (opus_int32)j->length;
    if (!packet) return decode(c, NULL, 0, 0, out) ? &g_stats.guessed : &g_stats.unreadable;
    /* One for another length than a frame is turned down before it can change what the decoder remembers. */
    const int fits = opus_packet_get_nb_samples(packet, length, SV_RATE) == SV_FRAME;
    if (j->how != SV_RECOVER) return fits && decode(c, packet, length, 0, out) ? &g_stats.decoded : &g_stats.unreadable;
    const int repeats = fits && opus_packet_has_lbrr(packet, length) == 1;
    if (fits && decode(c, packet, length, 1, out)) return repeats ? &g_stats.recovered : &g_stats.guessed;
    return decode(c, NULL, 0, 0, out) ? &g_stats.guessed : &g_stats.unreadable;
}

void sausage_voice_decode(SvDecode *jobs, size_t job_count, const uint8_t *bytes, size_t bytes_len, float *out, size_t out_len) {
    for (size_t i = 0; i < job_count; ++i) {
        SvDecode *j = &jobs[i];
        j->samples = 0;
        Codec *c = find(j->decoder, DECODER);
        if (!c || out_len / SV_FRAME <= i) continue;
        if (j->length > SV_MOST_PACKET || j->length > bytes_len || j->offset > bytes_len - j->length) {
            g_stats.unreadable += 1;
            continue;
        }
        uint64_t *what = answer(c, j, j->length ? bytes + j->offset : NULL, out + i * SV_FRAME);
        *what += 1;
        if (what != &g_stats.unreadable) j->samples = SV_FRAME;
    }
}

void sausage_voice_codec_stats(SvCodecStats *out, size_t out_len) {
    if (!out_len) return;
    *out = g_stats;
    for (uint32_t i = 0; i < MOST; ++i) {
        out->encoders += g_codecs[i].kind == ENCODER;
        out->decoders += g_codecs[i].kind == DECODER;
    }
}

void sausage_voice_layout(uint32_t *out, size_t out_len) {
    const uint32_t sizes[] = { sizeof(SvEncoderSpec), sizeof(SvEncode), sizeof(SvDecode), sizeof(SvCodecStats), sizeof(SvDevice), sizeof(SvMicStatus) };
    for (size_t i = 0; i < out_len && i < sizeof sizes / sizeof *sizes; ++i) out[i] = sizes[i];
}

void sv_codecs_age(void) {
    for (uint32_t i = 0; i < MOST; ++i) g_codecs[i].old = g_codecs[i].kind != FREE;
}
void sv_codecs_keep(int newer) {
    for (uint32_t i = 0; i < MOST; ++i) {
        if (g_codecs[i].kind != FREE && (g_codecs[i].old != 0) == (newer != 0)) drop(&g_codecs[i]);
        g_codecs[i].old = 0;
    }
}
