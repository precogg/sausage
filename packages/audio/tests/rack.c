/* Exercise the actual callback with no device. The test binary alone links the
 * allocator guards and can also fail a particular reservation on the game thread. */
#include "../csrc/mixer.c"
#include <assert.h>

static _Thread_local bool in_callback;
static _Thread_local size_t refuse_size;
void *__real_malloc(size_t n);
void *__real_calloc(size_t n, size_t size);
void *__real_realloc(void *ptr, size_t n);
void __real_free(void *ptr);

void *__wrap_malloc(size_t n) { assert(!in_callback); return __real_malloc(n); }
void *__wrap_calloc(size_t n, size_t size) {
    assert(!in_callback);
    if (refuse_size && size == refuse_size) return NULL;
    return __real_calloc(n, size);
}
void *__wrap_realloc(void *ptr, size_t n) { assert(!in_callback); return __real_realloc(ptr, n); }
void __wrap_free(void *ptr) { assert(!in_callback); __real_free(ptr); }

static void render(uint64_t h, float *out, uint32_t n) {
    while (n) {
        uint32_t block = SDL_min(n, BLOCK);
        in_callback = true;
        mix_block(mixer_of(h), out, block);
        in_callback = false;
        for (uint32_t i = 0; i < block * 2; ++i) assert(isfinite(out[i]) && fabsf(out[i]) <= CEILING);
        n -= block;
        out += 2 * block;
    }
}

static void skip(uint64_t h, uint32_t n) {
    float buf[BLOCK * 2];
    while (n) {
        uint32_t block = SDL_min(n, BLOCK);
        render(h, buf, block);
        n -= block;
    }
}

static void close_to(float x, float want) {
    if (fabsf(x - want) > 1e-5f) {
        fprintf(stderr, "got %.8g, expected %.8g\n", x, want);
        abort();
    }
}

static uint32_t sample_voice(uint64_t h, uint32_t bus, float left, float right, bool loop) {
    static uint64_t hash;
    float stereo[2] = { left, right };
    uint32_t id = sausage_audio_load_samples(h, stereo, 2, 2, SA_RATE, ++hash);
    SaCue c = { .bus = bus, .sound = id, .gain = 1, .pitch = 1, .looping = loop };
    uint32_t voice = sausage_audio_play(h, &c, 1);
    assert(voice);
    return voice;
}

static SaRack blank(void) {
    SaRack rack = { 0 };
    for (int i = 0; i < SA_BUSES; ++i) rack.buses[i].trim = 1;
    return rack;
}

static void shared_return(void) {
    uint64_t h = sausage_audio_open(0);
    SaRack rack = blank();
    rack.buses[5] = (SaRoute){ .binding = 5, .parent = 4, .trim = 1, .send_count = 1, .sends = {{ 7, 0.5f }} };
    rack.buses[6] = (SaRoute){ .binding = 6, .parent = 3, .trim = 1, .send_count = 1, .sends = {{ 7, 0.25f }} };
    rack.buses[7].binding = 7;
    assert(sausage_audio_apply_bus_rack(h, &rack, 1));
    sausage_audio_set_bus_gain(h, 4, 0.5f);
    sausage_audio_set_bus_gain(h, 0, 0.5f);
    sample_voice(h, 5, 0.4f, 0, true);
    sample_voice(h, 6, 0, 0.4f, true);
    float frame[2];
    skip(h, RAMP);
    render(h, frame, 1);
    close_to(frame[0], 0.15f);
    close_to(frame[1], 0.25f);
    SaStats stats;
    sausage_audio_stats(h, &stats, 1);
    assert(stats.voices == 2);

    SaAudition audition = { .bus = 7, .solo = 1 };
    sausage_audio_audition(h, &audition, 1);
    skip(h, RAMP);
    render(h, frame, 1);
    close_to(frame[0], 0.05f);
    close_to(frame[1], 0.05f);
    audition = (SaAudition){ .bus = 4, .mute = 1 };
    sausage_audio_audition(h, &audition, 1);
    skip(h, RAMP);
    render(h, frame, 1);
    close_to(frame[0], 0);
    close_to(frame[1], 0.05f);

    // Removing an Aux with a live voice fails. Retirement needs callback acknowledgement.
    rack.buses[6].binding = 0;
    assert(!sausage_audio_apply_bus_rack(h, &rack, 1));
    sausage_audio_stop_all(h, 0);
    skip(h, BLOCK);
    assert(sausage_audio_apply_bus_rack(h, &rack, 1));
    rack.buses[6].binding = 66;
    assert(!sausage_audio_apply_bus_rack(h, &rack, 1));
    skip(h, BLOCK);
    assert(sausage_audio_apply_bus_rack(h, &rack, 1));
    sausage_audio_close(h);
}

