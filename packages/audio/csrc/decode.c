/* Sound files to samples. WAV is read here; stb_vorbis reads OGG, after every page's checksum was found right. */
#ifdef _WIN32
#define _CRT_RAND_S // for rand_s, before anything brings stdlib.h
#endif
#include "streams.h"
#include <SDL3/SDL_timer.h>

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifndef _WIN32
#include <sys/random.h>
#include <unistd.h>
#endif

#if !__has_include("stb_vorbis.c")
#error "native dependencies are not built: run bun tools/build_deps.ts"
#endif
#define STB_VORBIS_NO_STDIO
#define STB_VORBIS_NO_PUSHDATA_API
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wall"
#pragma GCC diagnostic ignored "-Wextra"
#include "stb_vorbis.c"
#undef L
#undef C
#undef R
#pragma GCC diagnostic pop

#define MIN_RATE 4000u
#define MAX_RATE 192000u
#define MAX_SECONDS 3600u
/* 36 dB over full scale. Anything louder is not sound but broken data. */
#define MAX_SAMPLE 64.0f

static bool refuse(SoundFault *why, const char *code, const char *message, const char *expected, const char *fix) {
    why->code = code;
    why->message = message;
    why->expected = expected;
    why->fix = fix;
    return false;
}

static bool damaged(SoundFault *why, const char *message, const char *expected) {
    return refuse(why, "sound.damaged", message, expected, "export the file again");
}

static bool shape(Sound *s, uint32_t channels, uint32_t rate, uint64_t frames, SoundFault *why) {
    if (channels < 1 || channels > 2) {
        snprintf(why->actual, sizeof why->actual, "%u channels", channels);
        return refuse(why, "sound.bad_format", "the sound has too many or no channels", "1 or 2 channels", "mix it down to stereo or mono");
    }
    if (rate < MIN_RATE || rate > MAX_RATE) {
        snprintf(why->actual, sizeof why->actual, "%u Hz", rate);
        return refuse(why, "sound.bad_format", "the sample rate is out of range", "4000 to 192000 Hz", "export it at 48000 Hz");
    }
    if (frames == 0) return refuse(why, "sound.empty", "the sound has no samples", "at least one", "export the file again");
    if (frames > (uint64_t)MAX_SECONDS * rate) {
        snprintf(why->actual, sizeof why->actual, "%llu s", (unsigned long long)(frames / rate));
        return refuse(why, "sound.too_long", "the sound is too long to hold in memory", "at most an hour", "cut it into parts");
    }
    s->channels = channels;
    s->rate = rate;
    s->frames = frames;
    return true;
}

static bool room(Sound *s, bool is_float, SoundFault *why) {
    s->is_float = is_float;
    s->data = malloc(s->frames * s->channels * (is_float ? sizeof(float) : sizeof(int16_t)));
    if (s->data) return true;
    return refuse(why, "sound.no_memory", "there is no memory left for the sound", "", "load fewer or shorter sounds");
}

static bool check_samples(Sound *s, SoundFault *why) {
    const float *v = s->data;
    for (uint64_t i = 0; i < s->frames * s->channels; ++i) {
        if (fabsf(v[i]) <= MAX_SAMPLE) continue; // also false for NaN
        snprintf(why->actual, sizeof why->actual, "%g at sample %llu", (double)v[i], (unsigned long long)i);
        free(s->data);
        s->data = NULL;
        return refuse(why, "sound.bad_sample", "a sample is not a number, or far too loud", "-1 to 1", "check what computed the samples");
    }
    return true;
}

bool sa_take_samples(const float *samples, size_t count, uint32_t channels, uint32_t rate, Sound *out, SoundFault *why) {
    if (!shape(out, channels, rate, channels ? count / channels : 0, why)) return false;
    if (count % channels) {
        snprintf(why->actual, sizeof why->actual, "%zu samples", count);
        return refuse(why, "sound.bad_format", "the last frame lacks a sample", "two samples for each stereo frame", "pass whole frames");
    }
    if (!room(out, true, why)) return false;
    memcpy(out->data, samples, count * sizeof(float));
    return check_samples(out, why);
}

// --- WAV ---

static uint16_t u16le(const uint8_t *p) { return (uint16_t)(p[0] | p[1] << 8); }
static uint32_t u32le(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }

