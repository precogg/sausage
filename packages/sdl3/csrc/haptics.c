// platform.Haptics (ADR 0023).
#include "pads.h"

#include <math.h>

// A game that stops asking, because it hangs or was paused, must not leave a pad shaking.
#define SAFETY_MS 150

static Uint16 strength(float x) { return (Uint16)(SDL_clamp(x, 0.0f, 1.0f) * 65535.0f + 0.5f); }

static void shake(SgPad *pad, SgRumble r) {
    const Uint16 low = strength(r.low), high = strength(r.high), left = strength(r.trig_l), right = strength(r.trig_r);
    const bool on = low || high || left || right;
    if (!on && !pad->shaking) return;
    // Pads without motors, or without motors in their triggers, say no. That is not a mistake.
    SDL_RumbleGamepad(pad->gamepad, low, high, SAFETY_MS);
    SDL_RumbleGamepadTriggers(pad->gamepad, left, right, SAFETY_MS);
    pad->shaking = on;
}

static uint32_t pad_in_seat(const SgPads *p, int seat) {
    if (p->hosts_seats) return p->shake_ids[seat];
    return seat == 0 && !p->pad_plays ? 0 : p->seats[seat];
}

uint32_t sausage_sdl_set_rumble(uint64_t ctx, const SgRumble *seats, size_t count) {
    SgPads *p = sg_pads_of(ctx);
    if (count != SG_SEATS) return 0;
    for (int i = 0; i < SG_SEATS; ++i) {
        const SgRumble r = seats[i];
        if (isfinite(r.low) && isfinite(r.high) && isfinite(r.trig_l) && isfinite(r.trig_r)) continue;
        ++p->haptics.refused;
        return sg_fail("haptics.not_a_number", "seat %d was given a rumble of %g, %g, %g, %g, so no seat changes", i, r.low, r.high, r.trig_l, r.trig_r);
    }
    ++p->haptics.taken;
    for (int i = 0; i < SG_SEATS; ++i) p->haptics.pads[i] = sg_pad_with_id(p, pad_in_seat(p, i)) ? pad_in_seat(p, i) : 0;
    // By pad, so that one that lost its seat is silenced too.
    for (int k = 0; k < SG_RAW_PADS; ++k) {
        SgPad *pad = &p->slots[k];
        if (!pad->gamepad) continue;
        SgRumble r = { 0 };
        for (int i = 0; i < SG_SEATS; ++i)
            if (p->haptics.pads[i] == pad->id) r = seats[i];
        shake(pad, r);
    }
    return 1;
}

void sausage_sdl_rumble_pads(uint64_t ctx, const uint32_t *device_ids, size_t count) {
    SgPads *p = sg_pads_of(ctx);
    p->hosts_seats = count == SG_SEATS;
    for (size_t i = 0; p->hosts_seats && i < count; ++i) p->shake_ids[i] = device_ids[i];
}

void sausage_sdl_haptics_stats(uint64_t ctx, SgHapticsStats *out, size_t out_len) {
    if (out_len) *out = sg_pads_of(ctx)->haptics;
}
