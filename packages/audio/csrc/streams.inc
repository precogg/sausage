/* Streaming producers. The ring holds source frames. Two monotonic unsigned
 * counters make wrap-around and the full case unambiguous. Only the consumer
 * stores head. Only one of the game or decoder worker stores tail. */
#define STREAM_MASK (SA_STREAM_CAPACITY - 1)
#define SOURCE_BUDGET (128u << 20)
#define DECODER_BUDGET (32u << 20)

static uint32_t queued(Stream *s) {
    uint32_t head = atomic_load_explicit(&s->head, memory_order_acquire);
    uint32_t tail = atomic_load_explicit(&s->tail, memory_order_acquire);
    return SDL_min(tail - head, SA_STREAM_CAPACITY);
}

static bool stream_uses_bus(Mixer *m, uint32_t b) {
    for (int i = 0; i < SA_STREAMS; ++i) {
        Stream *s = &m->streams.slots[i];
        if (atomic_load(&s->state) && s->desc.bus == b) return true;
    }
    return false;
}

static void refill(Stream *s, uint32_t target) {
    uint32_t have = queued(s);
    while (have < target && !atomic_load_explicit(&s->eof, memory_order_relaxed)) {
        uint32_t tail = atomic_load_explicit(&s->tail, memory_order_relaxed);
        uint32_t at = tail & STREAM_MASK;
        uint32_t n = SDL_min(target - have, SDL_min(SA_DECODE_CHUNK, SA_STREAM_CAPACITY - at));
        uint32_t got = sa_decoder_read(s->decoder, s->data[at], n);
        atomic_store_explicit(&s->tail, tail + got, memory_order_release);
        if (sa_decoder_done(s->decoder)) atomic_store_explicit(&s->eof, true, memory_order_release);
        else if (got < n) {
            atomic_store(&s->broken, true);
            atomic_store_explicit(&s->eof, true, memory_order_release);
        }
        have += got;
    }
}

static int SDLCALL decode_streams(void *arg) {
    Streams *bank = arg;
    while (!atomic_load(&bank->quit)) {
        for (int i = 0; i < SA_STREAMS; ++i) {
            SDL_LockMutex(bank->guard);
            Stream *s = &bank->slots[i];
            if (atomic_load(&s->state) && s->decoder) {
                // A tiny latency target cannot supply a full mixer block at
                // high source rates. Allow a second block for worker jitter.
                uint32_t minimum = (uint32_t)((2 * BLOCK * s->step) >> 32) + 3;
                refill(s, SDL_max(s->desc.target_frames, minimum));
            }
            SDL_UnlockMutex(bank->guard);
        }
        SDL_Delay(1);
    }
    return 0;
}

static bool start_worker(Mixer *m) {
    Streams *bank = &m->streams;
    if (!m->stream || bank->worker) return true;
    bank->guard = SDL_CreateMutex();
    if (bank->guard) bank->worker = SDL_CreateThread(decode_streams, "audio-vorbis", bank);
    if (bank->worker) return true;
    SDL_DestroyMutex(bank->guard);
    bank->guard = NULL;
    complain(m, true, "audio.no_worker", "stream", "could not start the stream decoder", "a decoder thread", "close unused mixers", "%s", SDL_GetError());
    return false;
}

static void forget_decoder(Stream *s) {
    sa_decoder_close(s->decoder);
    s->decoder = NULL;
    s->decoder_bytes = 0;
    if (s->source) s->source->users--;
    s->source = NULL;
}

