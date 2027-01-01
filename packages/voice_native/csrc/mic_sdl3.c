/* The microphone over SDL3's recording streams. SDL brings whatever the device gives to 48 kHz mono. */
#include "voice_native.h"
#include <SDL3/SDL.h>

static struct {
    SDL_AudioStream *stream;
    uint32_t id, device;
    int muted, held;
    uint64_t dropped; /* under the stream's lock, as the device's thread counts it */
} g;
static uint32_t g_last, g_fault;
/* For the watch below, which any thread may call. */
static SDL_AtomicU32 g_logical;
static SDL_AtomicInt g_lost;

static uint32_t fault(uint32_t why) {
    g_fault = why;
    return why;
}
uint32_t sausage_voice_mic_fault(void) { return g_fault; }

/* SDL's queue grows for as long as nobody drains it. The device's thread calls this with the stream's lock, each time that it
 * has put something in. */
static void SDLCALL keep_newest(void *userdata, SDL_AudioStream *stream, int additional, int total) {
    (void)userdata, (void)additional, (void)total;
    const int most = SV_MIC_KEEPS * (int)sizeof(float);
    float old[512];
    for (int have = SDL_GetAudioStreamAvailable(stream); have > most;) {
        int got = SDL_GetAudioStreamData(stream, old, SDL_min(have - most, (int)sizeof old));
        if (got <= 0) break;
        have -= got;
        g.dropped += (uint64_t)got / sizeof(float);
    }
}

/* An event that somebody else takes from the queue, such as the window, goes by here first. */
static bool SDLCALL unplugged(void *userdata, SDL_Event *e) {
    (void)userdata;
    if (e->type == SDL_EVENT_AUDIO_DEVICE_REMOVED && e->adevice.which && e->adevice.which == SDL_GetAtomicU32(&g_logical)) SDL_SetAtomicInt(&g_lost, 1);
    return true;
}

uint32_t sausage_voice_mic_devices(SvDevice *out, size_t out_len) {
    if (!SDL_InitSubSystem(SDL_INIT_AUDIO)) return 0;
    int count = 0;
    SDL_AudioDeviceID *ids = SDL_GetAudioRecordingDevices(&count);
    for (int i = 0; ids && i < count && (size_t)i < out_len; ++i) {
        const char *name = SDL_GetAudioDeviceName(ids[i]);
        out[i] = (SvDevice){ .id = ids[i] };
        size_t n = name ? SDL_utf8strlcpy((char *)out[i].name, name, sizeof out[i].name) : 0;
        out[i].name_len = (uint32_t)n;
    }
    if (!ids) count = 0;
    SDL_free(ids);
    SDL_QuitSubSystem(SDL_INIT_AUDIO);
    return (uint32_t)count;
}

uint32_t sv_mic_check(uint32_t device) {
    if (!SDL_InitSubSystem(SDL_INIT_AUDIO)) return SV_NO_AUDIO;
    int count = 0;
    SDL_AudioDeviceID *ids = SDL_GetAudioRecordingDevices(&count);
    uint32_t why = ids && count ? SV_NO_SUCH_DEVICE : SV_NO_DEVICE;
    /* Also so that a loudspeaker's id, which SDL would open for playing, opens nothing. */
    for (int i = 0; ids && i < count; ++i) if (!device || ids[i] == device) why = SV_FINE;
    SDL_free(ids);
    SDL_QuitSubSystem(SDL_INIT_AUDIO);
    return why;
}

static void capture(void) {
    if (!g.stream) return;
    if (!g.muted && !g.held) {
        SDL_ResumeAudioStreamDevice(g.stream);
        return;
    }
    /* Once it is paused the device's thread puts nothing in any more, so nothing comes after the clearing. */
    SDL_PauseAudioStreamDevice(g.stream);
    SDL_ClearAudioStream(g.stream);
}

static void close_mic(void) {
    if (!g.stream) return;
    SDL_RemoveEventWatch(unplugged, NULL);
    SDL_SetAtomicU32(&g_logical, 0);
    SDL_DestroyAudioStream(g.stream);
    SDL_QuitSubSystem(SDL_INIT_AUDIO);
    const int held = g.held;
    SDL_zero(g);
    g.held = held;
}

