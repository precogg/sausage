/* Game thread only. Compile a complete replacement before giving any part of it to the callback. */
static bool declared(const SaRack *rack, uint32_t b) {
    return b < 5 || (b < SA_BUSES && rack->buses[b].binding);
}

static bool bus_enabled(Mixer *m, uint32_t b) { return declared(&m->rack.latest->rack, b); }

static bool rack_error(Mixer *m, const char *code, uint32_t b, const char *field, const char *expected, double value) {
    m->counts.refused++;
    complain(m, true, code, field, "the mixer kept its previous settings", expected,
             "check the bus, its routes and effect parameters", "bus %u, %g", b, value);
    return false;
}

static bool between(float x, float lo, float hi) { return x >= lo && x <= hi; }

static bool validate_effects(Mixer *m, uint32_t b, const SaEffects *e) {
#define REQUIRE(test, field, range) do { if (!(test)) return rack_error(m, "audio.bad_effect", b, #field, range, e->field); } while (0)
#define CHECK(field, lo, hi) REQUIRE(between(e->field, lo, hi), field, #lo " to " #hi)
    REQUIRE(e->mask <= 255, mask, "a known effect mask");
    if (e->mask & SA_HIGHPASS) CHECK(highpass_hz, 20, 20000);
    if (e->mask & SA_LOWPASS) CHECK(lowpass_hz, 20, 20000);
    if (e->mask & SA_EQ) {
        CHECK(eq_count, 1, 3);
        for (uint32_t j = 0; j < e->eq_count; ++j) {
            CHECK(eq[j].hz, 20, 20000);
            CHECK(eq[j].db, -120, 24);
        }
    }
    if (e->mask & SA_DRIVE) {
        CHECK(drive.pre_db, -120, 24);
        CHECK(drive.post_db, -120, 24);
        CHECK(drive.amount, 0, 1);
        CHECK(drive.hf_keep, 0, 1);
    }
    if (e->mask & SA_DELAY) {
        CHECK(delay.dry, 0, 4);
        CHECK(delay.tap_count, 1, 2);
        for (uint32_t j = 0; j < e->delay.tap_count; ++j) {
            CHECK(delay.taps[j].ms, 0, 2000);
            CHECK(delay.taps[j].db, -120, 24);
            CHECK(delay.taps[j].pan, -1, 1);
        }
        CHECK(delay.feedback_ms, 0, 2000);
        if (e->delay.feedback_ms > 0) {
            REQUIRE(e->delay.feedback_db >= -120 && e->delay.feedback_db < -0.5f, delay.feedback_db, "-120 to below -0.5 dB");
            CHECK(delay.lowpass_hz, 20, 20000);
        }
    }
    if (e->mask & SA_REVERB) {
        CHECK(reverb.room, 0, 1);
        CHECK(reverb.damping, 0, 1);
        CHECK(reverb.spread, 0, 1);
        REQUIRE(!e->reverb.hipass_hz || between(e->reverb.hipass_hz, 20, 20000), reverb.hipass_hz, "0 or 20 to 20000");
        CHECK(reverb.predelay_ms, 0, 250);
        CHECK(reverb.dry, 0, 4);
        CHECK(reverb.wet, 0, 4);
    }
    if (e->mask & SA_COMPRESSOR) {
        CHECK(compressor.threshold_db, -120, 24);
        CHECK(compressor.ratio, 1, 1000);
        CHECK(compressor.attack_ms, 0, 600000);
        CHECK(compressor.release_ms, 0, 600000);
        CHECK(compressor.makeup_db, -120, 24);
    }
    if (e->mask & SA_LIMITER) CHECK(ceiling_db, -120, 0);
#undef CHECK
#undef REQUIRE
    return true;
}

