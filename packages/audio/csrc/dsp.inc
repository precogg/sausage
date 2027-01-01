/* Audio thread. Storage is reserved by the compiler. A release here only acknowledges
 * that a later sweep on the game thread can reclaim the line or plan. */
static float db_gain(float db) { return exp2f(db * (1 / 6.020599913f)); }
static inline float clean(float x) { return fabsf(x) < 1e-15f ? 0 : x; }
static inline float lerp(float x, float y, float t) { return x + (y - x) * t; }
static inline float stereo_peak(const float *x) { return SDL_max(fabsf(x[0]), fabsf(x[1])); }

static inline void target(Ramp *r, float value, bool immediate) {
    if (immediate || r->now == value) *r = (Ramp){ .now = value, .to = value };
    else if (r->to != value) ramp_to(r, value, RAMP);
}

static inline float tick(Ramp *r) {
    float x = r->now;
    ramp_on(r, 1);
    return x;
}

static float effective_cutoff(const SaRoute *route, const SaMixTarget *mix, const SaAudition *a, float hz) {
    if (a->bypass & SA_LOWPASS) return MAX_CUTOFF;
    if (route->effects.mask & SA_LOWPASS) hz = SDL_min(hz, route->effects.lowpass_hz);
    return SDL_min(hz, mix->lowpass_hz);
}

/* 0 when neither the rack nor the mix has one. */
static float effective_highpass(const SaRoute *route, const SaMixTarget *mix, const SaAudition *a) {
    if (a->bypass & SA_HIGHPASS) return 0;
    return SDL_max(route->effects.mask & SA_HIGHPASS ? route->effects.highpass_hz : 0, mix->highpass_hz);
}

/* Where the mix takes this bus. Only ramps move here, never the memory of a filter, delay line or room.
 * What nobody hears need not move slowly. */
static void follow_mix(BusState *s, const SaRoute *route, const SaMixTarget *mix, float highpass_hz, bool immediate) {
    target(&s->level, route->trim * mix->gain, immediate);
    target(&s->room_wet, s->effects.reverb.wet * mix->reverb_wet_scale, immediate);
    target(&s->room_size, mix->reverb_room >= 0 ? mix->reverb_room : s->effects.reverb.room, immediate || !s->stages[5].now);
    for (uint32_t j = 0; j < s->effects.eq_count; ++j)
        target(&s->eq_db[j], SDL_clamp(s->effects.eq[j].db + mix->eq_db[j], -120, 24), immediate || !s->stages[2].now);
    target(&s->stages[0], highpass_hz > 0, immediate);
    if (highpass_hz > 0) s->effects.highpass_hz = highpass_hz;
}

static void drop_delay(BusState *s) {
    if (s->delay) atomic_fetch_sub_explicit(&s->delay->owner.users, 1, memory_order_release);
    s->delay = NULL;
}

static void drop_room(BusState *s) {
    if (s->room) atomic_fetch_sub_explicit(&s->room->owner.users, 1, memory_order_release);
    s->room = NULL;
}

/* A removed stage keeps its last coefficients while its bypass ramp finishes. */
static void configure(BusState *s, const SaEffects *e, const Parameters *p, uint32_t bypass, bool initial) {
    Parameters *d = &s->params;
    if (e->mask & SA_EQ) {
        s->effects.eq_count = e->eq_count;
        memcpy(s->effects.eq, e->eq, sizeof e->eq);
        memcpy(d->alpha, p->alpha, sizeof d->alpha);
        memcpy(d->cosine, p->cosine, sizeof d->cosine);
    }
    if (e->mask & SA_DRIVE) {
        s->effects.drive = e->drive;
        d->pre = p->pre;
        d->post = p->post;
    }
    if (e->mask & SA_DELAY) {
        s->effects.delay = e->delay;
        d->feedback = p->feedback;
        d->feedback_gain = p->feedback_gain;
        d->damping = p->damping;
        bool fresh = initial || !(s->effects.mask & SA_DELAY);
        target(&s->delay_dry, e->delay.dry, fresh);
        for (int j = 0; j < 2; ++j) {
            d->taps[j] = p->taps[j];
            for (int c = 0; c < 2; ++c) target(&s->tap_level[j][c], p->tap_level[j][c], fresh);
        }
    }
    if (e->mask & SA_REVERB) {
        d->predelay = p->predelay;
        d->hipass = p->hipass;
        target(&s->room_dry, e->reverb.dry, initial || !(s->effects.mask & SA_REVERB));
        s->effects.reverb = e->reverb;
    }
    if (e->mask & SA_COMPRESSOR) {
        s->effects.compressor = e->compressor;
        d->threshold = p->threshold;
        d->exponent = p->exponent;
        d->attack = p->attack;
        d->release = p->release;
        d->makeup = p->makeup;
    }
    if (e->mask & SA_LIMITER) d->ceiling = p->ceiling;
    // The highpass also comes from the mix: see follow_mix.
    for (uint32_t j = 1; j < 8; ++j) target(&s->stages[j], !!(e->mask & ~bypass & (1u << j)), initial);
    s->effects.mask = e->mask;
}

