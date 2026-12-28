#ifndef SAUSAGE_STREAMS_H
#define SAUSAGE_STREAMS_H

#include "audio.h"

#define SA_STREAMS 8
#define SA_STREAM_CAPACITY 16384u
#define SA_DECODE_CHUNK 4096u

typedef struct SaStreamDesc {
    uint32_t bus;
    float gain;
    uint32_t target_frames;
    uint64_t start_frame; // absolute mixer frame, zero for immediate
} SaStreamDesc;

typedef struct SaStreamPlayback {
    uint32_t start_frame, looping, loop_start, loop_end, crossfade_frames; // source frames
} SaStreamPlayback;

enum { STREAM_IDLE, STREAM_PRIMING, STREAM_SCHEDULED, STREAM_PLAYING, STREAM_STARVED, STREAM_STOPPING };

typedef struct SaStreamView {
    uint32_t stream, bus, state, channels, rate, capacity, target_frames, queued, free_frames, underruns;
    uint64_t consumed;
} SaStreamView;

// The decoder borrows immutable compressed bytes for its entire lifetime.
// Only the producer may advance the cursor, including when a loop wraps.
typedef struct SaDecoder SaDecoder;
// `whole` when the pages of these bytes were looked at before.
SaDecoder *sa_decoder_open(const uint8_t *bytes, size_t size, bool whole, SaStreamPlayback playback, SoundFault *why);
void sa_decoder_close(SaDecoder *decoder);
uint32_t sa_decoder_channels(const SaDecoder *decoder);
uint32_t sa_decoder_rate(const SaDecoder *decoder);
uint64_t sa_decoder_bytes(const SaDecoder *decoder);
bool sa_decoder_done(const SaDecoder *decoder);
bool sa_decoder_seek(SaDecoder *decoder, uint64_t consumed);
uint32_t sa_decoder_read(SaDecoder *decoder, float *stereo, uint32_t frames);

uint32_t sausage_audio_open_pcm_stream(uint64_t h, uint32_t channels, uint32_t rate, const SaStreamDesc *desc, size_t count);
uint32_t sausage_audio_open_ogg_stream(uint64_t h, const uint8_t *file, size_t len, uint64_t hash, const SaStreamDesc *desc, size_t count, const SaStreamPlayback *playback, size_t playback_count);
uint32_t sausage_audio_push_pcm(uint64_t h, uint32_t id, const float *samples, size_t count);
uint32_t sausage_audio_stream_room(uint64_t h, uint32_t id);
void sausage_audio_set_stream_gain(uint64_t h, uint32_t id, float gain, float seconds);
void sausage_audio_close_stream(uint64_t h, uint32_t id, float seconds, uint64_t stop_frame);
uint32_t sausage_audio_streams(uint64_t h, SaStreamView *out, size_t count);
void sausage_audio_stop_at(uint64_t h, uint32_t voice, float seconds, uint64_t stop_frame);
uint64_t sausage_audio_mix_frame(uint64_t h);
uint32_t sausage_audio_source_keys(const uint8_t *bytes, size_t len, uint64_t *out, size_t count);
void sausage_audio_retain_sources(uint64_t h, const uint64_t *keys, size_t count);
uint64_t sausage_audio_whole_size(uint64_t h, const uint8_t *bytes, size_t len);
uint64_t sausage_audio_whole(uint64_t h, const uint8_t *bytes, size_t len, uint8_t *out, size_t capacity);

#endif