static bool validate_mix(Mixer *m, const SaMix *mix) {
    for (uint32_t b = 0; b < SA_BUSES; ++b) {
        const SaMixTarget *t = &mix->buses[b];
        if (!between(t->gain, 0, 4) || !between(t->lowpass_hz, 20, 20000) || !between(t->reverb_wet_scale, 0, 4)
            || !between(t->sends[0], 0, 4) || !between(t->sends[1], 0, 4)) {
            return rack_error(m, "audio.bad_mix", b, "mix", "20 to 20000 Hz, gains 0 to 4", t->gain);
        }
        if (!(t->highpass_hz <= 0 || between(t->highpass_hz, 20, 20000)))
            return rack_error(m, "audio.bad_mix", b, "mix.highpass_hz", "0, or 20 to 20000", t->highpass_hz);
        for (int j = 0; j < 3; ++j)
            if (!between(t->eq_db[j], -120, 24)) return rack_error(m, "audio.bad_mix", b, "mix.eq_db", "-120 to 24", t->eq_db[j]);
        if (!(t->reverb_room <= 1)) return rack_error(m, "audio.bad_mix", b, "mix.reverb_room", "0 to 1, or less for the rack's own", t->reverb_room);
    }
    return true;
}

static uint32_t samples_ms(float ms) { return (uint32_t)lroundf(ms * (SA_RATE / 1000)); }
static float response(float ms) { return ms > 0 ? -expm1f(-1000 / (ms * SA_RATE)) : 1; }
static float pole(float hz) { return -expm1f(-2 * (float)M_PI * hz / SA_RATE); }

static Parameters prepare(const SaEffects *e) {
    Parameters p = { 0 };
    if (e->mask & SA_EQ) for (uint32_t j = 0; j < e->eq_count; ++j) {
        float w = 2 * (float)M_PI * e->eq[j].hz / SA_RATE;
        p.alpha[j] = sinf(w) * 0.5f;
        p.cosine[j] = cosf(w);
    }
    if (e->mask & SA_DRIVE) {
        p.pre = db_gain(e->drive.pre_db);
        p.post = db_gain(e->drive.post_db);
    }
    if (e->mask & SA_DELAY) {
        for (uint32_t j = 0; j < e->delay.tap_count; ++j) {
            SaTap tap = e->delay.taps[j];
            p.taps[j] = samples_ms(tap.ms);
            p.tap_level[j][0] = db_gain(tap.db) * SDL_min(1, 1 - tap.pan);
            p.tap_level[j][1] = db_gain(tap.db) * SDL_min(1, 1 + tap.pan);
        }
        if (e->delay.feedback_ms > 0) {
            p.feedback = SDL_max(1u, samples_ms(e->delay.feedback_ms));
            p.feedback_gain = db_gain(e->delay.feedback_db);
            p.damping = pole(e->delay.lowpass_hz);
        }
    }
    if (e->mask & SA_REVERB) {
        p.predelay = samples_ms(e->reverb.predelay_ms);
        p.hipass = pole(e->reverb.hipass_hz);
    }
    if (e->mask & SA_COMPRESSOR) {
        p.threshold = db_gain(e->compressor.threshold_db);
        p.exponent = 1 / e->compressor.ratio - 1;
        p.attack = response(e->compressor.attack_ms);
        p.release = response(e->compressor.release_ms);
        p.makeup = db_gain(e->compressor.makeup_db);
    }
    if (e->mask & SA_LIMITER) p.ceiling = db_gain(e->ceiling_db);
    return p;
}

static uint32_t ancestors(const SaRack *rack, uint32_t b) {
    uint32_t bits = 1;
    for (; b; b = rack->buses[b].parent) bits |= 1u << b;
    return bits;
}