static void mono(void) {
    uint64_t h = sausage_audio_open(0);
    float out[BLOCK * 2];
    sample_voice(h, 1, 0.8f, 0, true);
    for (int on = 1; on >= 0; --on) {
        sausage_audio_set_mono(h, (uint32_t)on);
        assert(sausage_audio_is_mono(h) == (uint32_t)on);
        render(h, out, BLOCK);
        close_to(out[2 * BLOCK - 2], on ? 0.4f : 0.8f);
        close_to(out[2 * BLOCK - 1], on ? 0.4f : 0);
    }
    sausage_audio_close(h);
}

static void common_ancestor(void) {
    uint64_t h = sausage_audio_open(0);
    SaRack rack = blank();
    // Both paths share Voice and Master. Only slot 6 is bypassed on the send.
    rack.buses[5] = (SaRoute){ .binding = 5, .parent = 6, .trim = 1, .send_count = 1, .sends = {{ 7, 1 }} };
    rack.buses[6] = (SaRoute){ .binding = 6, .parent = 4, .trim = 1 };
    rack.buses[7] = (SaRoute){ .binding = 7, .parent = 4, .trim = 1 };
    assert(sausage_audio_apply_bus_rack(h, &rack, 1));
    sausage_audio_set_bus_gain(h, 6, 0.5f);
    sausage_audio_set_bus_gain(h, 4, 0.5f);
    sausage_audio_set_bus_gain(h, 0, 0.5f);
    sample_voice(h, 5, 0.4f, 0, true);
    float frame[2];
    skip(h, RAMP);
    render(h, frame, 1);
    close_to(frame[0], 0.1f);
    // The intermediate return also feeds a shared return directly under Master.
    rack.buses[8].binding = 8;
    rack.buses[7].send_count = 1;
    rack.buses[7].sends[0] = (SaSend){ 8, 1 };
    assert(sausage_audio_apply_bus_rack(h, &rack, 1));
    skip(h, RAMP);
    render(h, frame, 1);
    close_to(frame[0], 0.15f);
    sausage_audio_close(h);
}