static void sweep_streams(Mixer *m) {
    Streams *bank = &m->streams;
    for (int i = 0; i < SA_STREAMS; ++i) {
        Stream *s = &bank->slots[i];
        if (atomic_exchange(&s->broken, false))
            complain(m, true, "sound.damaged", "stream", "the decoder stopped before the declared end", "a complete Vorbis stream", "export the file again", "stream %u", s->id);
        if (!s->decoder || atomic_load_explicit(&s->state, memory_order_acquire)) continue;
        if (bank->guard) SDL_LockMutex(bank->guard);
        forget_decoder(s);
        if (bank->guard) SDL_UnlockMutex(bank->guard);
    }
    Source **link = &bank->sources;
    while (*link) {
        Source *p = *link;
        if (!p->users && !p->saved) {
            *link = p->next;
            bank->bytes -= p->size;
            free(p);
        } else link = &p->next;
    }
}

static void destroy_streams(Mixer *m) {
    Streams *bank = &m->streams;
    if (bank->worker) {
        atomic_store(&bank->quit, true);
        SDL_WaitThread(bank->worker, NULL);
        SDL_DestroyMutex(bank->guard);
    }
    for (int i = 0; i < SA_STREAMS; ++i) forget_decoder(&bank->slots[i]);
    while (bank->sources) {
        Source *p = bank->sources;
        bank->sources = p->next;
        free(p);
    }
}

// Compact rewind saves share pinned versions until the host expires their
// last checkpoint. A portable take instead carries its own compressed bytes.
static uint64_t source_key(const uint8_t *file, size_t len) {
    uint64_t key = 14695981039346656037ull;
    for (size_t i = 0; i < len; ++i) key = (key ^ file[i]) * 1099511628211ull;
    return key ? key : 1;
}

static Source *keep_source(Mixer *m, const uint8_t *file, size_t len) {
    Streams *bank = &m->streams;
    for (Source *p = bank->sources; p; p = p->next)
        if (p->size == len && !memcmp(p->bytes, file, len)) return p;
    Source *p = len <= SOURCE_BUDGET - bank->bytes ? malloc(sizeof *p + len) : NULL;
    if (!p) {
        complain(m, true, "audio.stream_budget", "file", "no room for this compressed stream", "up to 128 MiB across active and saved sources", "reuse a source or start a fresh session", "%zu bytes", len);
        return NULL;
    }
    *p = (Source){ .next = bank->sources, .size = len, .key = source_key(file, len) };
    memcpy(p->bytes, file, len);
    for (Source *old = bank->sources; old; old = old->next) if (old->key == p->key) {
        free(p);
        complain(m, true, "audio.stream_key", "file", "stream source identifier collision", "distinct source identifiers", "export the file again", "%zu bytes", len);
        return NULL;
    }
    bank->sources = p;
    bank->bytes += len;
    return p;
}

static Stream *available_stream(Mixer *m, const SaStreamDesc *desc, size_t count) {
    sweep_streams(m);
    if (!count || !bus_enabled(m, desc->bus) || !desc->target_frames || desc->target_frames > SA_STREAM_CAPACITY ||
        !(desc->gain >= 0 && desc->gain <= MAX_GAIN)) {
        complain(m, true, "audio.bad_stream", "stream", "invalid stream descriptor", "active bus, gain 0 to 4 and target 1 to 16384 frames", "check bus, gain and target_frames", "bus %u gain %g target %u", count ? desc->bus : 0, count ? desc->gain : 0, count ? desc->target_frames : 0);
        return NULL;
    }
    for (int i = 0; i < SA_STREAMS; ++i) if (!atomic_load(&m->streams.slots[i].state)) return &m->streams.slots[i];
    complain(m, true, "audio.stream_full", "stream", "all stream slots are in use", "at most eight streams", "close unused streams and allow their fades to finish", "%u streams", SA_STREAMS);
    return NULL;
}