static bool wav(const uint8_t *file, size_t len, Sound *out, SoundFault *why) {
    uint32_t tag = 0, channels = 0, rate = 0, align = 0, bits = 0;
    const uint8_t *data = NULL;
    size_t bytes = 0;
    for (size_t at = 12; !data;) {
        if (len - at < 8) return damaged(why, "the WAV file ends before its samples", "a data chunk");
        const uint8_t *chunk = file + at, *body = chunk + 8;
        size_t size = u32le(chunk + 4), left = len - at - 8;
        bool is_data = memcmp(chunk, "data", 4) == 0;
        // What a program writes that could not go back to fill in the size.
        if (is_data && size == 0xFFFFFFFFu) size = left;
        if (size > left) {
            snprintf(why->actual, sizeof why->actual, "%zu of %zu bytes", left, size);
            return damaged(why, "the WAV file is cut off", "the size its header promises");
        }
        if (is_data) {
            if (!bits) return damaged(why, "the WAV file does not say what its samples are", "a fmt chunk before the data");
            data = body;
            bytes = size;
        } else if (memcmp(chunk, "fmt ", 4) == 0) {
            if (size < 16) return damaged(why, "the WAV file's fmt chunk is too short", "16 bytes or more");
            tag = u16le(body);
            channels = u16le(body + 2);
            rate = u32le(body + 4);
            align = u16le(body + 12);
            bits = u16le(body + 14);
            if (tag == 0xFFFE && size >= 26) tag = u16le(body + 24); // WAVE_FORMAT_EXTENSIBLE
        }
        at += 8 + size;
        if (size & 1 && at < len) at += 1;
    }
    bool is_int = tag == 1 && (bits == 8 || bits == 16 || bits == 24 || bits == 32);
    if (!is_int && !(tag == 3 && (bits == 32 || bits == 64))) {
        snprintf(why->actual, sizeof why->actual, "encoding %u with %u bits", tag, bits);
        return refuse(why, "sound.bad_format", "this kind of WAV is not supported", "8, 16, 24 or 32 bit PCM, or float", "export it as 16-bit PCM");
    }
    if (!shape(out, channels, rate, bytes / (bits / 8) / (channels ? channels : 1), why)) return false;
    if (align != channels * bits / 8) return damaged(why, "the WAV file's header contradicts itself", "a frame as large as its samples");
    if (!room(out, bits > 16, why)) return false;

    size_t n = out->frames * channels;
    int16_t *s = out->data;
    float *f = out->data;
    for (size_t i = 0; i < n; ++i) {
        const uint8_t *p = data + i * (bits / 8);
        if (bits == 8) s[i] = (int16_t)((p[0] - 128) * 256);
        else if (bits == 16) s[i] = (int16_t)u16le(p);
        else if (bits == 24) f[i] = (float)(int32_t)((uint32_t)p[0] << 8 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 24) / 2147483648.0f;
        else if (bits == 64) {
            double d;
            memcpy(&d, p, 8);
            f[i] = (float)d;
        } else if (tag == 3) memcpy(&f[i], p, 4);
        else f[i] = (float)(int32_t)u32le(p) / 2147483648.0f;
    }
    return bits <= 16 || check_samples(out, why);
}

// --- OGG ---

static _Thread_local uint32_t g_ogg_crc[256];

static uint32_t page_crc(const uint8_t *page, size_t len) {
    if (!g_ogg_crc[1]) {
        for (uint32_t i = 0; i < 256; ++i) {
            uint32_t c = i << 24;
            for (int k = 0; k < 8; ++k) c = c << 1 ^ (c & 0x80000000u ? 0x04c11db7u : 0);
            g_ogg_crc[i] = c;
        }
    }
    uint32_t crc = 0;
    for (size_t i = 0; i < len; ++i) {
        uint8_t b = i >= 22 && i < 26 ? 0 : page[i]; // the checksum itself counts as zero
        crc = crc << 8 ^ g_ogg_crc[(crc >> 24 ^ b) & 0xFF];
    }
    return crc;
}