static void activate(Mixer *m, Plan *p) {
    Rack *r = &m->rack;
    Plan *old = r->active;
    bool initial = !old || p->restore || !atomic_load_explicit(&m->frames, memory_order_relaxed);
    if (p->restore) {
        m->limit = 1;
        if (m->stream) {
            memcpy(r->before, r->last, sizeof r->before);
            r->transition = (Ramp){ 0 };
            ramp_to(&r->transition, 1, CUT);
        }
    }
    r->active = p;
    r->mix = p->mix;
    for (uint32_t b = 0; b < SA_BUSES; ++b) {
        const SaRoute *route = &p->rack.buses[b];
        BusState *s = &r->state[b];
        bool reset = initial || (old && old->rack.buses[b].binding != route->binding);
        if (reset || p->delay[b] || !s->stages[4].now) drop_delay(s);
        if (reset || p->room[b] || !s->stages[5].now) drop_room(s);
        if (reset) {
            *s = (BusState){ .compressor = 1, .limiter = 1 };
            m->lowpass[b] = (Lowpass){ .to_hz = MAX_CUTOFF, .pitch = { .now = log2f(MAX_CUTOFF) } };
            atomic_store_explicit(&r->tail[b], 0, memory_order_relaxed);
            atomic_store_explicit(&r->compressor[b], 1, memory_order_relaxed);
            atomic_store_explicit(&r->limiter[b], 1, memory_order_relaxed);
        }
        if (p->delay[b]) s->delay = p->delay[b];
        if (p->room[b]) s->room = p->room[b];
        configure(s, &route->effects, &p->params[b], p->controls[b].bypass, reset);
        uint32_t bit = 1u << b;
        target(&s->input, !!(p->inputs & bit), reset);
        target(&s->dry, !!(p->dry & bit), reset);
        if (reset) {
            const SaMixTarget *mix = &p->mix.buses[b];
            target(&s->player, p->controls[b].mute ? 0 : atomic_load_explicit(&m->bus_gain[b], memory_order_relaxed), true);
            follow_mix(s, route, mix, effective_highpass(route, mix, &p->controls[b]), true);
            for (uint32_t j = 0; j < route->send_count; ++j)
                target(&s->sends[j], (p->sends[j] & bit) ? route->sends[j].gain * mix->sends[j] : 0, true);
        } else {
            Ramp prior[2] = { s->sends[0], s->sends[1] };
            const SaRoute *was = &old->rack.buses[b];
            for (uint32_t j = 0; j < route->send_count; ++j) {
                s->sends[j] = (Ramp){ 0 };
                for (uint32_t k = 0; k < was->send_count; ++k)
                    if (was->sends[k].to == route->sends[j].to) s->sends[j] = prior[k];
            }
        }
    }
    if (old) atomic_store_explicit(&old->retired, true, memory_order_release);
    atomic_store_explicit(&r->applied, p->serial, memory_order_release);
}

static void highpass(BusState *s, float *x, uint32_t frames) {
    Lowpass *f = &s->highpass;
    float hz = s->effects.highpass_hz;
    if (f->to_hz != hz) {
        if (!f->to_hz) {
            target(&f->pitch, log2f(hz), true);
            tune(f);
        } else target(&f->pitch, log2f(hz), false);
        f->to_hz = hz;
    }
    for (uint32_t i = 0; i < frames; ++i) {
        if (f->pitch.left) {
            ramp_on(&f->pitch, 1);
            tune(f);
        }
        float blend = tick(&s->stages[0]);
        for (int c = 0; c < 2; ++c) {
            float v3 = *x - f->low[c];
            float band = f->a1 * f->band[c] + f->a2 * v3;
            float low = f->low[c] + f->a2 * f->band[c] + f->a3 * v3;
            f->band[c] = clean(2 * band - f->band[c]);
            f->low[c] = clean(2 * low - f->low[c]);
            *x -= (low + (float)M_SQRT2 * band) * blend;
            ++x;
        }
    }
}