/* Slot order breaks ties. An edge can be both a route and a detector dependency. */
static bool compile_graph(Mixer *m, Plan *p) {
    uint32_t incoming[SA_BUSES] = { 0 }, routes[SA_BUSES] = { 0 }, active = 0, solo = 0;
    for (uint32_t b = 0; b < SA_BUSES; ++b) {
        if (!declared(&p->rack, b)) continue;
        const SaRoute *r = &p->rack.buses[b];
        active |= 1u << b;
        if (p->controls[b].solo) solo |= 1u << b;
        if (b >= 5) for (uint32_t j = 5; j < b; ++j) {
            if (p->rack.buses[j].binding == r->binding)
                return rack_error(m, "audio.bad_bus", b, "binding", "a unique slot binding", r->binding);
        }
        if (!between(r->trim, 0, 4)) return rack_error(m, "audio.bad_bus", b, "trim", "0 to 4", r->trim);
        if (!declared(&p->rack, r->parent) || (!b && r->parent))
            return rack_error(m, "audio.bad_bus", b, "parent", "a declared parent, 0 on Master", r->parent);
        if (b) routes[r->parent] |= 1u << b;
        if (r->send_count > (b ? 2 : 0))
            return rack_error(m, "audio.bad_bus", b, "send_count", "at most two sends, none on Master", r->send_count);
        for (uint32_t j = 0; j < r->send_count; ++j) {
            SaSend s = r->sends[j];
            if (!declared(&p->rack, s.to) || s.to < 5 || s.to == r->parent || (j && s.to == r->sends[0].to))
                return rack_error(m, "audio.bad_bus", b, "send", "a distinct Aux other than the dry parent", s.to);
            if (!between(s.gain, 0, 4)) return rack_error(m, "audio.bad_bus", b, "send.gain", "0 to 4", s.gain);
            routes[s.to] |= 1u << b;
        }
        if (!validate_effects(m, b, &r->effects)) return false;
        if (r->effects.mask & SA_COMPRESSOR) {
            uint32_t by = r->effects.compressor.by;
            if (!declared(&p->rack, by)) return rack_error(m, "audio.bad_bus", b, "by", "an active detector source", by);
            if (by != b) incoming[b] |= 1u << by;
        }
        p->params[b] = prepare(&r->effects);
    }
    for (uint32_t b = 0; b < SA_BUSES; ++b) incoming[b] |= routes[b];
    for (uint32_t left = active; left;) {
        uint32_t b = 0;
        while (b < SA_BUSES && (!(left & (1u << b)) || (incoming[b] & left))) ++b;
        if (b == SA_BUSES) return rack_error(m, "audio.bus_cycle", 0, "routes", "acyclic parent, send and detector edges", left);
        p->order[p->count++] = b;
        left &= ~(1u << b);
    }
    // Solo has two directions. Feed the selected inputs (including return feeders),
    // then keep the selected outputs. A feeder's unrelated dry edge must stay closed.
    uint32_t feed = solo ? solo : active, path = feed, detectors = 0;
    for (uint32_t i = p->count; i--;) {
        uint32_t b = p->order[i];
        if (feed & (1u << b)) feed |= routes[b];
    }
    for (uint32_t i = 0; i < p->count; ++i) {
        uint32_t b = p->order[i];
        if (routes[b] & path) path |= 1u << b;
        if ((feed & (1u << b)) && (ancestors(&p->rack, b) & solo)) path |= 1u << b;
    }
    for (uint32_t i = p->count; i--;) {
        uint32_t b = p->order[i];
        if (detectors & (1u << b)) detectors |= incoming[b];
        if ((feed | path) & (1u << b)) detectors |= incoming[b] & ~routes[b];
    }
    p->inputs = feed | detectors;
    for (uint32_t b = 1; b < SA_BUSES; ++b) {
        if (!(active & (1u << b))) continue;
        const SaRoute *r = &p->rack.buses[b];
        uint32_t targets = (feed | path | detectors) & ~(path & ~feed);
        if (path & (1u << b)) targets |= path;
        if (targets & (1u << r->parent)) p->dry |= 1u << b;
        for (uint32_t j = 0; j < r->send_count; ++j) {
            uint32_t to = r->sends[j].to;
            p->inherit[b][j] = ancestors(&p->rack, r->parent) & ~ancestors(&p->rack, to);
            if (targets & (1u << to)) p->sends[j] |= 1u << b;
        }
    }
    return true;
}

static void sweep_rack(Mixer *m, bool closing) {
    Rack *r = &m->rack;
    for (Plan **link = &r->old; *link;) {
        Plan *p = *link;
        if (closing || atomic_load_explicit(&p->retired, memory_order_acquire)) {
            *link = p->next;
            free(p);
        } else link = &p->next;
    }
    for (Storage **link = &r->storage; *link;) {
        Storage *s = *link;
        if (closing || !atomic_load_explicit(&s->users, memory_order_acquire)) {
            *link = s->next;
            free(s);
        } else link = &s->next;
    }
    if (closing) free(r->latest);
}

static void *reserve_history(Mixer *m, Storage *old, size_t size) {
    Storage *s = old;
    if (!s) {
        s = calloc(1, size);
        if (!s) return NULL;
        s->next = m->rack.storage;
        m->rack.storage = s;
    }
    atomic_fetch_add_explicit(&s->users, 1, memory_order_relaxed);
    return s;
}

