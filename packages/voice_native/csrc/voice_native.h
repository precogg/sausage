/*
 * The microphone over SDL3, and speech to bytes and back with libopus, behind voice.Mic and voice.Codec (ADR 0075).
 *
 * All is mono, `float`, 48 kHz, in frames of SV_FRAME samples. An id is a number that is never used twice in a run; 0 is none,
 * and one that is not open is answered as if nothing was there. Call all of it from one thread.
 *
 * What people say is in SDL's queue of 200 ms, in the codecs' own state and in the buffers of the caller, and nowhere else:
 * nothing here logs or counts more than how much there was, and only `sausage_voice_mic_devices` gives the name of a device.
 */
#ifndef SAUSAGE_VOICE_NATIVE_H
#define SAUSAGE_VOICE_NATIVE_H

#include <stddef.h>
#include <stdint.h>

enum { SV_RATE = 48000, SV_FRAME = 960, SV_MIC_KEEPS = 9600 };
/* What Opus says a packet can need at most. */
enum { SV_MOST_PACKET = 4000 };

/* The size of each struct below, in this order, to compare with Blood's. */
void sausage_voice_layout(uint32_t *out, size_t out_len);

/* --- the codec --- */

typedef struct SvEncoderSpec {
    uint32_t bitrate_bps; /* 6000 to 128000 */
    uint32_t loss_pct;    /* 0 to 100: with 0 no frame repeats anything of the one before */
    uint32_t dtx;         /* whether a pause may give nothing */
    uint32_t fec;         /* whether a frame repeats the one before, at a lower quality */
} SvEncoderSpec;

/* One frame of `pcm`. `length` is the answer: 0 when nothing is worth sending. */
typedef struct SvEncode {
    uint32_t encoder;
    uint32_t length;
} SvEncode;

enum { SV_DECODE, SV_RECOVER };
typedef struct SvDecode {
    uint32_t decoder;
    uint32_t how;     /* SV_DECODE: that packet, or with `length` 0 a guess at one that was lost. SV_RECOVER: the frame
                       * before it, which is a guess when the packet does not repeat it */
    uint32_t offset;  /* of the packet in `bytes` */
    uint32_t length;
    uint32_t samples; /* the answer: SV_FRAME, or 0 when nobody can read it */
} SvDecode;

typedef struct SvCodecStats {
    uint32_t encoders, decoders; /* open now */
    uint64_t encoded, quiet;     /* frames, and those of them that were not worth sending */
    uint64_t bytes;              /* of all packets that were made */
    uint64_t decoded, recovered; /* packets, and lost frames that the next one had */
    uint64_t guessed, unreadable;
} SvCodecStats;

/* 0 for a number that is out of range, or no room. */
uint32_t sausage_voice_encoder_open(const SvEncoderSpec *spec, size_t spec_len);
uint32_t sausage_voice_decoder_open(void);
void sausage_voice_codec_close(uint32_t id);
/* Something new begins. */
void sausage_voice_codec_reset(uint32_t id);
/* `pcm` has the frames of all jobs one after another. `out` is cut into as many equal rooms, and packet i goes to the front of
 * room i. No packet is longer than its room. */
void sausage_voice_encode(SvEncode *jobs, size_t job_count, const float *pcm, size_t pcm_len, uint8_t *out, size_t out_len);
/* The packets are in `bytes`, wherever each job says; they came from strangers and may be anything. Frame i goes to `out` + i *
 * SV_FRAME, finite and within -1 to 1, and is left as it was when `samples` is 0. */
void sausage_voice_decode(SvDecode *jobs, size_t job_count, const uint8_t *bytes, size_t bytes_len, float *out, size_t out_len);
void sausage_voice_codec_stats(SvCodecStats *out, size_t out_len);

/* --- the microphone, of which one at most is open --- */

typedef struct SvDevice {
    uint32_t id;
    uint32_t name_len;
    uint8_t name[120];
} SvDevice;

enum { SV_CLOSED, SV_OPEN, SV_LOST };
typedef struct SvMicStatus {
    uint32_t state;
    uint32_t muted;
    uint64_t dropped; /* samples that nobody drained in time */
} SvMicStatus;

enum { SV_FINE, SV_NO_AUDIO, SV_NO_DEVICE, SV_NO_SUCH_DEVICE, SV_REFUSED };

/* Copies what fits. How many there are. */
uint32_t sausage_voice_mic_devices(SvDevice *out, size_t out_len);
/* Starts to capture. 0 is the system's default. 0 when it cannot, and `sausage_voice_mic_fault` says why. */
uint32_t sausage_voice_mic_open(uint32_t device);
uint32_t sausage_voice_mic_fault(void);
void sausage_voice_mic_close(uint32_t id);
void sausage_voice_mic_mute(uint32_t id, uint32_t muted);
uint32_t sausage_voice_mic_drain(uint32_t id, float *out, size_t out_len);
void sausage_voice_mic_status(uint32_t id, SvMicStatus *out, size_t out_len);

/* --- for packages/voice_dev, where the microphone and the codecs outlive the code that opened them --- */

/* Every codec that is open is now of the build before. */
void sv_codecs_age(void);
/* Closes those of the build before, or else the newer ones; what is left is of the build that goes on. */
void sv_codecs_keep(int newer);
/* Whether a device could be opened now: an SV_*. Opens nothing. */
uint32_t sv_mic_check(uint32_t device);
/* An id for a microphone that opens later, with `sv_mic_open_as`, which returns an SV_*. */
uint32_t sv_mic_next_id(void);
uint32_t sv_mic_open_as(uint32_t device, uint32_t id);
/* Held, it captures nothing and forgets what it had, whether or not it is muted. */
void sv_mic_hold(int held);

/* --- for tests --- */

/* Puts a file of samples, or with an empty name silence, in the place of every microphone and loudspeaker of this process,
 * above any setting of the machine. 0 when SDL took another driver, and then nothing may be opened. Call it before anything
 * else that makes or records sound. */
uint32_t sv_pretend(const uint8_t *file, size_t file_len);
/* As when the device is pulled out. */
void sv_unplug(void);

#endif
