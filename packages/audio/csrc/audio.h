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
    float x, y, z, near_by, far_off, lowpass_hz; // lowpass_hz <= 0: not filtered
    uint64_t start_frame; // absolute mixer frame, zero for immediate
} SaCue;

typedef struct SaChange { // platform.VoiceChange
    uint32_t voice, flags;
    float gain, seconds, pitch, pan, x, y, z, lowpass_hz;
} SaChange;

enum { SET_GAIN = 1, SET_PITCH = 2, SET_PAN = 4, SET_POS = 8, SET_LOWPASS = 16 };

typedef struct SaListener { // platform.Listener
    float x, y, z, right_x, right_y, right_z;
} SaListener;

typedef struct SaStats { // audio.MixerStats
    uint64_t sound_bytes, frames;
    uint32_t voices, max_voices, sounds;
    uint32_t played, stolen, dropped, refused, stalled;
    uint32_t callbacks, worst_us, limited;
    uint32_t worst_bus_us, underruns, late_events;
    uint32_t decoded; // files that sausage_audio_load decoded itself, while the game waited
    uint64_t stream_bytes, decoder_bytes;
} SaStats;

typedef struct SaVoice { // audio.VoiceView
    uint32_t voice, sound, bus, looping, stopping;
    int32_t priority;
    float gain, pitch, left, right, at, seconds, lowpass_hz;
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
    uint64_t hash, source_bytes, print; // of the file: what its caller says, its length, and sa_print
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

/*
 * What tells files apart that somebody made to look the same. The hash that callers give is an XXH64, and anybody can make two files
 * that have the same one: a mod could so take the place of a sound of the game, or be given one (ADR 0089). This is a polynomial over
 * the file at a point that each run of the program draws anew, so that nobody can know ahead what collides. Not for a file on disk.
 */
uint64_t sa_print(const uint8_t *file, size_t len);

/*
 * Decoding ahead (ADR 0027). Any thread decodes a file and leaves the result here under the file's hash, length and print, the hash
 * being the one that sausage_audio_load gets. The first mixer that loads the same bytes takes the samples as they are, without
 * a copy, or is told the same fault. Nothing here belongs to a mixer, so either may end first.
 */

/* Its number, 0 when there is no memory. `held` becomes the bytes of its samples. */
uint64_t sausage_audio_prepare(const uint8_t *file, size_t len, uint64_t hash, uint64_t *held, size_t held_count);
/* Ends it, and frees the samples if no mixer took them. Once for each number; 0 does nothing. */
void sausage_audio_drop(uint64_t prepared);
/* Whether there is one for this file. Then `ok` says whether `out` or `why` is filled. */
bool sa_take_prepared(uint64_t hash, uint64_t len, uint64_t print, bool *ok, Sound *out, SoundFault *why);

/*
 * Whether a file can be streamed. Any thread may ask. Of one that can, the last CHECKED files are remembered, by hash, length
 * and print: opening it then skips what takes long, which is to look at every page. Of another `why` says what is wrong, ending in 0.
 */
uint32_t sausage_audio_check_stream(const uint8_t *file, size_t len, uint64_t hash, char *why, size_t why_len);
/* What names a file in a save. 0 when the file is not among those remembered. */
uint64_t sa_checked_key(uint64_t hash, uint64_t len, uint64_t print);
uint64_t sa_source_key(const uint8_t *file, size_t len);

/* These for a loader of another package, which gets this table's address from the program that has both. The loader's own
 * SgSoundDecoder in packages/sdl3/csrc/loader.h has the same shape. */
typedef struct SaDecoderTable {
    uint64_t size; // of this struct
    uint64_t (*prepare)(const uint8_t *file, size_t len, uint64_t hash, uint64_t *held, size_t held_count);
    void (*drop)(uint64_t prepared);
    uint32_t (*check_stream)(const uint8_t *file, size_t len, uint64_t hash, char *why, size_t why_len);
} SaDecoderTable;
uint64_t sausage_audio_decoder(void);

#endif