static bool bus_busy(Mixer *m, uint32_t b) {
    for (int i = 0; i < SA_VOICES; ++i)
        if (m->slots[i].cue.bus == b && sounds_on(m, i)) return true;
    // Include starts which a later start has already displaced from the game's voice slots.
    uint32_t tail = atomic_load_explicit(&m->tail, memory_order_relaxed);
    for (uint32_t i = atomic_load_explicit(&m->head, memory_order_acquire); i != tail; ++i) {
        const Order *o = &m->orders[i % ORDERS];
        if (o->kind == START && o->bus == b) return true;
    }
    return stream_uses_bus(m, b);
}

static const SaMixTarget unity_mix = { .gain = 1, .lowpass_hz = MAX_CUTOFF, .sends = { 1, 1 }, .reverb_wet_scale = 1, .reverb_room = -1 };

static bool open_rack(Mixer *m) {
    (void)SDL_GetTicksNS(); // SDL initializes the clock lazily, before the first callback.
    Plan *p = calloc(1, sizeof *p);
    if (!p) return false;
    for (uint32_t b = 0; b < SA_BUSES; ++b) {
        p->rack.buses[b].trim = 1;
        p->mix.buses[b] = unity_mix;
        atomic_store(&m->rack.compressor[b], 1);
        atomic_store(&m->rack.limiter[b], 1);
    }
    if (!compile_graph(m, p)) {
        free(p);
        return false;
    }
    m->rack.back = 2;
    atomic_store(&m->rack.middle, 1);
    p->serial = 1;
    m->rack.target = p->mix;
    m->rack.latest = p;
    activate(m, p);
    return true;
}

static bool publish(Mixer *m, const SaRack *rack, const SaMix *restore, const SaAudition *controls, size_t count) {
    Rack *r = &m->rack;
    Plan *old = r->latest;
    sweep_rack(m, false);
    if (restore && !validate_mix(m, restore)) return false;
    Plan *p = calloc(1, sizeof *p);
    if (!p) goto no_memory;
    p->serial = old->serial + 1;
    p->rack = *rack;
    for (uint32_t b = 5; b < SA_BUSES; ++b) if (!declared(rack, b)) p->rack.buses[b] = (SaRoute){ .trim = 1 };
    p->restore = restore != NULL;
    p->mix = restore ? *restore : r->target;
    memcpy(p->controls, old->controls, sizeof p->controls);
    for (size_t i = 0; i < count; ++i) {
        SaAudition c = controls[i];
        if (!declared(rack, c.bus) || c.bypass > 255 || c.mute > 1 || c.solo > 1) {
            rack_error(m, "audio.bad_bus", c.bus, "audition", "an active slot, boolean flags and an effect mask", c.bypass);
            goto fail;
        }
        p->controls[c.bus] = c;
    }
    for (uint32_t b = 5; b < SA_BUSES; ++b) {
        uint32_t was = old->rack.buses[b].binding, next = rack->buses[b].binding;
        if (was == next) continue;
        uint32_t ack = atomic_load_explicit(&r->applied, memory_order_acquire);
        if (!restore && ((was && next) || (int32_t)(ack - r->retiring[b]) < 0 || bus_busy(m, b))) {
            rack_error(m, "audio.bus_busy", b, "binding", "a free, acknowledged slot without voices or streams", next);
            goto fail;
        }
        p->controls[b] = (SaAudition){ 0 };
        if (!restore) p->mix.buses[b] = unity_mix;
    }
    if (!compile_graph(m, p)) goto fail;
    for (uint32_t i = 0; i < p->count; ++i) {
        uint32_t b = p->order[i];
        const SaRoute *route = &rack->buses[b], *was = &old->rack.buses[b];
        if (!restore) for (uint32_t j = 0; j < route->send_count; ++j) {
            p->mix.buses[b].sends[j] = 1;
            for (uint32_t k = 0; k < was->send_count; ++k)
                if (route->sends[j].to == was->sends[k].to) p->mix.buses[b].sends[j] = r->target.buses[b].sends[k];
        }
        if (route->effects.mask & SA_DELAY) {
            Storage *reuse = !restore && old->delay[b] ? &old->delay[b]->owner : NULL;
            p->delay[b] = reserve_history(m, reuse, sizeof(DelayLine));
            if (!p->delay[b]) goto no_memory;
        }
        if (route->effects.mask & SA_REVERB) {
            Storage *reuse = !restore && old->room[b] ? &old->room[b]->owner : NULL;
            p->room[b] = reserve_history(m, reuse, sizeof(Room));
            if (!p->room[b]) goto no_memory;
        }
    }
    if (!give(m, (Order){ .kind = BUS_PLAN, .plan = p })) goto fail;
    old->next = r->old;
    r->old = old;
    r->latest = p;
    r->target = p->mix;
    for (uint32_t b = 5; b < SA_BUSES; ++b) {
        if (old->rack.buses[b].binding && !rack->buses[b].binding) {
            r->retiring[b] = p->serial;
            atomic_store_explicit(&m->bus_gain[b], 1, memory_order_relaxed);
            atomic_store_explicit(&m->bus_lowpass[b], pack_lowpass(MAX_CUTOFF, RAMP), memory_order_relaxed);
        }
    }
    return true;
no_memory:
    rack_error(m, "audio.no_memory", 0, "rack", "space for the plan and delay lines", 0);
fail:
    if (p) {
        for (uint32_t b = 0; b < SA_BUSES; ++b) {
            if (p->delay[b]) atomic_fetch_sub(&p->delay[b]->owner.users, 1);
            if (p->room[b]) atomic_fetch_sub(&p->room[b]->owner.users, 1);
        }
        free(p);
        sweep_rack(m, false);
    }
    return false;
}