static void transaction(void) {
    uint64_t h = sausage_audio_open(0);
    SaRack rack = blank();
    rack.buses[5].binding = 5;
    rack.buses[6].binding = 6;
    rack.buses[5].send_count = 1;
    rack.buses[5].sends[0] = (SaSend){ 6, 1 };
    rack.buses[6].parent = 1;
    SaEffects *fx = &rack.buses[5].effects;
    fx->mask = SA_COMPRESSOR;
    fx->compressor = (SaCompressor){ .by = 1, .ratio = 3 };
    assert(!sausage_audio_apply_bus_rack(h, &rack, 1)); // 5 -> 6 -> 1 -> 5
    fx->compressor.by = SA_BUSES;
    assert(!sausage_audio_apply_bus_rack(h, &rack, 1));
    fx->compressor.by = 5;
    assert(sausage_audio_apply_bus_rack(h, &rack, 1));
    skip(h, 1);
    Mixer *m = mixer_of(h);
    Plan *good = m->rack.latest;
    fx->mask = SA_DELAY | SA_REVERB;
    fx->delay = (SaDelay){ .tap_count = 1, .feedback_ms = 30, .feedback_db = -0.5f, .lowpass_hz = 1000 };
    assert(!sausage_audio_apply_bus_rack(h, &rack, 1));
    fx->delay.feedback_db = -6;
    fx->delay.taps[0].ms = NAN;
    assert(!sausage_audio_apply_bus_rack(h, &rack, 1));
    fx->delay.taps[0].ms = 240;
    refuse_size = sizeof(Room); // delay has already been reserved
    assert(!sausage_audio_apply_bus_rack(h, &rack, 1));
    refuse_size = 0;
    assert(!m->rack.storage && m->rack.latest == good);
    while (free_orders(m) > SA_VOICES + SA_STREAMS) assert(give(m, (Order){ .kind = GAIN }));
    assert(!sausage_audio_apply_bus_rack(h, &rack, 1));
    SaMix mix = m->rack.target;
    for (int i = 0; i < 100; ++i) {
        mix.buses[1].gain = i * 0.01f;
        sausage_audio_apply_bus_mix(h, &mix, 1);
    }
    skip(h, BLOCK);
    close_to(m->rack.state[1].level.now, 0.99f);
    assert(!m->rack.storage && m->rack.active == good);
    assert(sausage_audio_apply_bus_rack(h, &rack, 1));
    skip(h, BLOCK);
    assert(m->rack.active != good);
    sausage_audio_close(h);
}

static void filters(void) {
    static const float frequencies[] = { 250, 1000, 4000 };
    for (int j = 0; j < 3; ++j) for (int k = 0; k < 3; ++k) {
        uint64_t h = sausage_audio_open(0);
        SaRack rack = blank();
        rack.buses[1].effects = (SaEffects){ .mask = 1u << j, .highpass_hz = 1000, .lowpass_hz = 1000,
                                           .eq_count = 1, .eq = {{ 1000, 6 }} };
        assert(sausage_audio_apply_bus_rack(h, &rack, 1));
        float samples[192], stereo[1920];
        for (int i = 0; i < 192; ++i) samples[i] = 0.1f * sinf((float)(2 * M_PI * i * frequencies[k] / SA_RATE));
        uint32_t sound = sausage_audio_load_samples(h, samples, 192, 1, SA_RATE, 1);
        SaCue cue = { .sound = sound, .bus = 1, .pitch = 1, .gain = 1, .looping = 1 };
        assert(sausage_audio_play(h, &cue, 1));
        skip(h, 1920);
        render(h, stereo, 960);
        double power = 0;
        for (int i = 0; i < 960; ++i) power += stereo[i * 2] * stereo[i * 2];
        double db = 10 * log10(power / 4.8);
        double ratio = tan(M_PI * frequencies[k] / SA_RATE) / tan(M_PI * 1000 / SA_RATE);
        double expected = -10 * log10(1 + pow(ratio, j == 0 ? -4 : 4));
        if (j == 2) {
            double d = ratio - 1 / ratio;
            expected = 10 * log10((d * d + db_gain(6)) / (d * d + db_gain(-6)));
        }
        assert(fabs(db - expected) < 0.5);
        sausage_audio_close(h);
    }
}