/* A constant-Q peaking biquad (Q = 1). */
static Band shape_band(float alpha, float cosine, float db) {
    float a = db_gain(db * 0.5f), scale = 1 / (1 + alpha / a), mid = -2 * cosine * scale;
    return (Band){ (1 + alpha * a) * scale, mid, (1 - alpha * a) * scale, mid, (1 - alpha / a) * scale };
}

static void equalize(BusState *s, float *x, uint32_t frames) {
    const Parameters *p = &s->params;
    const uint32_t bands = s->effects.eq_count;
    for (uint32_t j = 0; j < bands; ++j) s->bands[j] = shape_band(p->alpha[j], p->cosine[j], s->eq_db[j].now);
    for (uint32_t i = 0; i < frames; ++i) {
        for (uint32_t j = 0; j < bands; ++j) {
            if (!s->eq_db[j].left) continue;
            ramp_on(&s->eq_db[j], 1);
            s->bands[j] = shape_band(p->alpha[j], p->cosine[j], s->eq_db[j].now);
        }
        float wet = tick(&s->stages[2]);
        for (int c = 0; c < 2; ++c) {
            float v = *x;
            for (uint32_t j = 0; j < bands; ++j) {
                const Band *b = &s->bands[j];
                float *z = s->eq[j][c];
                float y = b->b0 * v + z[0];
                z[0] = clean(b->b1 * v - b->a1 * y + z[1]);
                z[1] = clean(b->b2 * v - b->a2 * y);
                v = y;
            }
            *x = lerp(*x, v, wet);
            ++x;
        }
    }
}

static void saturate(BusState *s, float *x, uint32_t frames) {
    float drive = s->effects.drive.amount, keep = s->effects.drive.hf_keep;
    for (uint32_t i = 0; i < frames; ++i) {
        float wet = tick(&s->stages[3]);
        for (int c = 0; c < 2; ++c) {
            float v = *x * s->params.pre;
            s->hf[c] = clean(lerp(s->hf[c], v, 0.45f));
            float t = SDL_clamp(v * (1 + 8 * drive), -3, 3);
            float shaped = t * (27 + t * t) / (27 + 9 * t * t);
            float y = lerp(v, shaped + keep * (v - s->hf[c]), drive);
            *x = lerp(*x, y * s->params.post, wet);
            ++x;
        }
    }
}

static inline uint32_t behind(uint32_t at, uint32_t n, uint32_t size) {
    return at >= n ? at - n : at + size - n;
}

static void delay_block(BusState *s, float *x, uint32_t frames) {
    DelayLine *d = s->delay;
    const Parameters *p = &s->params;
    uint32_t gap = SDL_max(p->feedback, SDL_max(p->taps[0], p->taps[1]));
    for (uint32_t i = 0; i < frames; ++i, x += 2) {
        float *write = d->data[d->at];
        float dry = tick(&s->delay_dry), blend = tick(&s->stages[4]);
        float y[2] = { x[0] * dry, x[1] * dry };
        for (int c = 0; c < 2; ++c) {
            float echo = 0;
            if (p->feedback && p->feedback <= d->valid) {
                float read = d->data[behind(d->at, p->feedback, DELAY_FRAMES)][c];
                d->damp[c] = clean(lerp(d->damp[c], read, p->damping));
                echo = d->damp[c] * p->feedback_gain;
            }
            write[c] = clean(x[c] + echo);
        }
        for (uint32_t j = 0; j < s->effects.delay.tap_count; ++j) {
            const float *read = d->data[behind(d->at, p->taps[j], DELAY_FRAMES)];
            for (int c = 0; c < 2; ++c) {
                float gain = tick(&s->tap_level[j][c]);
                if (p->taps[j] <= d->valid) y[c] += read[c] * gain;
            }
        }
        for (int c = 0; c < 2; ++c) x[c] = lerp(x[c], y[c], blend);
        if (++d->at == DELAY_FRAMES) d->at = 0;
        if (d->valid < DELAY_FRAMES - 1) d->valid++;
        if (stereo_peak(write) >= TAIL_FLOOR) d->remaining = gap;
        else if (d->remaining) --d->remaining;
        if (!d->remaining) {
            d->valid = 0; // no need to erase 768 KiB in the callback
            d->damp[0] = d->damp[1] = 0;
        }
    }
}