/* stb_vorbis plays on past damage, so it is looked for first. */
static bool whole_ogg(const uint8_t *file, size_t len, SoundFault *why) {
    bool ended = false;
    for (size_t at = 0; at < len;) {
        const uint8_t *page = file + at;
        size_t left = len - at, size = 27;
        if (left < 27) return damaged(why, "the OGG file is cut off", "whole pages");
        if (memcmp(page, "OggS", 4) != 0) return damaged(why, "the OGG file has other bytes between its pages", "a page");
        size += page[26];
        if (left < size) return damaged(why, "the OGG file is cut off", "whole pages");
        for (int i = 0; i < page[26]; ++i) size += page[27 + i];
        if (left < size) return damaged(why, "the OGG file is cut off", "whole pages");
        if (page_crc(page, size) != u32le(page + 22)) {
            snprintf(why->actual, sizeof why->actual, "a wrong one at byte %zu", at);
            return damaged(why, "the OGG file has changed since it was written", "right checksums");
        }
        ended = page[5] & 4;
        at += size;
    }
    return ended || damaged(why, "the OGG file lacks its end", "a last page marked as such");
}

/* stb_vorbis reinitializes its global page CRC table on *each* open.
 * Page searches (length and seek) read it. Serialise just these cold
 * operations across all mixers. Neither the callback nor sequential reads
 * ever take this guard. */
static atomic_flag page_search = ATOMIC_FLAG_INIT;

static void pages_begin(void) {
    while (atomic_flag_test_and_set_explicit(&page_search, memory_order_acquire)) SDL_Delay(1);
}

static void pages_end(void) { atomic_flag_clear_explicit(&page_search, memory_order_release); }

// `whole` when its pages were looked at before.
static stb_vorbis *vorbis_open(const uint8_t *file, size_t len, bool whole, Sound *out, SoundFault *why) {
    if (!whole && !whole_ogg(file, len, why)) return NULL;
    int error = 0;
    pages_begin();
    stb_vorbis *v = len <= INT32_MAX ? stb_vorbis_open_memory(file, (int)len, &error, NULL) : NULL;
    uint32_t frames = v ? stb_vorbis_stream_length_in_samples(v) : 0;
    pages_end();
    if (!v) {
        snprintf(why->actual, sizeof why->actual, "decoder error %d", error);
        refuse(why, "sound.bad_format", "the OGG file does not hold Vorbis", "Vorbis; Opus and FLAC are not supported", "export it as OGG Vorbis");
        return NULL;
    }
    stb_vorbis_info info = stb_vorbis_get_info(v);
    if (shape(out, (uint32_t)info.channels, info.sample_rate, frames, why)) return v;
    stb_vorbis_close(v);
    return NULL;
}

static bool ogg(const uint8_t *file, size_t len, Sound *out, SoundFault *why) {
    stb_vorbis *v = vorbis_open(file, len, false, out, why);
    if (!v) return false;
    bool ok = room(out, false, why);
    if (ok) {
        uint64_t got = 0;
        while (got < out->frames) {
            uint64_t want = (out->frames - got) * out->channels;
            int n = stb_vorbis_get_samples_short_interleaved(v, (int)out->channels, (short *)out->data + got * out->channels, want > 1 << 20 ? 1 << 20 : (int)want);
            if (n <= 0) break;
            got += (uint64_t)n;
        }
        if (got < out->frames) {
            snprintf(why->actual, sizeof why->actual, "%llu of %llu frames", (unsigned long long)got, (unsigned long long)out->frames);
            free(out->data);
            out->data = NULL;
            ok = damaged(why, "the OGG file decodes to less than it promises", "every frame");
        }
    }
    stb_vorbis_close(v);
    return ok;
}

bool sa_decode(const uint8_t *file, size_t len, Sound *out, SoundFault *why) {
    if (len >= 12 && memcmp(file, "RIFF", 4) == 0 && memcmp(file + 8, "WAVE", 4) == 0) return wav(file, len, out, why);
    if (len >= 4 && memcmp(file, "OggS", 4) == 0) return ogg(file, len, out, why);
    const char *looks = len == 0 ? "no bytes" : "an unknown file";
    if (len >= 4 && memcmp(file, "fLaC", 4) == 0) looks = "FLAC";
    else if (len >= 3 && (memcmp(file, "ID3", 3) == 0 || (file[0] == 0xFF && (file[1] & 0xE6) == 0xE2))) looks = "MP3";
    snprintf(why->actual, sizeof why->actual, "%s", looks);
    return refuse(why, "sound.bad_format", "this is not a sound file the engine reads", "WAV or OGG Vorbis", "convert it, for example: ffmpeg -i IN -c:a libvorbis OUT.ogg");
}

// --- which file it is ---

#define PRIME ((1ull << 61) - 1)