static void init_stream(Stream *s, uint32_t id, SaStreamDesc desc, uint32_t channels, uint32_t rate,
                        SaStreamPlayback play, Source *source, SaDecoder *decoder) {
    // Do not clear the ring or write state non-atomically. Head == tail
    // makes every old frame unreachable until its producer overwrites it.
    s->id = id;
    s->channels = channels;
    s->rate = rate;
    s->desc = desc;
    s->play = play;
    s->source = source;
    if (source) source->users++;
    s->decoder = decoder;
    s->decoder_bytes = decoder ? sa_decoder_bytes(decoder) : 0;
    s->closing = false;
    s->deadline = s->fade = 0;
    s->target_gain = desc.gain;
    atomic_store(&s->head, 0);
    atomic_store(&s->tail, 0);
    atomic_store(&s->eof, false);
    atomic_store(&s->broken, false);
    atomic_store(&s->underruns, 0);
    atomic_store(&s->consumed, 0);
    s->step = step_of(rate, 1);
    s->start_at = desc.start_frame;
    s->scheduled = desc.start_frame != 0;
    s->stop_at = s->stop_fade = s->phase = 0;
    s->pending = s->started = s->stopping = s->starved = false;
    s->previous[0] = s->previous[1] = s->last[0] = s->last[1] = 0;
    s->gain = (Ramp){ .now = desc.gain, .to = desc.gain };
    s->signal = (Ramp){ .now = 1, .to = 1 };
}

static uint32_t publish_stream(Mixer *m, Stream *s, SaStreamDesc desc, uint32_t channels, uint32_t rate,
                               SaStreamPlayback play, Source *source, SaDecoder *decoder) {
    Streams *bank = &m->streams;
    uint32_t id = ++bank->last_id;
    if (!id) id = ++bank->last_id;
    if (bank->guard) SDL_LockMutex(bank->guard);
    // A callback may have retired another slot between sweep and selection.
    forget_decoder(s);
    init_stream(s, id, desc, channels, rate, play, source, decoder);
    // The callback may already have drained this block's orders. Do not
    // consume a frame until the preceding rack is in effect.
    s->wait_until = atomic_load_explicit(&m->tail, memory_order_relaxed);
    s->pending = true;
    atomic_store_explicit(&s->state, desc.start_frame ? STREAM_SCHEDULED : STREAM_PRIMING, memory_order_release);
    if (bank->guard) SDL_UnlockMutex(bank->guard);
    return id;
}

uint32_t sausage_audio_open_pcm_stream(uint64_t h, uint32_t channels, uint32_t rate, const SaStreamDesc *desc, size_t count) {
    Mixer *m = mixer_of(h);
    if (channels < 1 || channels > 2 || rate < 4000 || rate > 192000) {
        complain(m, true, "audio.bad_format", "stream", "unsupported PCM format", "mono or stereo at 4000 to 192000 Hz", "convert the producer to a supported format", "%u channels at %u Hz", channels, rate);
        return 0;
    }
    Stream *s = available_stream(m, desc, count);
    return s ? publish_stream(m, s, *desc, channels, rate, (SaStreamPlayback){0}, NULL, NULL) : 0;
}

uint32_t sausage_audio_open_ogg_stream(uint64_t h, const uint8_t *file, size_t len, const SaStreamDesc *desc, size_t count,
                                       const SaStreamPlayback *playback, size_t playback_count) {
    Mixer *m = mixer_of(h);
    Stream *s = available_stream(m, desc, count);
    if (!s || !start_worker(m)) return 0;
    Source *source = keep_source(m, file, len);
    if (!source) return 0;
    SaStreamPlayback play = playback_count ? *playback : (SaStreamPlayback){0};
    SoundFault why = { 0 };
    SaDecoder *d = sa_decoder_open(source->bytes, len, play, &why);
    uint64_t bytes = d ? sa_decoder_bytes(d) : 0;
    for (int i = 0; i < SA_STREAMS; ++i) bytes += m->streams.slots[i].decoder_bytes;
    if (!d || bytes > DECODER_BUDGET) {
        if (!d) complain(m, true, why.code, "playback", why.message, why.expected, why.fix, "%s", why.actual);
        else complain(m, true, "audio.decoder_budget", "file", "decoder storage exhausted", "up to 32 MiB of decoder storage", "close unused streams", "%llu bytes", (unsigned long long)bytes);
        sa_decoder_close(d);
        sweep_streams(m);
        return 0;
    }
    return publish_stream(m, s, *desc, sa_decoder_channels(d), sa_decoder_rate(d), play, source, d);
}