uint32_t sv_mic_next_id(void) { return ++g_last; }

uint32_t sv_mic_open_as(uint32_t device, uint32_t id) {
    close_mic();
    uint32_t why = sv_mic_check(device);
    if (why != SV_FINE) return fault(why);
    if (!SDL_InitSubSystem(SDL_INIT_AUDIO)) return fault(SV_NO_AUDIO);
    const SDL_AudioSpec spec = { .format = SDL_AUDIO_F32, .channels = 1, .freq = SV_RATE };
    g.stream = SDL_OpenAudioDeviceStream(device ? device : SDL_AUDIO_DEVICE_DEFAULT_RECORDING, &spec, keep_newest, NULL);
    if (!g.stream) {
        SDL_QuitSubSystem(SDL_INIT_AUDIO);
        return fault(SV_REFUSED);
    }
    g.id = id;
    g.device = device;
    SDL_SetAtomicInt(&g_lost, 0);
    SDL_SetAtomicU32(&g_logical, SDL_GetAudioStreamDevice(g.stream));
    SDL_AddEventWatch(unplugged, NULL);
    /* It begins paused. */
    capture();
    return fault(SV_FINE);
}

uint32_t sausage_voice_mic_open(uint32_t device) {
    if (g.stream && g.device == device && !SDL_GetAtomicInt(&g_lost)) return g.id;
    uint32_t id = sv_mic_next_id();
    return sv_mic_open_as(device, id) == SV_FINE ? id : 0;
}

static int is_open(uint32_t id) { return g.stream && id && g.id == id; }

void sausage_voice_mic_close(uint32_t id) {
    if (is_open(id)) close_mic();
}
void sausage_voice_mic_mute(uint32_t id, uint32_t muted) {
    if (!is_open(id) || g.muted == (muted != 0)) return;
    g.muted = muted != 0;
    capture();
}
void sv_mic_hold(int held) {
    if (g.held == (held != 0)) return;
    g.held = held != 0;
    capture();
}

uint32_t sausage_voice_mic_drain(uint32_t id, float *out, size_t out_len) {
    if (!is_open(id) || !out_len || g.muted || g.held) return 0;
    int got = SDL_GetAudioStreamData(g.stream, out, (int)(SDL_min(out_len, (size_t)SV_MIC_KEEPS) * sizeof(float)));
    return got > 0 ? (uint32_t)got / (uint32_t)sizeof(float) : 0;
}

void sausage_voice_mic_status(uint32_t id, SvMicStatus *out, size_t out_len) {
    if (!out_len) return;
    *out = (SvMicStatus){ .state = SV_CLOSED };
    if (!is_open(id)) return;
    SDL_LockAudioStream(g.stream);
    *out = (SvMicStatus){ .state = SDL_GetAtomicInt(&g_lost) ? SV_LOST : SV_OPEN, .muted = g.muted, .dropped = g.dropped };
    SDL_UnlockAudioStream(g.stream);
}

uint32_t sv_pretend(const uint8_t *file, size_t file_len) {
    char path[1024];
    if (file_len >= sizeof path || SDL_WasInit(SDL_INIT_AUDIO)) return 0;
    SDL_memcpy(path, file, file_len);
    path[file_len] = 0;
    const char *driver = file_len ? "disk" : "dummy";
    SDL_SetHintWithPriority(SDL_HINT_AUDIO_DRIVER, driver, SDL_HINT_OVERRIDE);
    SDL_SetHintWithPriority(SDL_HINT_AUDIO_DISK_INPUT_FILE, path, SDL_HINT_OVERRIDE);
    if (!SDL_InitSubSystem(SDL_INIT_AUDIO)) return 0;
    const char *now = SDL_GetCurrentAudioDriver();
    uint32_t ok = now && !SDL_strcmp(now, driver);
    SDL_QuitSubSystem(SDL_INIT_AUDIO);
    return ok;
}

void sv_unplug(void) {
    for (uint32_t id = 1; id < 256; ++id) {
        SDL_Event gone = { .adevice = { .type = SDL_EVENT_AUDIO_DEVICE_REMOVED, .which = id, .recording = true } };
        SDL_PushEvent(&gone);
    }
    SDL_FlushEvent(SDL_EVENT_AUDIO_DEVICE_REMOVED);
}