/* Parallel damped combs followed by serial diffusers. The right lines have
 * different lengths. Spread interpolates between their mean and full stereo. */
static void room_block(BusState *s, float *x, uint32_t frames) {
    static const uint32_t lengths[8] = { 1215, 1293, 1390, 1476, 1548, 1623, 1695, 1760 };
    static const uint32_t diffusion[4] = { 606, 480, 371, 245 };
    Room *r = s->room;
    const SaReverb *fx = &s->effects.reverb;
    const Parameters *p = &s->params;
    float damping = fx->damping * 0.9f;
    for (uint32_t i = 0; i < frames; ++i, x += 2) {
        float y[2], energy = 0, feedback = 0.7f + 0.27f * tick(&s->room_size);
        if (stereo_peak(x) >= TAIL_FLOOR) r->remaining = p->predelay + 1801;
        const float *pre = r->pre[behind(r->pre_at, p->predelay, PRE_FRAMES)];
        for (int c = 0; c < 2; ++c) {
            r->pre[r->pre_at][c] = x[c];
            r->low[c] = p->hipass ? clean(lerp(r->low[c], pre[c], p->hipass)) : 0;
            float input = (pre[c] - r->low[c]) * 0.03f;
            float sum = 0;
            for (int j = 0; j < 8; ++j) {
                uint32_t *at = &r->comb_at[c][j];
                float *line = &r->comb[c][j][*at];
                sum += *line;
                float v = clean(lerp(*line, r->damp[c][j], damping));
                r->damp[c][j] = v;
                *line = clean(input + feedback * v);
                energy += fabsf(*line);
                if (++*at == lengths[j] + 25u * c) *at = 0;
            }
            for (int j = 0; j < 4; ++j) {
                uint32_t *at = &r->pass_at[c][j];
                float *line = &r->pass[c][j][*at], prior = *line;
                *line = clean(sum + 0.5f * prior);
                sum = prior - sum;
                energy += fabsf(*line);
                if (++*at == diffusion[j] + 25u * c) *at = 0;
            }
            y[c] = sum;
        }
        if (++r->pre_at == PRE_FRAMES) r->pre_at = 0;
        if (energy >= TAIL_FLOOR) r->remaining = SDL_max(1801u, r->remaining);
        else if (r->remaining) --r->remaining;
        float center = (y[0] + y[1]) * 0.5f;
        float dry = tick(&s->room_dry), wet = tick(&s->room_wet), blend = tick(&s->stages[5]);
        for (int c = 0; c < 2; ++c) x[c] = lerp(x[c], dry * x[c] + wet * lerp(center, y[c], fx->spread), blend);
    }
}

static void clear_room(Room *room) {
    // Only the callback mutates line contents. Never zero the shared owner header.
    memset(room->pre, 0, sizeof *room - offsetof(Room, pre));
}

static bool filter_tail(const Lowpass *f) {
    return f->pitch.left || stereo_peak(f->low) >= TAIL_FLOOR || stereo_peak(f->band) >= TAIL_FLOOR;
}

static bool moving(const BusState *s, const Lowpass *low) {
    if (s->level.left || s->dry.left || s->input.left || s->player.left || low->pitch.left) return true;
    for (int i = 0; i < 8; ++i) if (i != 1 && s->stages[i].left) return true;
    if (s->stages[0].now && s->highpass.pitch.left) return true;
    if (s->stages[2].now) for (uint32_t j = 0; j < s->effects.eq_count; ++j) if (s->eq_db[j].left) return true;
    if (s->stages[4].now) {
        if (s->delay_dry.left) return true;
        for (uint32_t j = 0; j < s->effects.delay.tap_count; ++j)
            if (s->tap_level[j][0].left || s->tap_level[j][1].left) return true;
    }
    return s->stages[5].now && (s->room_dry.left || s->room_wet.left || s->room_size.left);
}