static void linked_dynamics(void) {
    uint64_t h = sausage_audio_open(0);
    SaRack rack = blank();
    SaEffects *fx = &rack.buses[2].effects;
    fx->mask = SA_COMPRESSOR;
    fx->compressor = (SaCompressor){ .by = 2, .threshold_db = -20, .ratio = 2, .makeup_db = 6 };
    assert(sausage_audio_apply_bus_rack(h, &rack, 1));
    sample_voice(h, 2, 0.4f, 0.1f, true);
    float frame[2];
    render(h, frame, 1);
    close_to(frame[0], 0.2f * db_gain(6));
    close_to(frame[1], 0.05f * db_gain(6));
    fx->compressor = (SaCompressor){ .by = 1, .threshold_db = -20, .ratio = 2, .attack_ms = 5, .release_ms = 10 };
    assert(sausage_audio_apply_bus_rack(h, &rack, 1));
    skip(h, 6000);
    uint32_t detector = sample_voice(h, 1, 0, 0.4f, true);
    render(h, frame, 1);
    assert(frame[0] > 0.39f);
    skip(h, 3000);
    render(h, frame, 1);
    close_to(frame[0], 0.2f);
    sausage_audio_stop(h, detector, 0);
    skip(h, 7000);
    render(h, frame, 1);
    assert(frame[0] > 0.399f);
    fx->mask = SA_LIMITER;
    fx->ceiling_db = -20;
    assert(sausage_audio_apply_bus_rack(h, &rack, 1));
    skip(h, RAMP);
    render(h, frame, 1);
    close_to(frame[0], 0.1f);
    close_to(frame[1], 0.025f);
    SaAudition bypass = { .bus = 2, .bypass = SA_LIMITER };
    sausage_audio_audition(h, &bypass, 1);
    skip(h, RAMP / 2);
    render(h, frame, 1);
    close_to(frame[0], 0.25f);
    skip(h, RAMP);
    render(h, frame, 1);
    close_to(frame[0], 0.4f);
    sausage_audio_close(h);
}

static void echoes_and_rewind(void) {
    uint64_t h = sausage_audio_open(0);
    SaRack rack = blank();
    SaEffects *fx = &rack.buses[1].effects;
    fx->mask = SA_DELAY;
    fx->delay = (SaDelay){ .tap_count = 2, .taps = {{ 240, -6, -0.3f }, { 470, -12, 0.35f }},
                             .feedback_ms = 700, .feedback_db = -12, .lowpass_hz = 3000 };
    assert(sausage_audio_apply_bus_rack(h, &rack, 1));
    uint8_t saved[65536];
    size_t len = sausage_audio_save(h, saved, sizeof saved);
    assert(len);
    sample_voice(h, 1, 0.5f, 0.5f, false);
    float frame[2];
    render(h, frame, 1);
    close_to(stereo_peak(frame), 0);
    skip(h, 8000);
    assert(atomic_load(&mixer_of(h)->rack.tail[1]));
    // A second publication shares the existing history, including not-yet-audible taps.
    rack.buses[2].trim = 0.7f;
    assert(sausage_audio_apply_bus_rack(h, &rack, 1));
    skip(h, samples_ms(240) - 8001);
    render(h, frame, 1);
    close_to(frame[0], 0.5f * db_gain(-6));
    close_to(frame[1], 0.35f * db_gain(-6));
    skip(h, samples_ms(230) - 1);
    render(h, frame, 1);
    close_to(frame[0], 0.325f * db_gain(-12));
    close_to(frame[1], 0.5f * db_gain(-12));
    skip(h, samples_ms(470) - 1);
    render(h, frame, 1);
    close_to(frame[0], 0.5f * db_gain(-6) * db_gain(-12) * pole(3000));
    close_to(frame[1], 0.35f * db_gain(-6) * db_gain(-12) * pole(3000));
    assert(sausage_audio_restore(h, saved, len));
    float block[BLOCK * 2];
    for (int i = 0; i < 300; ++i) {
        render(h, block, BLOCK);
        for (int j = 0; j < 2 * (int)BLOCK; ++j) assert(block[j] == 0);
    }
    assert(!atomic_load(&mixer_of(h)->rack.tail[1]));
    sausage_audio_close(h);
}

