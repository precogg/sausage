/* What a game library calls in the runner for packages/voice_native. The runner knows it only as a SausageExt. */
#ifndef SAUSAGE_VOICE_DEV_H
#define SAUSAGE_VOICE_DEV_H

#include "../../guest/csrc/sausage_api.h"
#include "../../voice_native/csrc/voice_native.h"

/* Raise it on any change of SausageVoice, or of a struct or a meaning in it. */
#define SAUSAGE_VOICE_ABI 1u

typedef struct SausageVoice {
    SausageExt ext;
    /* An instance of the game begins: what is opened from here on is its own. */
    void (*born)(void);
    /* As the functions of their names in voice_native.h. */
    uint32_t (*encoder_open)(const SvEncoderSpec *spec, size_t spec_len);
    uint32_t (*decoder_open)(void);
    void (*codec_close)(uint32_t id);
    void (*codec_reset)(uint32_t id);
    void (*encode)(SvEncode *jobs, size_t job_count, const float *pcm, size_t pcm_len, uint8_t *out, size_t out_len);
    void (*decode)(SvDecode *jobs, size_t job_count, const uint8_t *bytes, size_t bytes_len, float *out, size_t out_len);
    uint32_t (*mic_devices)(SvDevice *out, size_t out_len);
    uint32_t (*mic_open)(uint32_t device);
    uint32_t (*mic_fault)(void);
    void (*mic_close)(uint32_t id);
    void (*mic_mute)(uint32_t id, uint32_t muted);
    uint32_t (*mic_drain)(uint32_t id, float *out, size_t out_len);
    void (*mic_status)(uint32_t id, SvMicStatus *out, size_t out_len);
} SausageVoice;

#endif