static Stream *find_stream(Mixer *m, uint32_t id) {
    for (int i = 0; i < SA_STREAMS; ++i) {
        Stream *s = &m->streams.slots[i];
        if (atomic_load_explicit(&s->state, memory_order_acquire) && s->id == id && !s->closing) return s;
    }
    return NULL;
}

uint32_t sausage_audio_stream_room(uint64_t h, uint32_t id) {
    Stream *s = find_stream(mixer_of(h), id);
    return s && !s->decoder ? SA_STREAM_CAPACITY - queued(s) : 0;
}

uint32_t sausage_audio_push_pcm(uint64_t h, uint32_t id, const float *samples, size_t count) {
    Mixer *m = mixer_of(h);
    Stream *s = find_stream(m, id);
    if (!s || s->decoder) return 0;
    if (count % s->channels) {
        complain(m, true, "audio.bad_format", "samples", "incomplete PCM frame", "whole interleaved frames", "submit both channels of the last stereo frame", "%zu samples", count);
        return 0;
    }
    for (size_t k = 0; k < count; ++k) if (!(fabsf(samples[k]) <= 1)) {
        complain(m, true, "audio.bad_sample", "samples", "invalid PCM sample", "finite samples from -1 to 1", "check the producer output before pushing", "%g at sample %zu", samples[k], k);
        return 0;
    }
    uint32_t tail = atomic_load_explicit(&s->tail, memory_order_relaxed);
    uint32_t free_frames = SA_STREAM_CAPACITY - queued(s);
    uint32_t n = (uint32_t)SDL_min(count / s->channels, free_frames);
    for (uint32_t i = 0; i < n; ++i) {
        float *pair = s->data[(tail + i) & STREAM_MASK];
        pair[0] = samples[i * s->channels];
        pair[1] = samples[(i + 1) * s->channels - 1];
    }
    atomic_store_explicit(&s->tail, tail + n, memory_order_release);
    return n;
}

void sausage_audio_set_stream_gain(uint64_t h, uint32_t id, float gain, float seconds) {
    Mixer *m = mixer_of(h);
    Stream *s = find_stream(m, id);
    static const char *const names[] = { "gain", "fade" };
    if (!s || !finite_all(m, (float[]){gain, seconds}, names, 2)) return;
    gain = within(m, "gain", gain, 0, MAX_GAIN);
    if (give(m, (Order){ .kind = STREAM_GAIN, .slot = (uint32_t)(s - m->streams.slots), .gen = id, .gain = gain, .frames = fade_frames(m, seconds) }))
        s->target_gain = gain;
}

void sausage_audio_close_stream(uint64_t h, uint32_t id, float seconds, uint64_t when) {
    Mixer *m = mixer_of(h);
    Stream *s = find_stream(m, id);
    if (!s) return;
    if (when && s->deadline) {
        complain(m, true, "audio.schedule_full", "stop_frame", "a close is already pending", "one close per stream", "close immediately to cancel the deadline", "%u", id);
        return;
    }
    uint32_t fade = fade_frames(m, seconds);
    if (give(m, (Order){ .kind = STREAM_CLOSE, .slot = (uint32_t)(s - m->streams.slots), .gen = id, .frames = fade, .when = when })) {
        s->closing = !when;
        s->deadline = when;
        s->fade = fade;
    }
}