static uint64_t draw(void) {
    uint64_t x = 0;
#ifdef _WIN32
    unsigned low = 0, high = 0;
    if (rand_s(&low) == 0 && rand_s(&high) == 0) x = (uint64_t)high << 32 | low;
#else
    if (getentropy(&x, sizeof x) != 0) x = 0;
#endif
    // Without a source of chance there is still where the program lies, and when it began.
    if (!x) x = (uint64_t)(uintptr_t)&x * 0x9e3779b97f4a7c15u ^ SDL_GetPerformanceCounter() * 0xe7037ed1a0b428dbu;
    return x % (PRIME - 2) + 2;
}

static uint64_t times(uint64_t a, uint64_t b) {
    const unsigned __int128 wide = (unsigned __int128)a * b;
    const uint64_t sum = (uint64_t)(wide & PRIME) + (uint64_t)(wide >> 61);
    return sum >= PRIME ? sum - PRIME : sum;
}

uint64_t sa_print(const uint8_t *file, size_t len) {
    static _Atomic uint64_t point;
    uint64_t at = atomic_load(&point);
    if (!at) {
        uint64_t mine = draw();
        at = atomic_compare_exchange_strong(&point, &at, mine) ? mine : at;
    }
    // Seven bytes at a time are always less than the prime. The length goes first, so that zeros at the end count.
    uint64_t sum = (uint64_t)len % PRIME;
    for (size_t i = 0; i < len; i += 7) {
        uint8_t word[8] = { 0 };
        memcpy(word, file + i, len - i < 7 ? len - i : 7);
        uint64_t x;
        memcpy(&x, word, 8);
        sum = times(sum, at) + x;
        if (sum >= PRIME) sum -= PRIME;
    }
    return sum;
}

// --- decoded ahead ---

typedef struct Prepared {
    struct Prepared *next;
    uint64_t hash, len, print;
    bool taken, ok;
    Sound sound;
    SoundFault why;
} Prepared;

static atomic_flag prepared_lock = ATOMIC_FLAG_INIT; // for a walk along the list, never while something is decoded or freed
static Prepared *prepared;

static void list_begin(void) {
    while (atomic_flag_test_and_set_explicit(&prepared_lock, memory_order_acquire)) SDL_Delay(0);
}
static void list_end(void) { atomic_flag_clear_explicit(&prepared_lock, memory_order_release); }

uint64_t sausage_audio_prepare(const uint8_t *file, size_t len, uint64_t hash, uint64_t *held, size_t held_count) {
    Prepared *p = calloc(1, sizeof *p);
    if (!p) return 0;
    p->hash = hash;
    p->len = len;
    p->print = sa_print(file, len);
    p->ok = sa_decode(file, len, &p->sound, &p->why);
    if (held_count) *held = p->ok ? p->sound.frames * p->sound.channels * (p->sound.is_float ? sizeof(float) : sizeof(int16_t)) : 0;
    list_begin();
    p->next = prepared;
    prepared = p;
    list_end();
    return (uint64_t)(uintptr_t)p;
}

void sausage_audio_drop(uint64_t number) {
    Prepared *p = (Prepared *)(uintptr_t)number;
    if (!p) return;
    list_begin();
    Prepared **at = &prepared;
    while (*at && *at != p) at = &(*at)->next;
    if (*at) *at = p->next;
    list_end();
    if (p->ok && !p->taken) free(p->sound.data);
    free(p);
}

bool sa_take_prepared(uint64_t hash, uint64_t len, uint64_t print, bool *ok, Sound *out, SoundFault *why) {
    list_begin();
    Prepared *p = prepared;
    while (p && (p->taken || p->hash != hash || p->len != len || p->print != print)) p = p->next;
    if (p) {
        *ok = p->ok;
        *why = p->why;
        if (p->ok) *out = p->sound;
        p->taken = p->ok; // a fault may be told again
    }
    list_end();
    return p != NULL;
}

// --- streams checked ahead ---

#define CHECKED 64
static struct { uint64_t hash, len, print, key; } checked[CHECKED]; // under prepared_lock
static uint32_t checked_next;

// Compact rewind saves share pinned versions until the host expires their
// last checkpoint. A portable take instead carries its own compressed bytes.
uint64_t sa_source_key(const uint8_t *file, size_t len) {
    uint64_t key = 14695981039346656037ull;
    for (size_t i = 0; i < len; ++i) key = (key ^ file[i]) * 1099511628211ull;
    return key ? key : 1;
}

