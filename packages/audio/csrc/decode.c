/* Sound files to samples. WAV is read here; stb_vorbis reads OGG, after every page's checksum was found right. */
#include "audio.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if !__has_include("stb_vorbis.c")
#error "native dependencies are not built: run python3 tools/build_deps.py"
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

static uint32_t g_ogg_crc[256];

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

static bool ogg(const uint8_t *file, size_t len, Sound *out, SoundFault *why) {
    if (!whole_ogg(file, len, why)) return false;
    int error = 0;
    stb_vorbis *v = len <= INT32_MAX ? stb_vorbis_open_memory(file, (int)len, &error, NULL) : NULL;
    if (!v) {
        snprintf(why->actual, sizeof why->actual, "decoder error %d", error);
        return refuse(why, "sound.bad_format", "the OGG file does not hold Vorbis", "Vorbis; Opus and FLAC are not supported", "export it as OGG Vorbis");
    }
    stb_vorbis_info info = stb_vorbis_get_info(v);
    bool ok = shape(out, (uint32_t)info.channels, info.sample_rate, stb_vorbis_stream_length_in_samples(v), why) && room(out, false, why);
    if (ok) {
        uint64_t got = 0;
        while (got < out->frames) {
            uint64_t want = (out->frames - got) * out->channels;
            int n = stb_vorbis_get_samples_short_interleaved(v, info.channels, (short *)out->data + got * out->channels, want > 1 << 20 ? 1 << 20 : (int)want);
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