uint32_t sausage_audio_streams(uint64_t h, SaStreamView *out, size_t count) {
    Mixer *m = mixer_of(h);
    sweep_streams(m);
    uint32_t n = 0;
    for (int i = 0; i < SA_STREAMS && n < count; ++i) {
        Stream *s = &m->streams.slots[i];
        uint32_t state = atomic_load(&s->state);
        if (!state) continue;
        uint32_t have = queued(s);
        out[n++] = (SaStreamView){ s->id, s->desc.bus, state, s->channels, s->rate, SA_STREAM_CAPACITY,
            s->desc.target_frames, have, SA_STREAM_CAPACITY - have, atomic_load(&s->underruns), atomic_load(&s->consumed) };
    }
    return n;
}

// --- consumer ---

static void stream_control(Mixer *m, const Order *o) {
    Stream *s = &m->streams.slots[o->slot];
    if (!atomic_load_explicit(&s->state, memory_order_acquire) || s->id != o->gen || s->stopping) return;
    if (o->kind == STREAM_GAIN) ramp_to(&s->gain, o->gain, o->frames);
    else {
        s->stop_at = o->when;
        s->stop_fade = o->frames;
    }
}

static void prime_offline(Mixer *m, uint32_t frames) {
    for (int i = 0; i < SA_STREAMS; ++i) {
        Stream *s = &m->streams.slots[i];
        if (!atomic_load(&s->state) || !s->decoder) continue;
        // Include the cubic lookahead even when a caller chose a tiny target.
        uint32_t needed = (uint32_t)((s->phase + frames * s->step) >> 32) + 3;
        refill(s, SDL_max(s->desc.target_frames, needed));
    }
}

static uint32_t consume(Stream *s, Mixer *m, float *out, uint64_t now, uint32_t frames) {
    bool eof = atomic_load_explicit(&s->eof, memory_order_acquire);
    uint32_t head = atomic_load_explicit(&s->head, memory_order_relaxed);
    uint32_t tail = atomic_load_explicit(&s->tail, memory_order_acquire);
    uint32_t initial = head;
    bool ended = false;
    if (s->start_at && s->start_at < now) {
        atomic_fetch_add_explicit(&m->late_events, 1, memory_order_relaxed);
        s->start_at = now;
    }
    for (uint32_t f = 0; f < frames; ++f, ++now) {
        if (s->stop_fade && now >= s->stop_at) {
            if (s->start_at > now || (!s->started && head == tail)) {
                ended = true;
                break;
            }
            s->stopping = true;
            ramp_to(&s->gain, 0, s->stop_fade);
            s->stop_fade = 0;
        }
        if (now < s->start_at) continue;
        uint32_t have = tail - head;
        if (!have && eof) {
            ended = true;
            break;
        }
        if (!s->started && !s->scheduled && !have) continue; // initial priming
        s->scheduled = false;
        s->started = true;
        s->start_at = 0;
        uint64_t next = s->phase + s->step;
        uint32_t advance = (uint32_t)(next >> 32);
        if (!have || (!eof && have < advance)) {
            if (!s->starved) {
                s->starved = true;
                ramp_to(&s->signal, 0, RAMP);
                atomic_fetch_add_explicit(&s->underruns, 1, memory_order_relaxed);
                atomic_fetch_add_explicit(&m->underruns, 1, memory_order_relaxed);
            }
        } else {
            if (s->starved) {
                s->starved = false;
                ramp_to(&s->signal, 1, RAMP);
            }
            float t = (float)s->phase * (1.0f / 4294967296.0f);
            advance = SDL_min(advance, have);
            for (int c = 0; c < 2; ++c) {
                float x = s->data[head & STREAM_MASK][c];
                float y = have >= 2 ? s->data[(head + 1) & STREAM_MASK][c] : 0;
                float z = have >= 3 ? s->data[(head + 2) & STREAM_MASK][c] : 0;
                s->last[c] = cubic(s->previous[c], x, y, z, t);
                if (advance) s->previous[c] = s->data[(head + advance - 1) & STREAM_MASK][c];
            }
            s->phase = (uint32_t)next;
            head += advance;
        }
        for (int c = 0; c < 2; ++c) out[2 * f + c] += s->last[c] * s->gain.now * s->signal.now;
        ramp_on(&s->signal, 1);
        ramp_on(&s->gain, 1);
        if (s->stopping && !s->gain.left) {
            ended = true;
            break;
        }
    }
    atomic_store_explicit(&s->head, head, memory_order_release);
    atomic_fetch_add_explicit(&s->consumed, head - initial, memory_order_relaxed);
    if (ended || (eof && head == tail)) return STREAM_IDLE;
    if (s->stopping) return STREAM_STOPPING;
    if (s->scheduled) return STREAM_SCHEDULED;
    if (!s->started) return STREAM_PRIMING;
    return s->starved ? STREAM_STARVED : STREAM_PLAYING;
}