uint64_t sa_checked_key(uint64_t hash, uint64_t len, uint64_t print) {
    uint64_t key = 0;
    list_begin();
    for (int i = 0; i < CHECKED && !key; ++i) if (checked[i].key && checked[i].hash == hash && checked[i].len == len && checked[i].print == print) key = checked[i].key;
    list_end();
    return key;
}

// The rest is found when it is opened.
static bool begins_as_ogg(const uint8_t *file, size_t len, SoundFault *why) {
    if (len >= 4 && memcmp(file, "OggS", 4) == 0) return true;
    snprintf(why->actual, sizeof why->actual, "%s", len >= 12 && memcmp(file, "RIFF", 4) == 0 ? "a WAV file" : "another file");
    return refuse(why, "sound.bad_format", "only OGG Vorbis can be played while it is read", "OGG Vorbis", "convert it, for example: ffmpeg -i IN -c:a libvorbis OUT.ogg");
}

uint32_t sausage_audio_check_stream(const uint8_t *file, size_t len, uint64_t hash, char *why, size_t why_len) {
    const uint64_t print = sa_print(file, len);
    if (sa_checked_key(hash, len, print)) return 1;
    Sound format = { 0 };
    SoundFault fault = { 0 };
    stb_vorbis *v = begins_as_ogg(file, len, &fault) ? vorbis_open(file, len, false, &format, &fault) : NULL;
    if (!v) {
        if (why_len) snprintf(why, why_len, fault.actual[0] ? "%s: %s" : "%s", fault.message, fault.actual);
        return 0;
    }
    stb_vorbis_close(v);
    uint64_t key = sa_source_key(file, len);
    list_begin();
    checked[checked_next].hash = hash;
    checked[checked_next].len = len;
    checked[checked_next].print = print;
    checked[checked_next].key = key;
    checked_next = (checked_next + 1) % CHECKED;
    list_end();
    return 1;
}

uint64_t sausage_audio_decoder(void) {
    static const SaDecoderTable table = { sizeof table, sausage_audio_prepare, sausage_audio_drop, sausage_audio_check_stream };
    return (uint64_t)(uintptr_t)&table;
}

// --- incremental Vorbis ---

struct SaDecoder {
    stb_vorbis *main, *blend;
    SaStreamPlayback play;
    uint32_t channels, rate, at;
};

uint32_t sa_decoder_channels(const SaDecoder *d) { return d->channels; }
uint32_t sa_decoder_rate(const SaDecoder *d) { return d->rate; }

uint64_t sa_decoder_bytes(const SaDecoder *d) {
    stb_vorbis_info info = stb_vorbis_get_info(d->main);
    return sizeof *d + (d->blend ? 2u : 1u) * (sizeof(stb_vorbis) + info.setup_memory_required + info.temp_memory_required);
}

void sa_decoder_close(SaDecoder *d) {
    if (!d) return;
    if (d->main) stb_vorbis_close(d->main);
    if (d->blend) stb_vorbis_close(d->blend);
    free(d);
}

static bool seek_frame(stb_vorbis *v, uint32_t frame) {
    pages_begin();
    bool ok = stb_vorbis_seek(v, frame) != 0;
    pages_end();
    return ok;
}

// Advance in the *rendered source sequence*, skipping the overlapped head
// on every repeat. No decoder or uncompressed file is needed in a save.
bool sa_decoder_seek(SaDecoder *d, uint64_t consumed) {
    SaStreamPlayback p = d->play;
    uint32_t first = p.loop_end - p.start_frame;
    if (consumed < first) d->at = p.start_frame + (uint32_t)consumed;
    else if (p.looping) {
        uint32_t resume = p.loop_start + p.crossfade_frames;
        d->at = resume + (uint32_t)((consumed - first) % (p.loop_end - resume));
    } else {
        d->at = p.loop_end;
        return consumed == first;
    }
    if (!seek_frame(d->main, d->at)) return false;
    uint32_t overlap = p.loop_end - p.crossfade_frames;
    return d->at <= overlap || seek_frame(d->blend, p.loop_start + (d->at - overlap));
}

