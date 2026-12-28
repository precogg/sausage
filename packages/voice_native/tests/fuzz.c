/*
 * The decoder reads what strangers send. This hands it chains of packets as a player would get them, whole, cut, changed and
 * made up, through the same shim that ships: `bun packages/voice_native/tests/fuzz.ts`.
 *
 * An input is a chain of records: one byte that says what is done, two for the length, and the packet.
 */
#include "../csrc/voice_native.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint32_t g_decoder;

/* Real packets to begin with: two kinds of sound at five bitrates, each with some that are lost and repeated. */
static void write_seeds(const char *dir) {
    static const uint32_t rates[] = { 6000, 12000, 20000, 40000, 128000 };
    for (int kind = 0; kind < 2; ++kind) for (size_t r = 0; r < sizeof rates / sizeof *rates; ++r) {
        SvEncoderSpec spec = { rates[r], 10, 1, 1 };
        uint32_t e = sausage_voice_encoder_open(&spec, 1), noise = 1;
        char path[1024];
        snprintf(path, sizeof path, "%s/seed-%d-%u", dir, kind, rates[r]);
        FILE *f = fopen(path, "wb");
        if (!e || !f) { fprintf(stderr, "cannot write %s\n", path); exit(1); }
        for (int n = 0; n < 24; ++n) {
            float pcm[SV_FRAME];
            for (int i = 0; i < SV_FRAME; ++i) {
                double t = (n * SV_FRAME + i) / (double)SV_RATE;
                noise = noise * 1664525u + 1013904223u;
                pcm[i] = kind ? (float)(noise >> 16) / 131072.0f : (float)(0.3 * pow(fmod(t * 140, 1), 8) * sin(t * 4400) + 0.2 * sin(t * 900));
                if (n > 18) pcm[i] = 0;
            }
            SvEncode job = { .encoder = e };
            uint8_t out[1275];
            sausage_voice_encode(&job, 1, pcm, SV_FRAME, out, sizeof out);
            uint8_t head[3] = { (uint8_t)(n % 5 == 4 ? 1 : 0), (uint8_t)(job.length & 255), (uint8_t)(job.length >> 8) };
            fwrite(head, 1, 3, f);
            fwrite(out, 1, job.length, f);
        }
        fclose(f);
        sausage_voice_codec_close(e);
    }
}

int LLVMFuzzerInitialize(int *argc, char ***argv) {
    const char *dir = (*argv)[*argc - 1];
    if (*argc > 1 && dir[0] != '-') write_seeds(dir);
    g_decoder = sausage_voice_decoder_open();
    return 0;
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
    sausage_voice_codec_reset(g_decoder);
    for (int packets = 0; size >= 3 && packets < 64; ++packets) {
        uint32_t what = data[0], length = data[1] | (uint32_t)data[2] << 8;
        data += 3;
        size -= 3;
        if (length > size) length = (uint32_t)size;
        /* On the heap with nothing to spare on either side, so that one byte too far is seen. */
        uint8_t *bytes = malloc(length ? length : 1);
        float *out = malloc(SV_FRAME * sizeof(float));
        if (length) memcpy(bytes, data, length);
        for (int i = 0; i < SV_FRAME; ++i) out[i] = 7.0f;
        SvDecode job = { .decoder = g_decoder, .how = what & 1, .length = length };
        /* Now and then the job lies about the place. */
        if ((what & 0x70) == 0x70) job.offset = what * 0x01010101u;
        sausage_voice_decode(&job, 1, bytes, length, out, SV_FRAME);
        if (job.samples != 0 && job.samples != SV_FRAME) abort();
        for (int i = 0; i < SV_FRAME; ++i) if (job.samples ? !(fabsf(out[i]) <= 1.0f) : out[i] != 7.0f) abort();
        free(bytes);
        free(out);
        if ((what & 0x0E) == 0x0E) sausage_voice_codec_reset(g_decoder);
        data += length;
        size -= length;
    }
    return 0;
}