static void mix_streams(Mixer *m, uint64_t now, uint32_t frames) {
    Streams *bank = &m->streams;
    for (int i = 0; i < SA_STREAMS; ++i) {
        Stream *s = &bank->slots[i];
        if (bank->tail_at[i]) {
            float *out = m->mixes[bank->tail_bus[i]];
            uint32_t n = SDL_min(frames, bank->tail_at[i]);
            uint32_t offset = CUT - bank->tail_at[i];
            for (uint32_t k = 0; k < 2 * n; ++k) out[k] += bank->tails[i][2 * offset + k];
            bank->tail_at[i] -= n;
        }
        if (!atomic_load_explicit(&s->state, memory_order_acquire)) continue;
        if (s->pending) {
            uint32_t head = atomic_load_explicit(&m->head, memory_order_relaxed);
            if ((int32_t)(head - s->wait_until) < 0) continue;
            s->pending = false;
        }
        uint32_t state = consume(s, m, m->mixes[s->desc.bus], now, frames);
        // The game thread is free to reuse this slot as soon as we publish IDLE.
        atomic_store_explicit(&s->state, state, memory_order_release);
    }
}

// --- rewind ---

static uint64_t deadline_after(uint64_t now, uint64_t delay) {
    return delay > UINT64_MAX - now ? UINT64_MAX : now + delay;
}

static void save_streams(Mixer *m, SavedStream *out, uint64_t now) {
    for (int i = 0; i < SA_STREAMS; ++i) {
        Stream *s = &m->streams.slots[i];
        if (!atomic_load(&s->state) || s->closing || s->stopping) continue;
        SavedStream *v = &out[i];
        v->id = s->id;
        v->channels = s->channels;
        v->rate = s->rate;
        v->desc.bus = s->desc.bus;
        v->desc.target_frames = s->desc.target_frames;
        v->desc.gain = s->target_gain;
        v->pending_start = s->scheduled;
        v->desc.start_frame = s->start_at > now ? s->start_at - now : 0;
        v->play = s->play;
        v->stop_after = s->deadline > now ? s->deadline - now : 0;
        v->fade = s->fade;
        if (s->source) {
            s->source->saved = true;
            v->source = s->source->key;
            v->consumed = atomic_load(&s->consumed);
            v->phase = s->phase;
            memcpy(v->previous, s->previous, sizeof v->previous);
            v->gain = s->gain;
        }
    }
}