static void reverb_decay(void) {
    uint64_t h = sausage_audio_open(0);
    SaRack rack = blank();
    rack.buses[2].effects = (SaEffects){ .mask = SA_REVERB,
        .reverb = { .room = 0.45f, .damping = 0.5f, .spread = 1, .hipass_hz = 120, .predelay_ms = 250, .wet = 1 } };
    assert(sausage_audio_apply_bus_rack(h, &rack, 1));
    sample_voice(h, 2, 0.5f, 0.5f, false);
    float block[2 * BLOCK];
    for (int i = 0; i < 46; ++i) {
        render(h, block, BLOCK);
        for (int j = 0; j < 2 * (int)BLOCK; ++j) assert(block[j] == 0);
    }
    assert(atomic_load(&mixer_of(h)->rack.tail[2]));
    double energy[2] = { 0 }, side = 0;
    for (int i = 0; i < 500; ++i) {
        render(h, block, BLOCK);
        for (int j = 0; j < (int)BLOCK; ++j) {
            energy[i / 250] += block[2 * j] * block[2 * j];
            side += fabsf(block[2 * j] - block[2 * j + 1]);
        }
    }
    assert(energy[0] > 1e-5 && energy[1] < energy[0] * 0.01 && side > 0.01);
    skip(h, SA_RATE * 5);
    assert(!atomic_load(&mixer_of(h)->rack.tail[2]));
    render(h, block, BLOCK);
    for (int j = 0; j < 2 * (int)BLOCK; ++j) assert(block[j] == 0);
    sausage_audio_close(h);
}

/* A mix moves the highpass, the EQ and the size of the room. None of it clears what they remember, and none of it clicks. */
static void moving_mix(void) {
    uint64_t h = sausage_audio_open(0);
    Mixer *m = mixer_of(h);
    SaRack rack = blank();
    rack.buses[1].effects = (SaEffects){ .mask = SA_REVERB | SA_EQ, .eq_count = 1, .eq = {{ 200, 0 }},
        .reverb = { .room = 0.2f, .damping = 0.5f, .spread = 1, .dry = 1, .wet = 0.3f } };
    assert(sausage_audio_apply_bus_rack(h, &rack, 1));
    float samples[240], block[2 * BLOCK], last = 0;
    for (int i = 0; i < 240; ++i) samples[i] = 0.1f * sinf((float)(2 * M_PI * i / 240));
    SaCue cue = { .sound = sausage_audio_load_samples(h, samples, 240, 1, SA_RATE, 1), .bus = 1, .pitch = 1, .gain = 1, .looping = 1 };
    assert(sausage_audio_play(h, &cue, 1));
    skip(h, SA_RATE);
    BusState *s = &m->rack.state[1];
    const Room *room = s->room;
    SaMix plain = m->rack.target, mix = plain;
    mix.buses[1].highpass_hz = 100;
    mix.buses[1].eq_db[0] = 9;
    mix.buses[1].reverb_room = 0.9f;
    render(h, block, BLOCK);
    last = block[2 * BLOCK - 2];
    for (int turn = 0; turn < 6; ++turn) {
        uint32_t at = room->comb_at[0][0], pre = room->pre_at;
        float kept = room->comb[0][0][(at + 700) % 1215];
        sausage_audio_apply_bus_mix(h, turn % 2 ? &plain : &mix, 1);
        for (int k = 0; k < 8; ++k) {
            render(h, block, BLOCK);
            if (!k) {
                assert(s->room == room && room->comb_at[0][0] == (at + BLOCK) % 1215 && room->pre_at == (pre + BLOCK) % PRE_FRAMES);
                assert(kept != 0 && room->comb[0][0][(at + 700) % 1215] == kept);
            }
            for (int i = 0; i < (int)BLOCK; ++i) {
                assert(fabsf(block[2 * i] - last) < 0.03f); // at its loudest the tone itself moves by 0.013
                last = block[2 * i];
            }
        }
        close_to(s->room_size.now, turn % 2 ? 0.2f : 0.9f);
        close_to(s->eq_db[0].now, turn % 2 ? 0 : 9);
        close_to(s->stages[0].now, turn % 2 ? 0 : 1);
        assert(!moving(s, &m->lowpass[1]));
    }
    // What is no number, or out of range, changes nothing.
    const SaMix good = m->rack.target;
    for (int k = 0; k < 5; ++k) {
        SaMix bad = mix;
        SaMixTarget *t = &bad.buses[1];
        if (k == 0) t->highpass_hz = 5;
        if (k == 1) t->highpass_hz = NAN;
        if (k == 2) t->eq_db[2] = 25;
        if (k == 3) t->reverb_room = NAN;
        if (k == 4) t->reverb_room = 1.5f;
        sausage_audio_apply_bus_mix(h, &bad, 1);
        assert(!memcmp(&m->rack.target, &good, sizeof good));
    }
    sausage_audio_close(h);
}

