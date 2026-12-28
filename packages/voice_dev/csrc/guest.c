/* The game library's side: its own copy of the table's address, and one call through it per function. */
#include "voice_dev.h"

static const SausageVoice *g;

uint32_t sausage_voice_dev_abi(void) { return SAUSAGE_VOICE_ABI; }

/* 0 when there is no table, or it is not the one this library was compiled for. Each instance of the game binds once. */
uint32_t sausage_voice_dev_bind(uint64_t table) {
    const SausageVoice *t = (const SausageVoice *)(uintptr_t)table;
    if (!t || t->ext.size != sizeof *t || t->ext.abi != SAUSAGE_VOICE_ABI) return 0;
    g = t;
    g->born();
    return 1;
}

uint32_t sausage_voice_dev_encoder_open(const SvEncoderSpec *spec, size_t spec_len) { return g->encoder_open(spec, spec_len); }
uint32_t sausage_voice_dev_decoder_open(void) { return g->decoder_open(); }
void sausage_voice_dev_codec_close(uint32_t id) { g->codec_close(id); }
void sausage_voice_dev_codec_reset(uint32_t id) { g->codec_reset(id); }
void sausage_voice_dev_encode(SvEncode *jobs, size_t n, const float *pcm, size_t pcm_len, uint8_t *out, size_t out_len) { g->encode(jobs, n, pcm, pcm_len, out, out_len); }
void sausage_voice_dev_decode(SvDecode *jobs, size_t n, const uint8_t *bytes, size_t bytes_len, float *out, size_t out_len) { g->decode(jobs, n, bytes, bytes_len, out, out_len); }
uint32_t sausage_voice_dev_mic_devices(SvDevice *out, size_t out_len) { return g->mic_devices(out, out_len); }
uint32_t sausage_voice_dev_mic_open(uint32_t device) { return g->mic_open(device); }
uint32_t sausage_voice_dev_mic_fault(void) { return g->mic_fault(); }
void sausage_voice_dev_mic_close(uint32_t id) { g->mic_close(id); }
void sausage_voice_dev_mic_mute(uint32_t id, uint32_t muted) { g->mic_mute(id, muted); }
uint32_t sausage_voice_dev_mic_drain(uint32_t id, float *out, size_t out_len) { return g->mic_drain(id, out, out_len); }
void sausage_voice_dev_mic_status(uint32_t id, SvMicStatus *out, size_t out_len) { g->mic_status(id, out, out_len); }
