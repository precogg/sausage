/*
 * A mixer over an SDL3 audio stream, or without a device. Structs named here are the `@repr(C)` ones of the same shape in
 * packages/platform and src/ffi.blood.
 *
 * One thread, the game's, calls every function below. SDL's audio thread runs only `mix`, which takes orders from a ring
 * without locks and answers through atomics.
 */
#ifndef SAUSAGE_AUDIO_H
#define SAUSAGE_AUDIO_H

#include <stdatomic.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define SA_RATE 48000u
#define SA_VOICES 64
#include "rack.h"
#define SA_LISTENERS 4

typedef struct SaCue { // platform.AudioCue
    uint32_t sound, bus;
    float gain, pitch, pan;
    uint32_t looping;
    int32_t priority;
    float fade_in;
    float x, y, z, near_by, far_off;
    uint64_t start_frame; // absolute mixer frame, zero for immediate
} SaCue;

typedef struct SaChange { // platform.VoiceChange
    uint32_t voice, flags;
    float gain, seconds, pitch, pan, x, y, z;
} SaChange;

enum { SET_GAIN = 1, SET_PITCH = 2, SET_PAN = 4, SET_POS = 8 };

typedef struct SaListener { // platform.Listener
    float x, y, z, right_x, right_y, right_z;
} SaListener;

typedef struct SaStats { // audio.MixerStats
    uint64_t sound_bytes, frames;
    uint32_t voices, max_voices, sounds;
    uint32_t played, stolen, dropped, refused, stalled;
    uint32_t callbacks, worst_us, limited;
    uint32_t worst_bus_us, underruns, late_events;
    uint64_t stream_bytes, decoder_bytes;
} SaStats;

typedef struct SaVoice { // audio.VoiceView
    uint32_t voice, sound, bus, looping, stopping;
    int32_t priority;
    float gain, pitch, left, right, at, seconds;
} SaVoice;

/*
 * A loaded sound: interleaved frames of int16_t, or of float when `is_float`. It never changes. `users` counts the orders and
 * voices that point to it: the game's thread adds one with each START, the audio thread takes it off when the voice is over,
 * and a sound that was replaced or unloaded is freed once there are none.
 */
typedef struct Sound {
    void *data;
    uint64_t frames;
    uint32_t channels, rate;
    bool is_float;
    uint64_t hash, source_bytes;
    atomic_uint users;
} Sound;

/* Why a file was refused. */
typedef struct SoundFault {
    const char *code, *message, *expected, *fix;
    char actual[64];
} SoundFault;

/* Fills `out`, whose data is malloc'd; or `why`, and returns false. */
bool sa_decode(const uint8_t *file, size_t len, Sound *out, SoundFault *why);
bool sa_take_samples(const float *samples, size_t count, uint32_t channels, uint32_t rate, Sound *out, SoundFault *why);

#endif