static bool bus_tail(BusState *s, Lowpass *low) {
    if (s->delay && s->delay->remaining) return true;
    if (s->room && s->room->remaining) return true;
    if (s->compressor < 1 || s->limiter < 1) return true;
    if ((low->wet && filter_tail(low)) || (s->stages[0].now && filter_tail(&s->highpass))) return true;
    if (s->stages[3].now && stereo_peak(s->hf) >= TAIL_FLOOR) return true;
    if (s->stages[2].now) for (uint32_t j = 0; j < s->effects.eq_count; ++j)
        if (stereo_peak(s->eq[j][0]) >= TAIL_FLOOR || stereo_peak(s->eq[j][1]) >= TAIL_FLOOR) return true;
    return false;
}

static bool stage(const BusState *s, uint32_t n) { return s->stages[n].now || s->stages[n].left; }

static void inserts(BusState *s, Lowpass *low, uint64_t cutoff, float *x, uint32_t frames) {
    if (stage(s, 0)) highpass(s, x, frames);
    else if (s->highpass.to_hz) s->highpass = (Lowpass){ 0 }; // so that the next one starts afresh
    lowpass(low, cutoff, x, frames);
    if (stage(s, 2)) equalize(s, x, frames);
    if (stage(s, 3)) saturate(s, x, frames);
    if (stage(s, 4)) delay_block(s, x, frames);
    if (stage(s, 5)) room_block(s, x, frames);
    if (!stage(s, 4) && s->delay) {
        s->delay->valid = s->delay->remaining = 0;
        s->delay->damp[0] = s->delay->damp[1] = 0;
        if (!(s->effects.mask & SA_DELAY)) drop_delay(s);
    }
    if (!stage(s, 5) && s->room) {
        if (!(s->effects.mask & SA_REVERB)) drop_room(s);
        else if (s->room->remaining) clear_room(s->room);
    }
}

static float dynamics(BusState *s, const float *detector) {
    const Parameters *p = &s->params;
    float peak = stereo_peak(detector);
    float want = peak > p->threshold ? powf(peak / p->threshold, p->exponent) : 1;
    float speed = want < s->compressor ? p->attack : p->release;
    s->compressor += (want - s->compressor) * speed;
    if (want == 1 && s->compressor > 0.99999f) s->compressor = 1;
    return lerp(1, s->compressor * p->makeup, tick(&s->stages[6]));
}

static float limit_bus(BusState *s, float peak) {
    float ceiling = s->params.ceiling;
    if (s->limiter * peak > ceiling) s->limiter = ceiling / peak;
    float gain = lerp(1, s->limiter, tick(&s->stages[7]));
    s->limiter += (1 - s->limiter) * RECOVER;
    if (s->limiter > 0.999f) s->limiter = 1;
    return gain;
}

static bool has_input(const float *x, uint32_t frames) {
    for (uint32_t i = 0; i < frames * 2; ++i) if (x[i]) return true;
    return false;
}

