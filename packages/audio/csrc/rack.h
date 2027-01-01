#ifndef SAUSAGE_AUDIO_RACK_H
#define SAUSAGE_AUDIO_RACK_H

#include <stdint.h>
#include <stddef.h>

#define SA_BUSES 16
enum { SA_HIGHPASS = 1, SA_LOWPASS = 2, SA_EQ = 4, SA_DRIVE = 8, SA_DELAY = 16,
       SA_REVERB = 32, SA_COMPRESSOR = 64, SA_LIMITER = 128 };

typedef struct SaSend { uint32_t to; float gain; } SaSend;
typedef struct SaBand { float hz, db; } SaBand;
typedef struct SaDrive { float pre_db, amount, post_db, hf_keep; } SaDrive;
typedef struct SaTap { float ms, db, pan; } SaTap;
typedef struct SaDelay {
    float dry;
    uint32_t tap_count;
    SaTap taps[2];
    float feedback_ms, feedback_db, lowpass_hz; // feedback_ms = 0 disables the feedback loop
} SaDelay;
typedef struct SaReverb { float room, damping, spread, hipass_hz, predelay_ms, dry, wet; } SaReverb;
typedef struct SaCompressor {
    uint32_t by; // own slot for internal detector
    float threshold_db, ratio, attack_ms, release_ms, makeup_db;
} SaCompressor;
typedef struct SaEffects {
    uint32_t mask;
    float highpass_hz, lowpass_hz;
    uint32_t eq_count;
    SaBand eq[3];
    SaDrive drive;
    SaDelay delay;
    SaReverb reverb;
    SaCompressor compressor;
    float ceiling_db;
} SaEffects;
typedef struct SaRoute {
    uint32_t binding, parent; // stable name token, 0 for unused Aux; built-ins always active
    float trim;
    uint32_t send_count;
    SaSend sends[2];
    SaEffects effects;
    char name[64];
} SaRoute;
typedef struct SaRack { SaRoute buses[SA_BUSES]; } SaRack;
typedef struct SaMixTarget {
    float gain, lowpass_hz, sends[2], reverb_wet_scale;
    float highpass_hz, eq_db[3], reverb_room; // <= 0, 0 and < 0 leave the rack's own
} SaMixTarget;
typedef struct SaMix { SaMixTarget buses[SA_BUSES]; } SaMix;
typedef struct SaAudition { uint32_t bus, mute, solo, bypass, reset; } SaAudition;
typedef struct SaBus {
    uint32_t bus;
    float gain, peak, lowpass_hz;
    uint32_t binding, parent, send_count;
    SaSend sends[2];
    float trim, snapshot, compressor, limiter;
    uint32_t effects, bypass, clips, mute, solo, tail;
    char name[64];
} SaBus;

uint32_t sausage_audio_apply_bus_rack(uint64_t h, const SaRack *rack, size_t count);
void sausage_audio_apply_bus_mix(uint64_t h, const SaMix *mix, size_t count);
void sausage_audio_audition(uint64_t h, const SaAudition *controls, size_t count);

#endif