uint32_t sausage_audio_apply_bus_rack(uint64_t h, const SaRack *rack, size_t count) {
    return count == 1 && publish(mixer_of(h), rack, NULL, NULL, 0);
}

void sausage_audio_apply_bus_mix(uint64_t h, const SaMix *mix, size_t count) {
    Mixer *m = mixer_of(h);
    if (count != 1 || !validate_mix(m, mix)) return;
    if (!memcmp(&m->rack.target, mix, sizeof *mix)) return;
    Rack *r = &m->rack;
    r->updates[r->back] = *mix;
    r->version[r->back] = r->latest->serial;
    r->back = atomic_exchange_explicit(&r->middle, r->back | 4u, memory_order_acq_rel) & 3u;
    r->target = *mix;
}

void sausage_audio_audition(uint64_t h, const SaAudition *controls, size_t count) {
    Mixer *m = mixer_of(h);
    if (!count || !publish(m, &m->rack.latest->rack, NULL, controls, count)) return;
    for (size_t i = 0; i < count; ++i) if (controls[i].reset) {
        atomic_store(&m->bus_peak[controls[i].bus], 0);
        atomic_store(&m->rack.clips[controls[i].bus], 0);
    }
}

static SaBus inspect_bus(Mixer *m, uint32_t b, bool reset) {
    Rack *r = &m->rack;
    const SaRoute *route = &r->latest->rack.buses[b];
    SaAudition a = r->latest->controls[b];
    SaMixTarget target = r->target.buses[b];
    float hz = cutoff_of(atomic_load_explicit(&m->bus_lowpass[b], memory_order_relaxed));
    SaBus view = {
        .bus = b, .gain = atomic_load(&m->bus_gain[b]), .peak = reset ? atomic_exchange(&m->bus_peak[b], 0) : atomic_load(&m->bus_peak[b]),
        .lowpass_hz = effective_cutoff(route, &target, &a, hz), .binding = route->binding, .parent = route->parent,
        .send_count = route->send_count, .trim = route->trim, .snapshot = target.gain,
        .compressor = atomic_load(&r->compressor[b]), .limiter = atomic_load(&r->limiter[b]),
        .effects = route->effects.mask, .bypass = a.bypass, .clips = atomic_load(&r->clips[b]),
        .mute = a.mute, .solo = a.solo, .tail = atomic_load(&r->tail[b])
    };
    for (uint32_t j = 0; j < route->send_count; ++j) {
        view.sends[j] = route->sends[j];
        view.sends[j].gain *= target.sends[j];
    }
    memcpy(view.name, route->name, sizeof view.name);
    return view;
}