static void run_bus(Mixer *m, uint32_t b, uint32_t frames) {
    Rack *r = &m->rack;
    const Plan *p = r->active;
    const SaRoute *route = &p->rack.buses[b];
    const SaMixTarget *mix = &r->mix.buses[b];
    BusState *s = &r->state[b];
    Lowpass *low = &m->lowpass[b];
    float *x = m->mixes[b];
    uint64_t raw = atomic_load_explicit(&m->bus_lowpass[b], memory_order_relaxed);
    float hz = effective_cutoff(route, mix, &p->controls[b], cutoff_of(raw));
    float bottom = effective_highpass(route, mix, &p->controls[b]);
    follow_mix(s, route, mix, bottom, false);
    bool sends_moving = false;
    for (uint32_t j = 0; j < route->send_count; ++j) {
        float gain = (p->sends[j] & (1u << b)) ? route->sends[j].gain * mix->sends[j] : 0;
        target(&s->sends[j], gain, false);
        sends_moving |= s->sends[j].left != 0;
    }
    bool compress = stage(s, 6), limit = stage(s, 7);
    uint32_t by = compress ? s->effects.compressor.by : b;
    const float *detector = m->mixes[by];
    if (!s->tail && !sends_moving && !moving(s, low) && hz == low->to_hz && !(bottom > 0 && bottom != s->highpass.to_hz) && !has_input(x, frames)
        && (by == b || !has_input(detector, frames))) return;

    uint32_t ramp = hz == cutoff_of(raw) ? (uint32_t)raw : RAMP;
    inserts(s, low, pack_lowpass(hz, ramp), x, frames);
    float peak = 0;
    uint32_t clips = 0;
    for (uint32_t i = 0; i < frames; ++i) {
        float *frame = x + 2 * i;
        float gain = tick(&s->level) * r->player[b][i];
        if (compress) gain *= dynamics(s, detector + 2 * i);
        // Bound even a long chain of overdriven EQs before it can overflow another stage.
        frame[0] = SDL_clamp(frame[0] * gain, -1e12f, 1e12f);
        frame[1] = SDL_clamp(frame[1] * gain, -1e12f, 1e12f);
        float loud = stereo_peak(frame);
        clips += loud > 1;
        if (limit) {
            float scale = limit_bus(s, loud);
            frame[0] *= scale;
            frame[1] *= scale;
            loud *= scale;
        }
        peak = SDL_max(peak, loud);
        if (b) {
            float *parent = m->mixes[route->parent] + 2 * i;
            float dry = tick(&s->dry);
            parent[0] += frame[0] * dry;
            parent[1] += frame[1] * dry;
        }
    }
    for (uint32_t j = 0; j < route->send_count; ++j) {
        float *dest = m->mixes[route->sends[j].to];
        for (uint32_t i = 0; i < frames; ++i) {
            float gain = tick(&s->sends[j]);
            for (uint32_t mask = p->inherit[b][j]; mask; mask &= mask - 1)
                gain *= r->player[__builtin_ctz(mask)][i];
            dest[2 * i] += x[2 * i] * gain;
            dest[2 * i + 1] += x[2 * i + 1] * gain;
        }
    }
    if (!stage(s, 6)) s->compressor = 1;
    if (!stage(s, 7)) s->limiter = 1;
    bool tail = bus_tail(s, low);
    if (!tail) {
        if (s->tail && s->room) clear_room(s->room);
        if (!moving(s, low)) {
            memset(s->eq, 0, sizeof s->eq);
            memset(s->hf, 0, sizeof s->hf);
            memset(low->low, 0, sizeof low->low);
            memset(low->band, 0, sizeof low->band);
            memset(s->highpass.low, 0, sizeof s->highpass.low);
            memset(s->highpass.band, 0, sizeof s->highpass.band);
        }
    }
    s->tail = tail;
    atomic_store_explicit(&r->tail[b], tail, memory_order_relaxed);
    atomic_store_explicit(&r->compressor[b], s->compressor, memory_order_relaxed);
    atomic_store_explicit(&r->limiter[b], s->limiter, memory_order_relaxed);
    if (clips) atomic_fetch_add_explicit(&r->clips[b], clips, memory_order_relaxed);
    raise_to(&m->bus_peak[b], peak);
}

static void run_rack(Mixer *m, float *out, uint32_t frames) {
    uint64_t start = SDL_GetTicksNS();
    Rack *r = &m->rack;
    const Plan *p = r->active;
    // A target for an as-yet unconsumed plan stays in front until that plan
    // arrives. Each plan also carries the target current at publication.
    if (atomic_load_explicit(&r->middle, memory_order_acquire) & 4u)
        r->front = atomic_exchange_explicit(&r->middle, r->front, memory_order_acq_rel) & 3u;
    if (r->version[r->front] == p->serial) r->mix = r->updates[r->front];
    // Resolve every ancestor's ramp once, before any child sends. Solo gates direct
    // input separately so that descendants can still use the bus as an output.
    for (uint32_t j = 0; j < p->count; ++j) {
        uint32_t b = p->order[j];
        BusState *s = &r->state[b];
        float gain = p->controls[b].mute ? 0 : atomic_load_explicit(&m->bus_gain[b], memory_order_relaxed);
        target(&s->player, gain, false);
        for (uint32_t i = 0; i < frames; ++i) r->player[b][i] = tick(&s->player);
        if (s->input.left || !s->input.now) {
            for (uint32_t i = 0; i < frames; ++i) {
                float input = tick(&s->input);
                m->mixes[b][2 * i] *= input;
                m->mixes[b][2 * i + 1] *= input;
            }
        }
    }
    for (uint32_t j = 0; j < p->count; ++j) run_bus(m, p->order[j], frames);
    memcpy(out, m->mixes[0], frames * 2 * sizeof(float));
    uint32_t us = (uint32_t)((SDL_GetTicksNS() - start) / 1000);
    if (us > atomic_load_explicit(&r->worst_us, memory_order_relaxed)) atomic_store_explicit(&r->worst_us, us, memory_order_relaxed);
}