static void pushed_audio(void) {
    uint64_t h = sausage_audio_open(0);
    SaRack rack = blank();
    rack.buses[15] = (SaRoute){ .binding = 15, .parent = 2, .trim = 0.5f };
    assert(sausage_audio_apply_bus_rack(h, &rack, 1));
    SaStreamDesc desc = { .bus = 15, .gain = 1, .target_frames = BLOCK };
    uint32_t streams[SA_STREAMS];
    float mono[BLOCK], stereo[2 * BLOCK];
    for (int i = 0; i < (int)BLOCK; ++i) mono[i] = 0.125f;
    for (int i = 0; i < SA_STREAMS; ++i) {
        streams[i] = sausage_audio_open_pcm_stream(h, 1, SA_RATE, &desc, 1);
        assert(streams[i]);
    }
    for (int pass = 0; pass < 80; ++pass) {
        for (int i = 0; i < SA_STREAMS; ++i) assert(sausage_audio_push_pcm(h, streams[i], mono, BLOCK) == BLOCK);
        render(h, stereo, BLOCK);
        close_to(stereo[2 * BLOCK - 1], 0.5f);
    }
    sausage_audio_close(h);
}

typedef struct Fixture { uint64_t h; atomic_bool done; } Fixture;

static int SDLCALL reader(void *ptr) {
    Fixture *f = ptr;
    float block[BLOCK * 2];
    do {
        render(f->h, block, BLOCK);
    } while (!atomic_load(&f->done));
    return 0;
}

static void publication_stress(void) {
    Fixture f = { .h = sausage_audio_open(0) };
    SaRack rack = blank();
    SaEffects *fx = &rack.buses[1].effects;
    *fx = (SaEffects){
        .highpass_hz = 100, .lowpass_hz = 8000, .eq_count = 1, .eq = {{ 1000, 6 }},
        .drive = { .amount = 0.5f }, .delay = { .dry = 1, .tap_count = 1, .taps = {{ 1, -15, 0 }} },
        .reverb = { .dry = 1, .wet = 0.3f }, .compressor = { .by = 1, .ratio = 2 }, .ceiling_db = -1 };
    sample_voice(f.h, 1, 0.3f, 0.4f, true);
    skip(f.h, 1);
    fx->mask = 255;
    assert(sausage_audio_apply_bus_rack(f.h, &rack, 1));
    fx->mask = 0;
    assert(sausage_audio_apply_bus_rack(f.h, &rack, 1));
    skip(f.h, BLOCK);
    SDL_Thread *thread = SDL_CreateThread(reader, "mix", &f);
    assert(thread);
    for (int i = 0; i < 256; ++i) {
        fx->mask = i % 3 ? 255 : 0;
        assert(sausage_audio_apply_bus_rack(f.h, &rack, 1));
        SaMix mix = mixer_of(f.h)->rack.target;
        mix.buses[1].gain = (i % 8) * 0.125f;
        sausage_audio_apply_bus_mix(f.h, &mix, 1);
        if (!(i % 16)) SDL_Delay(1);
    }
    atomic_store(&f.done, true);
    SDL_WaitThread(thread, NULL);
    skip(f.h, BLOCK);
    sausage_audio_close(f.h);
}

int main(void) {
    shared_return();
    mono();
    common_ancestor();
    transaction();
    filters();
    linked_dynamics();
    echoes_and_rewind();
    reverb_decay();
    moving_mix();
    pushed_audio();
    publication_stress();
    puts("audio rack tests passed");
}