SaDecoder *sa_decoder_open(const uint8_t *bytes, size_t size, bool whole, SaStreamPlayback p, SoundFault *why) {
    Sound format = { 0 };
    stb_vorbis *v = begins_as_ogg(bytes, size, why) ? vorbis_open(bytes, size, whole, &format, why) : NULL;
    if (!v) return NULL;
    if (!p.loop_end) p.loop_end = (uint32_t)format.frames;
    if (p.looping > 1 || p.start_frame >= p.loop_end || p.loop_start >= p.loop_end || p.loop_end > format.frames ||
        p.crossfade_frames > (p.loop_end - p.loop_start) / 2 || p.crossfade_frames > p.loop_end - p.start_frame ||
        (!p.looping && (p.crossfade_frames || p.loop_start || p.loop_end != format.frames))) {
        snprintf(why->actual, sizeof why->actual, "start %u loop %u..%u fade %u", p.start_frame, p.loop_start, p.loop_end, p.crossfade_frames);
        refuse(why, "audio.bad_loop", "invalid playback range", "start before end, loop inside the source, overlap at most half the loop and no longer than the first pass", "use source frames and enable looping for a loop region");
        stb_vorbis_close(v);
        return NULL;
    }
    SaDecoder *d = calloc(1, sizeof *d);
    if (!d) {
        stb_vorbis_close(v);
        refuse(why, "sound.no_memory", "no memory for the decoder", "free memory", "close unused streams");
        return NULL;
    }
    *d = (SaDecoder){ .main = v, .channels = format.channels, .rate = format.rate, .play = p };
    // Two independent cursors keep even an arbitrarily long crossfade bounded.
    if (p.crossfade_frames) {
        d->blend = vorbis_open(bytes, size, true, &format, why);
        if (!d->blend) {
            sa_decoder_close(d);
            return NULL;
        }
    }
    if (p.start_frame && !sa_decoder_seek(d, 0)) {
        damaged(why, "the requested frame could not be decoded", "a seekable Vorbis stream");
        sa_decoder_close(d);
        return NULL;
    }
    return d;
}

bool sa_decoder_done(const SaDecoder *d) {
    return !d->play.looping && d->at == d->play.loop_end;
}

uint32_t sa_decoder_read(SaDecoder *d, float *stereo, uint32_t frames) {
    int16_t main_pcm[SA_DECODE_CHUNK * 2], blend_pcm[SA_DECODE_CHUNK * 2];
    SaStreamPlayback p = d->play;
    uint32_t overlap = p.loop_end - p.crossfade_frames;
    uint32_t done = 0;
    while (done < frames) {
        if (d->at == p.loop_end) {
            if (!p.looping) break;
            // A very short loop must not require thousands of decoder seeks
            // per refill. Whole repeats leave both cursors where they were.
            uint32_t period = p.loop_end - p.loop_start - p.crossfade_frames;
            if (done >= period && frames - done >= period) {
                memcpy(stereo + 2 * done, stereo + 2 * (done - period), period * 2 * sizeof(float));
                done += period;
                continue;
            }
            d->at = p.loop_start + p.crossfade_frames;
            if (d->blend) {
                stb_vorbis *next = d->blend;
                d->blend = d->main;
                d->main = next;
            } else if (!seek_frame(d->main, d->at)) break;
        }
        bool blending = d->at >= overlap;
        uint32_t n = (blending ? p.loop_end : overlap) - d->at;
        if (n > SA_DECODE_CHUNK) n = SA_DECODE_CHUNK;
        if (n > frames - done) n = frames - done;
        int ch = (int)d->channels;
        if (stb_vorbis_get_samples_short_interleaved(d->main, ch, main_pcm, ch * (int)n) != (int)n) break;
        if (blending) {
            if (d->at == overlap && !seek_frame(d->blend, p.loop_start)) break;
            if (stb_vorbis_get_samples_short_interleaved(d->blend, ch, blend_pcm, ch * (int)n) != (int)n) break;
        }
        for (uint32_t i = 0; i < n; ++i) {
            float t = blending ? (float)(d->at + i - overlap + 1) / (float)(p.crossfade_frames + 1) : 0;
            for (uint32_t c = 0; c < 2; ++c) {
                uint32_t k = i * d->channels + (d->channels == 1 ? 0 : c);
                float x = main_pcm[k];
                if (blending) x += (blend_pcm[k] - x) * t;
                stereo[2 * (done + i) + c] = x * (1.0f / 32768.0f);
            }
        }
        done += n;
        d->at += n;
    }
    return done;
}