static bool prepare_streams(Mixer *m, const SaRack *rack, const SavedStream *saved, Reopen *prepared) {
    uint64_t bytes = 0;
    for (int i = 0; i < SA_STREAMS; ++i) {
        const SavedStream *v = &saved[i];
        if (!v->id) continue;
        for (int j = 0; j < i; ++j) if (saved[j].id == v->id) return false;
        if (v->channels < 1 || v->channels > 2 || v->rate < 4000 || v->rate > 192000 || v->desc.bus >= SA_BUSES ||
            (v->desc.bus >= 5 && !rack->buses[v->desc.bus].binding) || !(v->desc.gain >= 0 && v->desc.gain <= MAX_GAIN) ||
            !v->desc.target_frames || v->desc.target_frames > SA_STREAM_CAPACITY || v->fade > MAX_SECONDS * SA_RATE ||
            (v->stop_after && !v->fade) || v->pending_start > 1 || (v->desc.start_frame && !v->pending_start)) return false;
        if (!v->source) continue;
        if (!(fabsf(v->previous[0]) <= 1 && fabsf(v->previous[1]) <= 1 &&
              v->gain.now >= 0 && v->gain.now <= MAX_GAIN && v->gain.to >= 0 && v->gain.to <= MAX_GAIN &&
              fabsf(v->gain.step) <= MAX_GAIN && v->gain.left <= SA_RATE * MAX_SECONDS)) return false;
        Source *p = m->streams.sources;
        while (p && p->key != v->source) p = p->next;
        if (!p || !start_worker(m)) return false;
        SoundFault why = { 0 };
        SaDecoder *d = sa_decoder_open(p->bytes, p->size, v->play, &why);
        prepared[i] = (Reopen){ p, d };
        if (!d || sa_decoder_channels(d) != v->channels || sa_decoder_rate(d) != v->rate ||
            !sa_decoder_seek(d, v->consumed)) return false;
        bytes += sa_decoder_bytes(d);
    }
    return bytes <= DECODER_BUDGET;
}

static void discard_prepared(Reopen *prepared) {
    for (int i = 0; i < SA_STREAMS; ++i) sa_decoder_close(prepared[i].decoder);
}

// Both the decoder worker and callback are quiescent during this swap.
// New decoders were opened and sought before taking either lock.
static void restore_streams(Mixer *m, const SavedStream *saved, Reopen *prepared, uint64_t now) {
    Streams *bank = &m->streams;
    for (int i = 0; i < SA_STREAMS; ++i) {
        Stream *s = &bank->slots[i];
        const SavedStream *v = &saved[i];
        bool active = atomic_load(&s->state) != STREAM_IDLE;
        bool same = active && s->id == v->id && s->source == prepared[i].source && s->desc.bus == v->desc.bus &&
                    !memcmp(&s->play, &v->play, sizeof s->play);
        bool keep = same && m->stream && s->source && !s->stopping && !s->closing && !v->pending_start && !s->scheduled;
        bank->tail_at[i] = 0;
        if (!keep) {
            if (active && !same && s->started) {
                memset(bank->tails[i], 0, sizeof bank->tails[i]);
                s->stop_at = now;
                s->stop_fade = CUT;
                consume(s, m, bank->tails[i], now, CUT);
                bank->tail_at[i] = CUT;
                bank->tail_bus[i] = s->desc.bus;
            }
            atomic_store(&s->state, STREAM_IDLE);
            SaDecoder *old = s->decoder;
            if (s->source) s->source->users--;
            init_stream(s, v->id, v->desc, v->channels, v->rate, v->play, prepared[i].source, prepared[i].decoder);
            prepared[i].decoder = old; // release after unlocking
            if (!v->id) continue;
            if (s->source) {
                s->phase = v->phase;
                memcpy(s->previous, v->previous, sizeof s->previous);
                atomic_store(&s->consumed, v->consumed);
                if (v->gain.to == v->desc.gain) s->gain = v->gain;
            }
            s->scheduled = v->pending_start != 0;
            s->start_at = s->scheduled ? deadline_after(now, v->desc.start_frame) : 0;
            atomic_store(&s->state, s->scheduled ? STREAM_SCHEDULED : STREAM_PRIMING);
        } else if (s->target_gain != v->desc.gain) {
            s->target_gain = v->desc.gain;
            ramp_to(&s->gain, s->target_gain, RAMP);
        }
        s->deadline = s->stop_at = v->stop_after ? deadline_after(now, v->stop_after) : 0;
        s->fade = s->stop_fade = v->fade;
    }
}
